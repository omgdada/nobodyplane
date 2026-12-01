#include "tlm.h"
#include "board.h"
#include "uart.h"
#include "clock.h"
#include "fc.h"
#include "batt.h"
#include "imu.h"
#include "rc_rx.h"

/* TLM 帧字段 */
#define TLM_MAGIC       0x5A
#define TLM_LEN         16
#define TLM_TYPE        0x02
#define TLM_PERIOD_MS   100u

volatile uint32_t g_tlm_frames = 0;
volatile uint32_t g_tlm_sent   = 0;
volatile uint32_t g_tlm_seq    = 0;

static uint32_t s_last_ms = 0;

static uint16_t crc16(const uint8_t *d, int len)
{
    uint16_t crc = 0xFFFF;
    for (int i = 0; i < len; i++) {
        crc ^= (uint16_t)d[i] << 8;
        for (int b = 0; b < 8; b++) {
            crc = (crc & 0x8000u) ? (uint16_t)((crc << 1) ^ 0x1021u)
                                  : (uint16_t)(crc << 1);
        }
    }
    return crc;
}

static uint8_t crc8(const uint8_t *d, int len)
{
    uint8_t crc = 0;
    for (int i = 0; i < len; i++) {
        crc ^= d[i];
        for (int b = 0; b < 8; b++) {
            crc = (crc & 0x80u) ? (uint8_t)((crc << 1) ^ 0x07u)
                                : (uint8_t)(crc << 1);
        }
    }
    return crc;
}

static int16_t clamp_i16(int32_t v)
{
    if (v > 32767) {
        return 32767;
    }
    if (v < -32768) {
        return -32768;
    }
    return (int16_t)v;
}

static uint8_t max_motor_pct(void)
{
    uint32_t m = 0;
    for (int i = 0; i < 4; i++) {
        if (g_motor_out[i] > m) {
            m = g_motor_out[i];
        }
    }
    return (uint8_t)((m + 5u) / 10u);       /* 千分比 -> % */
}

/* 链路质量：用最近 1 秒收到的有效帧数（正常 100 帧/秒 → 100） */
static uint8_t link_quality(uint32_t now_ms)
{
    static uint32_t win_ms = 0;
    static uint32_t win_frames = 0;
    static uint32_t q = 0;

    uint32_t dt = (uint32_t)(now_ms - win_ms);
    if (win_ms == 0) {
        win_ms = now_ms;
        win_frames = g_rc_frames;
        return 0;
    }
    if (dt >= 1000u) {
        uint32_t n = (uint32_t)(g_rc_frames - win_frames);
        uint32_t fps = (dt > 0) ? (n * 1000u) / dt : 0;
        q = (fps > 100u) ? 100u : fps;
        win_ms = now_ms;
        win_frames = g_rc_frames;
    }
    /* 完全没收到过帧 → 0；处于失控状态 → 直接 0 */
    if (g_rc_frames == 0 || rc_rx_lost()) {
        return 0;
    }
    return (uint8_t)q;
}

static void send_tlm(uint32_t now_ms)
{
    uint8_t p[TLM_LEN];
    uint8_t body[TLM_LEN + 2];

    p[0] = TLM_MAGIC;
    p[1] = (uint8_t)g_tlm_seq++;

    int32_t mv = g_batt_mv;
    if (mv < 0) {
        mv = 0;
    }
    if (mv > 65535) {
        mv = 65535;
    }
    p[2] = (uint8_t)(mv & 0xFF);
    p[3] = (uint8_t)((mv >> 8) & 0xFF);

    int16_t roll  = clamp_i16((int32_t)g_angle_used[0] * 10);
    int16_t pitch = clamp_i16((int32_t)g_angle_used[1] * 10);
    int16_t yawr  = clamp_i16((int32_t)g_gyro_used[2]);
    p[4] = (uint8_t)(roll & 0xFF);
    p[5] = (uint8_t)((roll >> 8) & 0xFF);
    p[6] = (uint8_t)(pitch & 0xFF);
    p[7] = (uint8_t)((pitch >> 8) & 0xFF);
    p[8] = (uint8_t)(yawr & 0xFF);
    p[9] = (uint8_t)((yawr >> 8) & 0xFF);

    p[10] = (uint8_t)(g_fc_state ? 2 : 1);  /* 1=DISARMED 2=ARMED */

    /* 2026-11-30：失控时上报 state=4（FAILSAFE），手柄才能显示"飞机失控" */
    if (rc_rx_lost()) {
        p[10] = 4;
    } else if (g_fc_state) {
        p[10] = 2;
    } else {
        p[10] = 1;
    }

    uint8_t health = 0;
    if (imu_get()->ok) {
        health |= 0x01;                     /* IMU_OK */
    }
    if (g_rc_frames) {
        health |= 0x02;                     /* RADIO_OK */
    }
    if (g_batt_flags & BATT_F_LOW) {
        health |= 0x04;                     /* LOWBAT */
    }
    if (g_flip_trig == 0) {
        health |= 0x08;                     /* MOTOR_OK：没触发过翻转保护 */
    }
    if (imu_get()->ok) {
        health |= 0x10;                     /* CALIB：IMU 初始化成功即已校准零偏 */
    }
    p[11] = health;

    p[12] = max_motor_pct();
    p[13] = link_quality(now_ms);           /* 链路质量 0~100（按最近 1 秒帧率） */

    uint16_t c = crc16(p, 14);
    p[14] = (uint8_t)(c & 0xFF);
    p[15] = (uint8_t)((c >> 8) & 0xFF);

    body[0] = TLM_LEN;
    body[1] = TLM_TYPE;
    for (int i = 0; i < TLM_LEN; i++) {
        body[2 + i] = p[i];
    }
    uint8_t c8 = crc8(body, TLM_LEN + 2);

    uart_write_byte(0xAA);
    uart_write_byte(0x55);
    for (int i = 0; i < TLM_LEN + 2; i++) {
        uart_write_byte(body[i]);
    }
    uart_write_byte(c8);

    g_tlm_frames++;
    g_tlm_sent += 2 + (TLM_LEN + 2) + 1;
}

void tlm_init(void)
{
    s_last_ms = 0;
    g_tlm_seq = 0;
}

void tlm_tick(uint32_t now_ms)
{
    if ((uint32_t)(now_ms - s_last_ms) < TLM_PERIOD_MS) {
        return;
    }
    s_last_ms = now_ms;
    send_tlm(now_ms);
}
