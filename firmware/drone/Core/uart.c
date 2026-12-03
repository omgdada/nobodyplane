#include "uart.h"
#include "board.h"
#include "clock.h"

#include <stdarg.h>
#include <stdio.h>

/* 调试锚点：USART1 收到的总字节数（含 RC 帧 + CLI） */
volatile uint32_t g_uart_rx_bytes = 0;
/* 调试锚点：串口收到的"坏字节"数量（帧错误/噪声/溢出） */
volatile uint32_t g_uart_err = 0;
/* 环形缓冲区满导致的丢字节数（说明主循环太久没来取） */
volatile uint32_t g_uart_ovf = 0;

/* ---- RX 环形缓冲 + 中断（2026-11-27 新增）----
 *
 * 为什么必须改：原来靠主循环轮询 uart_try_read()。只要有任意一次循环超过
 * 1.39 ms（16 字节帧在 115200 下的时间），F4 的 USART 就会 ORE 溢出丢字节。
 * 实测：手柄发 100 帧/秒（1600 B/s），机体只收到 1251 B/s，有效帧 61/秒，
 * 而且 2.5 次/秒触发"200ms 无帧"的失控保护 —— 飞到空中就是掉机。
 *
 * 改成中断收 + 256 字节环形缓冲后，只要主循环在 160 ms 内来取一次就不会丢。
 */
/* 开关：1 = 中断收 + 环形缓冲（默认）；0 = 退回收轮询（仅用于 A/B 对比排查）
 * 2026-11-27：怀疑主循环从 950Hz 掉到 35Hz 与中断收有关，先做成可切换。 */
#ifndef UART_RX_IRQ
#define UART_RX_IRQ 1      /* 1 = 中断收 + 环形缓冲（默认） */
#endif

#define RXBUF_SIZE 256u                 /* 必须是 2 的幂 */
static volatile uint8_t  s_rxbuf[RXBUF_SIZE];
static volatile uint16_t s_rx_head = 0, s_rx_tail = 0;

/* ---- TX 环形缓冲（2026-11-30 新增）----
 *
 * 原来 uart_write_byte() 死等 TXE：一行 80 字节的 $D1 日志要占 7 ms，
 * 20 Hz 就是 14% 的 CPU —— 主循环从 950 掉到 883 Hz。
 * 现在改成"写进缓冲立刻返回"，由 TXE 中断慢慢发。
 *
 * 好处：
 *   1. 日志再也不阻塞控制循环（上次 35 Hz 事故的根因就是日志阻塞）；
 *   2. 缓冲满时**丢字符并计数**（g_uart_tx_drop），不会卡死。
 */
#define TXBUF_SIZE 512u                 /* 必须是 2 的幂 */
static volatile uint8_t  s_txbuf[TXBUF_SIZE];
static volatile uint16_t s_tx_head = 0, s_tx_tail = 0;

volatile uint32_t g_uart_tx_drop = 0;   /* 缓冲区满导致丢弃的字节数 */

void USART1_IRQHandler(void)
{
    uint32_t sr = USART1->SR;

    /* ---- TX：把缓冲区里的字节推出去 ---- */
    if ((USART1->CR1 & USART_CR1_TXEIE) && (sr & USART_SR_TXE)) {
        if (s_tx_tail != s_tx_head) {
            USART1->DR = s_txbuf[s_tx_tail];
            s_tx_tail = (uint16_t)((s_tx_tail + 1u) & (TXBUF_SIZE - 1u));
        } else {
            USART1->CR1 &= ~USART_CR1_TXEIE;    /* 发完了就关，别一直进中断 */
        }
    }

    /* ---- RX：读 DR 会同时清 RXNE / ORE / FE / NE / PE ---- */
    if (sr & (USART_SR_RXNE | USART_SR_ORE | USART_SR_FE | USART_SR_NE | USART_SR_PE)) {
        uint8_t b = (uint8_t)(USART1->DR & 0xFF);
        g_uart_rx_bytes++;              /* total bytes, RC frames included */
        if (sr & (USART_SR_ORE | USART_SR_FE | USART_SR_NE | USART_SR_PE)) {
            g_uart_err++;
        }
        uint16_t next = (uint16_t)((s_rx_head + 1u) & (RXBUF_SIZE - 1u));
        if (next != s_rx_tail) {
            s_rxbuf[s_rx_head] = b;
            s_rx_head = next;
        } else {
            g_uart_ovf++;               /* 缓冲满了：说明主循环卡住了 */
        }
    }
}

/* F4 的 GPIO 配置：MODER(2bit) / OSPEEDR / PUPDR / AFR(4bit) */
static void gpio_af(GPIO_TypeDef *port, int pin, int af)
{
    port->MODER   = (port->MODER   & ~(3u << (pin * 2))) | (2u << (pin * 2));
    port->OSPEEDR = (port->OSPEEDR & ~(3u << (pin * 2))) | (2u << (pin * 2));
    port->PUPDR   = (port->PUPDR   & ~(3u << (pin * 2)));
    if (pin < 8) {
        port->AFR[0] = (port->AFR[0] & ~(0xFu << (pin * 4))) | ((uint32_t)af << (pin * 4));
    } else {
        port->AFR[1] = (port->AFR[1] & ~(0xFu << ((pin - 8) * 4))) | ((uint32_t)af << ((pin - 8) * 4));
    }
}

void uart_init(void)
{
    RCC->AHB1ENR |= RCC_AHB1ENR_GPIOAEN | RCC_AHB1ENR_GPIOBEN;
    RCC->APB2ENR |= RCC_APB2ENR_USART1EN;

    gpio_af(LOG_TX_PORT, LOG_TX_PIN, 7);   /* PA15 = USART1_TX (AF7) */
    gpio_af(LOG_RX_PORT, LOG_RX_PIN, 7);   /* PB3  = USART1_RX (AF7) */

    /* RX 脚加上拉：线没接时不会乱收噪声（避免误判成"收到了"） */
    LOG_RX_PORT->PUPDR = (LOG_RX_PORT->PUPDR & ~(3u << (LOG_RX_PIN * 2)))
                       | (1u << (LOG_RX_PIN * 2));

    /* 实测结论（别改！）：
     *   SYSCLK/APB2 = 48MHz，但 BRR=0x341(833) 配 115200 才通，
     *   按公式算出的 0x1A1(417) 反而全是乱码 —— 是这块 CH340 模块的
     *   实际波特率与标称值差 2 倍导致的。保持本值，终端用 115200。 */
    USART1->BRR = 0x341;
#if UART_RX_IRQ
    USART1->CR1 = USART_CR1_UE | USART_CR1_TE | USART_CR1_RE | USART_CR1_RXNEIE;
    NVIC_SetPriority(USART1_IRQn, 1);
    NVIC_EnableIRQ(USART1_IRQn);
#else
    USART1->CR1 = USART_CR1_UE | USART_CR1_TE | USART_CR1_RE;
#endif
}

void uart_write_byte(uint8_t b)
{
    /* 只放进缓冲，立刻返回（由 TXE 中断慢慢发）。
     * 缓冲满就丢字节并计数 —— 宁可丢日志，也绝不阻塞控制循环。 */
    uint16_t next = (uint16_t)((s_tx_head + 1u) & (TXBUF_SIZE - 1u));
    if (next == s_tx_tail) {
        g_uart_tx_drop++;
        return;
    }
    s_txbuf[s_tx_head] = b;
    s_tx_head = next;
    USART1->CR1 |= USART_CR1_TXEIE;
}

void uart_write(const char *s)
{
    while (*s) {
        uart_write_byte((uint8_t)*s++);
    }
}

void log_printf(const char *fmt, ...)
{
    char buf[128];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    uart_write(buf);
}

int uart_try_read(char *c)
{
#if UART_RX_IRQ
    if (s_rx_tail == s_rx_head) {
        return 0;
    }
    *c = (char)s_rxbuf[s_rx_tail];
    s_rx_tail = (uint16_t)((s_rx_tail + 1u) & (RXBUF_SIZE - 1u));
    return 1;
#else
    /* A/B 对比用的旧实现：轮询 */
    uint32_t sr = USART1->SR;
    if (sr & (USART_SR_ORE | USART_SR_FE | USART_SR_NE | USART_SR_PE)) {
        g_uart_err++;
        (void)USART1->DR;
        return 0;
    }
    if ((sr & USART_SR_RXNE) == 0) {
        return 0;
    }
    *c = (char)(USART1->DR & 0xFF);
    return 1;
#endif
}
