#include "uart.h"
#include "board.h"

#include <stdarg.h>
#include <stdio.h>

#define UART_RX_BUF  256

static volatile uint8_t s_rx[UART_RX_BUF];
static volatile uint8_t s_rx_head = 0;
static volatile uint8_t s_rx_tail = 0;

volatile uint32_t g_rx_bytes = 0;
volatile uint32_t g_rx_err   = 0;
volatile uint32_t g_rx_drop  = 0;

void uart_init(void)
{
    RCC->APB2ENR |= RCC_APB2ENR_IOPAEN | RCC_APB2ENR_AFIOEN | RCC_APB2ENR_USART1EN;

    /* PA9 = TX：复用推挽 50MHz -> CRH[7:4] = 0b1011 */
    GPIOA->CRH = (GPIOA->CRH & ~(0xFu << 4)) | (0xBu << 4);
    /* PA10 = RX：上拉输入 -> CRH[11:8] = 0b1000 */
    GPIOA->CRH = (GPIOA->CRH & ~(0xFu << 8)) | (0x8u << 8);

    USART1->BRR = 0x271;                        /* 72MHz / 115200 = 39.0625 */
    USART1->CR1 = USART_CR1_UE | USART_CR1_TE | USART_CR1_RE | USART_CR1_RXNEIE;

    NVIC_ClearPendingIRQ(USART1_IRQn);
    NVIC_EnableIRQ(USART1_IRQn);
}

/* 中断收字节：115200 下 87us/字节，主循环 10ms 轮询会 ORE，
 * 所以和机体侧一样用中断 + 环形缓冲。 */
void USART1_IRQHandler(void)
{
    uint32_t sr = USART1->SR;

    if (sr & (USART_SR_ORE | USART_SR_FE | USART_SR_NE | USART_SR_PE)) {
        (void)USART1->DR;
        g_rx_err++;
        return;
    }

    if (sr & USART_SR_RXNE) {
        uint8_t b = (uint8_t)(USART1->DR & 0xFF);
        uint8_t next = (uint8_t)((s_rx_head + 1u) % UART_RX_BUF);
        g_rx_bytes++;
        if (next == s_rx_tail) {
            g_rx_drop++;
        } else {
            s_rx[s_rx_head] = b;
            s_rx_head = next;
        }
    }
}

int uart_try_read(uint8_t *b)
{
    if (s_rx_tail == s_rx_head) {
        return 0;
    }
    *b = s_rx[s_rx_tail];
    s_rx_tail = (uint8_t)((s_rx_tail + 1u) % UART_RX_BUF);
    return 1;
}

/* 串口发送字节计数（SWD 可读）。
 * 2026-11-27 教训：手柄正常只该发 1600 B/s（100 帧 × 16 B），
 * 一旦这个数飙到 8000+，就说明有代码在热循环里打日志 —— 那会把 115200 灌满，
 * 表现为"机体帧率减半 / 主循环变慢"，但现场完全看不出原因。 */
volatile uint32_t g_tx_bytes = 0;

void uart_write_byte(uint8_t b)
{
    while ((USART1->SR & USART_SR_TXE) == 0) {
    }
    USART1->DR = b;
    g_tx_bytes++;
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
