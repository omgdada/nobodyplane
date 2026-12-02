#include "uart.h"
#include "board.h"

#include <stdarg.h>
#include <stdio.h>

/* Both ring sizes must be powers of two. */
#define UART_RX_BUF  256u
#define UART_TX_BUF  512u

static volatile uint8_t  s_rx[UART_RX_BUF];
static volatile uint16_t s_rx_head = 0, s_rx_tail = 0;

static volatile uint8_t  s_tx[UART_TX_BUF];
static volatile uint16_t s_tx_head = 0, s_tx_tail = 0;

volatile uint32_t g_rx_bytes = 0;   /* bytes received (RXNE) */
volatile uint32_t g_rx_err   = 0;   /* ORE/FE/NE/PE events */
volatile uint32_t g_rx_drop  = 0;   /* RX ring full */
volatile uint32_t g_tx_bytes = 0;   /* bytes actually written to DR */
volatile uint32_t g_tx_drop  = 0;   /* TX ring full (whole frame or byte) */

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
    NVIC_SetPriority(USART1_IRQn, 1);           /* no FreeRTOS API calls in the ISR */
    NVIC_EnableIRQ(USART1_IRQn);
}

/* TX is interrupt-driven from a ring buffer. RX stays interrupt-driven too.
 * The ISR only touches ring indices and counters, never FreeRTOS APIs. */
void USART1_IRQHandler(void)
{
    uint32_t sr = USART1->SR;

    /* ---- TX ---- */
    if ((USART1->CR1 & USART_CR1_TXEIE) && (sr & USART_SR_TXE)) {
        if (s_tx_tail != s_tx_head) {
            USART1->DR = s_tx[s_tx_tail];
            s_tx_tail = (uint16_t)((s_tx_tail + 1u) & (UART_TX_BUF - 1u));
            g_tx_bytes++;
        } else {
            USART1->CR1 &= ~USART_CR1_TXEIE;
        }
    }

    /* ---- RX ---- */
    if (sr & (USART_SR_ORE | USART_SR_FE | USART_SR_NE | USART_SR_PE)) {
        (void)USART1->DR;                       /* reading DR clears the flags */
        g_rx_err++;
    } else if (sr & USART_SR_RXNE) {
        uint8_t b = (uint8_t)(USART1->DR & 0xFF);
        uint16_t next = (uint16_t)((s_rx_head + 1u) & (UART_RX_BUF - 1u));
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
    s_rx_tail = (uint16_t)((s_rx_tail + 1u) & (UART_RX_BUF - 1u));
    return 1;
}

/* Caller must have interrupts disabled. */
static int tx_put_locked(uint8_t b)
{
    uint16_t next = (uint16_t)((s_tx_head + 1u) & (UART_TX_BUF - 1u));
    if (next == s_tx_tail) {
        g_tx_drop++;
        return 0;
    }
    s_tx[s_tx_head] = b;
    s_tx_head = next;
    return 1;
}

void uart_write_byte(uint8_t b)
{
    uint32_t pm = __get_PRIMASK();
    __disable_irq();
    if (tx_put_locked(b)) {
        USART1->CR1 |= USART_CR1_TXEIE;
    }
    __set_PRIMASK(pm);
}

/* Enqueue a complete frame atomically. This is required for the 16-byte RC
 * frame: if a log task preempted us between bytes, the drone would see a
 * corrupted frame. If the ring cannot hold the whole frame, drop all of it. */
void uart_write_buf(const uint8_t *buf, int len)
{
    uint32_t pm = __get_PRIMASK();
    __disable_irq();

    uint16_t used = (uint16_t)((s_tx_head - s_tx_tail) & (UART_TX_BUF - 1u));
    if ((int)(UART_TX_BUF - 1u - used) < len) {
        g_tx_drop += (uint32_t)len;
    } else {
        for (int i = 0; i < len; i++) {
            (void)tx_put_locked(buf[i]);
        }
        USART1->CR1 |= USART_CR1_TXEIE;
    }

    __set_PRIMASK(pm);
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
