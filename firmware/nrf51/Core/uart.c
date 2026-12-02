#include "uart.h"
#include "timebase.h"
#include "nrf51.h"
#include "nrf51_bitfields.h"

#define UART_TX_PIN     30   /* P0.30 = NRF_TX -> STM32 PA3 (USART2_RX) */
#define UART_RX_PIN     0    /* P0.00 = NRF_RX <- STM32 PA2 (USART2_TX) */
#define UART_BUF_SIZE   64

volatile uint32_t g_uart_frames = 0;
volatile uint32_t g_uart_drop   = 0;
volatile uint32_t g_uart_sent   = 0;

/* State frame from the STM32 (for DS1): AA 55 01 10 <state> <crc8>. */
volatile uint32_t g_drone_state    = 0;
volatile uint32_t g_drone_state_ms = 0;
volatile uint32_t g_drone_state_ok = 0;

static uint8_t s_buf[UART_BUF_SIZE];
static volatile uint8_t s_head = 0;
static volatile uint8_t s_tail = 0;
static int s_tx_active = 0;

static uint8_t s_rx[4];
static uint8_t s_rxn = 0;

static uint8_t crc8(const uint8_t *d, int n)
{
    uint8_t crc = 0;
    for (int i = 0; i < n; i++) {
        crc ^= d[i];
        for (int b = 0; b < 8; b++) {
            crc = (crc & 0x80u) ? (uint8_t)((crc << 1) ^ 0x07u)
                                : (uint8_t)(crc << 1);
        }
    }
    return crc;
}

void uart_init(void)
{
    /* 引脚：TX 输出，RX 输入带上拉（线没接时不会乱收噪声） */
    NRF_GPIO->PIN_CNF[UART_TX_PIN] = (1u << 0) | (1u << 1);   /* DIR=out, input disconnected */
    NRF_GPIO->PIN_CNF[UART_RX_PIN]  = (1u << 1) | (3u << 2);   /* DIR=in, connected, pull-up */

    NRF_UART0->PSELTXD = UART_TX_PIN;
    NRF_UART0->PSELRXD = UART_RX_PIN;
    NRF_UART0->BAUDRATE = UART_BAUDRATE_BAUDRATE_Baud115200;
    NRF_UART0->CONFIG = UART_CONFIG_HWFC_Disabled;
    NRF_UART0->ENABLE = UART_ENABLE_ENABLE_Enabled;

    NRF_UART0->EVENTS_TXDRDY = 0;
    NRF_UART0->TASKS_STARTTX = 1;

    /* The nRF51 UART needs an explicit STARTRX; without it EVENTS_RXDRDY
     * never fires (the original firmware only ever transmitted battery
     * frames, so this was missing). */
    NRF_UART0->EVENTS_RXDRDY = 0;
    NRF_UART0->TASKS_STARTRX = 1;
}

static int buf_space(void)
{
    /* 留一个空位区分满/空 */
    int used = ((int)s_head - (int)s_tail + UART_BUF_SIZE) % UART_BUF_SIZE;
    return UART_BUF_SIZE - 1 - used;
}

static void buf_put(uint8_t b)
{
    s_buf[s_head] = b;
    s_head = (uint8_t)((s_head + 1u) % UART_BUF_SIZE);
}

static void uart_rx_byte(uint8_t b)
{
    if (s_rxn == 0) {
        if (b == 0xAA) {
            s_rxn = 1;
        }
    } else if (s_rxn == 1) {
        s_rxn = (b == 0x55) ? 2 : 0;
    } else {
        s_rx[s_rxn - 2] = b;
        s_rxn++;
        if (s_rxn >= 6) {
            if (s_rx[0] == 1 && s_rx[1] == UART_TYPE_STATE
                && crc8(s_rx, 3) == s_rx[3]) {
                g_drone_state = s_rx[2];
                g_drone_state_ms = time_ms();
                g_drone_state_ok++;
            }
            s_rxn = 0;
        }
    }
}

void uart_poll(void)
{
    /* RX: state frame from the STM32 (for DS1). */
    while (NRF_UART0->EVENTS_RXDRDY) {
        NRF_UART0->EVENTS_RXDRDY = 0;
        uart_rx_byte((uint8_t)NRF_UART0->RXD);
    }

    if (!s_tx_active) {
        if (s_head == s_tail) {
            return;
        }
        NRF_UART0->TXD = s_buf[s_tail];
        s_tail = (uint8_t)((s_tail + 1u) % UART_BUF_SIZE);
        s_tx_active = 1;
        return;
    }

    if (NRF_UART0->EVENTS_TXDRDY) {
        NRF_UART0->EVENTS_TXDRDY = 0;
        g_uart_sent++;
        if (s_head != s_tail) {
            NRF_UART0->TXD = s_buf[s_tail];
            s_tail = (uint8_t)((s_tail + 1u) % UART_BUF_SIZE);
        } else {
            s_tx_active = 0;
        }
    }
}

void uart_send_batt(int32_t mv, uint16_t raw, uint8_t pct, uint8_t flags)
{
    /* 帧长固定：2 帧头 + 1 LEN + 1 TYPE + 6 PAYLOAD + 1 CRC8 = 11 字节 */
    uint8_t f[11];
    uint8_t body[8];

    body[0] = 6;                   /* LEN */
    body[1] = UART_TYPE_BATT;      /* TYPE */
    body[2] = (uint8_t)(mv & 0xFF);
    body[3] = (uint8_t)((mv >> 8) & 0xFF);
    body[4] = (uint8_t)(raw & 0xFF);
    body[5] = (uint8_t)((raw >> 8) & 0xFF);
    body[6] = pct;
    body[7] = flags;

    f[0] = 0xAA;
    f[1] = 0x55;
    for (int i = 0; i < 8; i++) {
        f[2 + i] = body[i];
    }
    f[10] = crc8(body, 8);

    /* 整帧要么全入队，要么全丢：半帧会让对端状态机错位 */
    if (buf_space() < (int)sizeof(f)) {
        g_uart_drop++;
        return;
    }
    for (int i = 0; i < (int)sizeof(f); i++) {
        buf_put(f[i]);
    }

    g_uart_frames++;
}
