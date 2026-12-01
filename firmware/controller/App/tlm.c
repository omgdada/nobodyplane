#include "tlm.h"
#include "uart.h"

#define TLM_UART_TYPE   0x02
#define TLM_LEN         16
#define TLM_MAX_PAYLOAD 32
#define TLM_TIMEOUT_MS  1000u

volatile uint32_t g_drone_mv       = 0;
volatile uint32_t g_drone_valid    = 0;
volatile uint32_t g_drone_state    = 0;
volatile uint32_t g_drone_health   = 0;
volatile uint32_t g_drone_frames   = 0;
volatile uint32_t g_drone_crc      = 0;
volatile uint32_t g_drone_age_ms   = 0;
volatile uint32_t g_drone_lost_cnt = 0;
volatile int32_t  g_drone_roll     = 0;
volatile int32_t  g_drone_pitch    = 0;
volatile int32_t  g_drone_yawr     = 0;

enum {
    TS_H0 = 0,
    TS_H1,
    TS_LEN,
    TS_TYPE,
    TS_PAYLOAD,
    TS_CRC
};

static uint8_t s_state = TS_H0;
static uint8_t s_len = 0;
static uint8_t s_type = 0;
static uint8_t s_payload[TLM_MAX_PAYLOAD];
static uint8_t s_idx = 0;
static uint32_t s_last_ms = 0;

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

static uint16_t crc16(const uint8_t *d, int n)
{
    uint16_t crc = 0xFFFF;
    for (int i = 0; i < n; i++) {
        crc ^= (uint16_t)d[i] << 8;
        for (int b = 0; b < 8; b++) {
            crc = (crc & 0x8000u) ? (uint16_t)((crc << 1) ^ 0x1021u)
                                  : (uint16_t)(crc << 1);
        }
    }
    return crc;
}

static void apply_tlm(uint32_t now_ms)
{
    if (s_payload[0] != 0x5A) {
        return;
    }
    uint16_t got = (uint16_t)(s_payload[14] | ((uint16_t)s_payload[15] << 8));
    if (crc16(s_payload, 14) != got) {
        g_drone_crc++;
        return;
    }

    uint16_t mv = (uint16_t)(s_payload[2] | ((uint16_t)s_payload[3] << 8));
    if (mv < 2500u || mv > 4500u) {
        g_drone_crc++;
        return;
    }

    g_drone_mv = mv;
    g_drone_state = s_payload[10];
    g_drone_health = s_payload[11];
    g_drone_roll  = (int16_t)(s_payload[4] | ((uint16_t)s_payload[5] << 8));
    g_drone_pitch = (int16_t)(s_payload[6] | ((uint16_t)s_payload[7] << 8));
    g_drone_yawr  = (int16_t)(s_payload[8] | ((uint16_t)s_payload[9] << 8));
    g_drone_valid = 1;
    g_drone_frames++;
    s_last_ms = now_ms;
}

static void feed(uint8_t b, uint32_t now_ms)
{
    switch (s_state) {
    case TS_H0:
        if (b == 0xAA) {
            s_state = TS_H1;
        }
        break;

    case TS_H1:
        if (b == 0x55) {
            s_state = TS_LEN;
        } else if (b != 0xAA) {
            s_state = TS_H0;
        }
        break;

    case TS_LEN:
        if (b > TLM_MAX_PAYLOAD) {
            s_state = TS_H0;
        } else {
            s_len = b;
            s_state = TS_TYPE;
        }
        break;

    case TS_TYPE:
        s_type = b;
        s_idx = 0;
        s_state = (s_len > 0) ? TS_PAYLOAD : TS_CRC;
        break;

    case TS_PAYLOAD:
        s_payload[s_idx++] = b;
        if (s_idx >= s_len) {
            s_state = TS_CRC;
        }
        break;

    default: {
        uint8_t body[TLM_MAX_PAYLOAD + 2];
        body[0] = s_len;
        body[1] = s_type;
        for (int i = 0; i < s_len; i++) {
            body[2 + i] = s_payload[i];
        }
        if (crc8(body, s_len + 2) == b) {
            if (s_type == TLM_UART_TYPE && s_len == TLM_LEN) {
                apply_tlm(now_ms);
            }
        } else {
            g_drone_crc++;
        }
        s_state = TS_H0;
        break;
    }
    }
}

void tlm_init(void)
{
    s_state = TS_H0;
    s_len = 0;
    s_idx = 0;
    s_last_ms = 0;
    g_drone_valid = 0;
    g_drone_mv = 0;
    g_drone_roll = 0;
    g_drone_pitch = 0;
    g_drone_yawr = 0;
    g_drone_age_ms = 0xFFFFFFFFu;
}

void tlm_tick(uint32_t now_ms)
{
    uint8_t b;
    while (uart_try_read(&b)) {
        feed(b, now_ms);
    }

    if (g_drone_frames) {
        g_drone_age_ms = now_ms - s_last_ms;
    }
    if (g_drone_valid && (uint32_t)(now_ms - s_last_ms) > TLM_TIMEOUT_MS) {
        g_drone_valid = 0;
        g_drone_lost_cnt++;
    }
}
