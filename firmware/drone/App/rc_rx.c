#include "rc_rx.h"
#include "uart.h"
#include "motor.h"
#include "clock.h"
#include "fc.h"

#define RC_MAGIC        0xA5
#define RC_LEN          16
#define RC_TIMEOUT_MS   200u    /* 200ms 没有新帧 = 失控保护 */
#define MIX_SCALE       300     /* 摇杆满量程对应 ±30% 油门 */

/* ---------------- 内部状态 ---------------- */
static uint8_t  s_buf[RC_LEN];
static int      s_idx = 0;
static int      s_in_frame = 0;

static uint8_t  s_frame[RC_LEN];
static int      s_new = 0;
static int      s_lost = 0;
static uint32_t s_last_ms = 0;
static int      s_need_rearm = 0;   /* 失控后必须重新拨一次才允许解锁 */
static int      s_active = 0;

/* SWD bench overrides (used by tools/pid_step_hw.py):
 *   g_rc_arm_override   = 1 -> ignore F_ARM=0 from the handset
 *   g_rc_stick_override = 1 -> keep fc_sp_* written over SWD; ignore stick fields
 * F_ESTOP is still processed first and clears both flags. */
volatile uint32_t g_rc_arm_override   = 0;
volatile uint32_t g_rc_stick_override = 0;

/* ---------------- SWD 可读的调试锚点 ---------------- */
volatile uint32_t g_rc_frames   = 0;
volatile uint32_t g_rc_crc_err  = 0;
volatile uint32_t g_rc_seq      = 0;
volatile uint32_t g_rc_thr      = 0;
volatile uint32_t g_rc_flags    = 0;
volatile int32_t  g_rc_roll     = 0;
volatile int32_t  g_rc_pitch    = 0;
volatile int32_t  g_rc_yaw      = 0;
volatile uint32_t g_rc_motors[4] = { 0, 0, 0, 0 };
volatile uint32_t g_rc_lost_cnt = 0;

static uint32_t s_crc_err = 0;

/* ---------------- 工具 ---------------- */
static uint16_t crc16(const uint8_t *d, int len)
{
    uint16_t crc = 0xFFFF;
    for (int i = 0; i < len; i++) {
        crc ^= (uint16_t)d[i] << 8;
        for (int b = 0; b < 8; b++) {
            crc = (crc & 0x8000) ? (uint16_t)((crc << 1) ^ 0x1021)
                                 : (uint16_t)(crc << 1);
        }
    }
    return crc;
}

static int16_t le16(const uint8_t *p)
{
    return (int16_t)((uint16_t)p[0] | ((uint16_t)p[1] << 8));
}

/* 注意：混控表已经搬到 fc.c 了（飞控统一负责 PID + 混控 + 输出），
 * 这里只负责"收帧 → 拆字段 → 写设定值"。 */

/* ---------------- 应用一帧 ---------------- */
static void apply_frame(const uint8_t *f)
{
    uint16_t thr   = (uint16_t)le16(f + 2);
    int16_t  yaw   = le16(f + 4);
    int16_t  pitch = le16(f + 6);
    int16_t  roll  = le16(f + 8);
    uint8_t  flags = f[10];

    g_rc_seq   = f[1];
    g_rc_thr   = thr;
    g_rc_flags = flags;
    g_rc_roll  = roll;
    g_rc_pitch = pitch;
    g_rc_yaw   = yaw;

    /* 急停（F_ESTOP）最高优先级：立即停桨，不看油门和 arm 位。
     * 同时清掉台架 override，避免松手后下一帧又被自动解锁。 */
    if (flags & F_ESTOP) {
        g_rc_arm_override = 0;
        g_rc_stick_override = 0;
        s_need_rearm = 1;
        fc_arm(0);
        motor_stop_all();
        for (int i = 0; i < 4; i++) {
            g_rc_motors[i] = 0;
        }
        return;
    }

    int armed = ((flags & F_ARM) != 0) || g_rc_arm_override;

    /* 2026-11-27：手柄改成"组合键锁存解锁"后，F_ARM 会一直为 1。
     * 危险场景：空中链路丢 200ms → 本机失控停桨上锁；链路一恢复 F_ARM 仍是 1
     * → 会**自己重新解锁**。所以这里要求：失控过一次之后，必须先看到 F_ARM=0
     * （飞行员主动上锁），再看到 F_ARM=1，才允许重新解锁。 */
    if (s_need_rearm && !g_rc_arm_override) {
        if ((flags & F_ARM) == 0) {
            s_need_rearm = 0;          /* 已经回到"上锁"状态，允许下次解锁 */
        } else {
            armed = 0;                 /* 还没松手过 → 继续保持上锁 */
        }
    }

    /* 帧里的摇杆量直接作为飞控设定值，由 fc_step() 做 PID + 混控 + 输出。
     * 台架 PID 阶跃时 g_rc_stick_override=1，fc_sp_* 由 SWD 写入，不被覆盖。 */
    if (!g_rc_stick_override) {
        if (thr < 1000) thr = 1000;
        if (thr > 2000) thr = 2000;

        fc_sp_thr   = (int32_t)thr;
        fc_sp_yaw   = yaw;
        fc_sp_pitch = pitch;
        fc_sp_roll  = roll;
    }

    if (!armed) {
        fc_arm(0);
        for (int i = 0; i < 4; i++) {
            g_rc_motors[i] = 0;
        }
        return;
    }

    fc_arm(1);
    for (int i = 0; i < 4; i++) {
        g_rc_motors[i] = g_motor_out[i];   /* 便于对比：飞控实际输出 */
    }
}

/* ---------------- 对外接口 ---------------- */
int rc_rx_byte(uint8_t b)
{
    if (s_in_frame) {
        s_buf[s_idx++] = b;
        if (s_idx >= RC_LEN) {
            s_in_frame = 0;
            s_idx = 0;

            uint16_t got = (uint16_t)(s_buf[14] | ((uint16_t)s_buf[15] << 8));
            if (crc16(s_buf, 14) == got) {
                for (int i = 0; i < RC_LEN; i++) {
                    s_frame[i] = s_buf[i];
                }
                s_new = 1;
                s_last_ms = millis();
                s_active = 1;
                g_rc_frames++;
            } else {
                s_crc_err++;
                g_rc_crc_err = s_crc_err;
            }
        }
        return 1;
    }

    if (b == RC_MAGIC) {
        s_buf[0] = b;
        s_idx = 1;
        s_in_frame = 1;
        return 1;
    }
    return 0;
}

void rc_rx_tick(uint32_t now_ms)
{
    (void)now_ms;
    /* 2026-11-27 关键修正：不能用调用方传进来的 now。
     *
     * main 循环开头捕获了 now，之后才去"排空串口缓冲"；而排空过程中解析到一帧时
     * s_last_ms = millis() 会**比 now 更新**。于是 (now - s_last_ms) 发生无符号下溢，
     * 变成一个约 42 亿的大数 → 每帧都被判成"超时 200ms" → 失控保护疯狂触发
     * （实测 36 次/秒，红灯闪成一片）。
     *
     * 正确做法：在判断的这一刻自己取 millis()。 */
    uint32_t m = millis();

    if (s_new) {
        s_new = 0;
        s_lost = 0;
        apply_frame(s_frame);
    }

    if (s_active && !s_lost && (uint32_t)(m - s_last_ms) > RC_TIMEOUT_MS) {
        s_lost = 1;
        s_need_rearm = 1;      /* 失控后要求飞行员重新拨一次解锁 */
        g_rc_lost_cnt++;
        fc_arm(0);
        motor_stop_all();
        log_printf("\r\n[RC] 失控保护：200ms 无帧，已停桨\r\n");
    }
}

int rc_rx_lost(void)
{
    return s_lost;
}

int rc_rx_active(void)
{
    return s_active;
}

void rc_arm_override(int on)
{
    g_rc_arm_override = on ? 1 : 0;
}

/* Called whenever the FC disarms (fc_arm(0)). A dead PID script must not
 * leave the bench overrides set and keep the drone armed. */
void rc_rx_arm_override_clear(void)
{
    g_rc_arm_override = 0;
    g_rc_stick_override = 0;
}

void rc_rx_print_stats(void)
{
    log_printf("rc: frames=%lu crc_err=%lu seq=%lu lost=%lu\r\n",
               (unsigned long)g_rc_frames, (unsigned long)g_rc_crc_err,
               (unsigned long)g_rc_seq, (unsigned long)g_rc_lost_cnt);
    log_printf("    thr=%lu roll=%ld pitch=%ld yaw=%ld flags=0x%02lX\r\n",
               (unsigned long)g_rc_thr, (long)g_rc_roll, (long)g_rc_pitch,
               (long)g_rc_yaw, (unsigned long)g_rc_flags);
    log_printf("    M1=%lu M2=%lu M3=%lu M4=%lu (arm_override=%d)\r\n",
               (unsigned long)g_rc_motors[0], (unsigned long)g_rc_motors[1],
               (unsigned long)g_rc_motors[2], (unsigned long)g_rc_motors[3],
               g_rc_arm_override);
}
