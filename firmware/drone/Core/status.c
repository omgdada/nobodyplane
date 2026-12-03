#include "status.h"
#include "main.h"
#include "stm32f4xx.h"
#include "led.h"
#include "motor.h"
#include "clock.h"
#include "fc.h"
#include "rc_rx.h"
#include "batt.h"
#include "uart.h"

/* ---------------- 自检序列 ---------------- */
static int      s_test_on = 0;
static int      s_test_idx = 0;
static int      s_test_phase = 0;
static uint32_t s_test_t = 0;

/* ---------------- 自检推进 ---------------- */

void selftest_tick(uint32_t now)
{
    if (!s_test_on) {
        return;
    }
    uint32_t wait = (s_test_phase == 0) ? 2000u : 500u;
    if ((now - s_test_t) < wait) {
        return;
    }
    s_test_t = now;

    if (s_test_phase == 0) {
        motor_set(s_test_idx, 0);
        log_printf("M%d OFF\r\n", s_test_idx);
        s_test_phase = 1;
    } else {
        s_test_idx++;
        if (s_test_idx > 4) {
            s_test_on = 0;
            motor_stop_all();
            log_printf("selftest done\r\n");
            return;
        }
        motor_set(s_test_idx, 200);      /* 20% */
        log_printf("M%d (P%d) ON\r\n", s_test_idx, kConn[s_test_idx]);
        s_test_phase = 0;
    }
}

/* ---------------- main ---------------- */

/* ---------------- 状态灯 ----------------
 *   DS2 蓝 (PB12) : 上锁 1Hz / 解锁常亮 / 失控也常亮
 *   D1  蓝 (PA6)  : 每 2 秒双闪心跳
 *   D1  红 (PA7)  : 事件 N 短闪（解锁被拒2/失控3/翻转4/低压5）；上电闪复位原因
 *   D2  蓝 (PC14) : 上锁 1Hz / 解锁常亮
 *   D2  红 (PC13) : 失控常亮
 *
 *   注意：D1 的 G 网络（PA6）是蓝、R 网络（PA7）是红；
 *         D2 的 G 网络（PC13）是红、R 网络（PC14）是蓝，两对方向相反。
 *   上电 N 次：1 POR, 2 NRST, 3 欠压, 4 看门狗, 5 软复位
 */
volatile uint32_t g_reset_cause = 0;
volatile uint32_t g_led_test = 0;      /* 1 = 所有灯常亮（用来确认颜色） */

/* 事件红灯（D1 的红色灯珠，PA7）总开关：0 = 关掉，方便单独观察蓝灯心跳。
 * 用 SWD 写这个变量即可：fc.py 没有专门命令，直接 write32 符号地址。 */

static void led_red(int on)
{
    /* D1 red LED = PA7 (net LED_R_L). */
    led_set(LED_RL, on);
}

static void led_blink_red(int times)
{
    for (int i = 0; i < times; i++) {
        led_red(1);
        delay_ms(120);
        led_red(0);
        delay_ms(200);
    }
}

static void led_status_init(void)
{
    uint32_t csr = RCC->CSR;

    if (csr & (1u << 29))      { g_reset_cause = 4; }   /* IWDG */
    else if (csr & (1u << 25)) { g_reset_cause = 3; }   /* BOR  欠压 */
    else if (csr & (1u << 28)) { g_reset_cause = 5; }   /* SFT  软复位 */
    else if (csr & (1u << 26)) { g_reset_cause = 2; }   /* PIN  NRST */
    else                       { g_reset_cause = 1; }   /* POR  上电 */
    RCC->CSR |= (1u << 24);                             /* 清标志 */

    /* 全亮自检 */
    for (int i = 0; i < LED_COUNT; i++) {
        led_set((LedId)i, 1);
    }
    delay_ms(150);
    for (int i = 0; i < LED_COUNT; i++) {
        led_set((LedId)i, 0);
    }
    delay_ms(200);

    /* 红灯闪 N 次 = 上次复位原因 */
    led_blink_red((int)g_reset_cause);
    delay_ms(300);
}

void led_status_tick(uint32_t now)
{
    static uint32_t t_blue = 0, t_evt = 0;
    static int blue = 0;
    static int evt_left = 0, evt_on = 0;
    static uint32_t reject_seen = 0, lost_seen = 0, flip_seen = 0, batt_seen = 0;

    /* 颜色确认模式：1=全亮，2=只亮 D2 蓝(PC14)，3=只亮 D2 红(PC13) */
    if (g_led_test) {
        if (g_led_test == 1) {
            for (int i = 0; i < LED_COUNT; i++) {
                led_set((LedId)i, 1);
            }
        } else {
            led_set(LED_RR, (g_led_test == 2) ? 1 : 0);   /* blue */
            led_set(LED_GR, (g_led_test == 3) ? 1 : 0);   /* red */
            led_set(LED_B, 0);
            led_set(LED_GL, 0);
            led_set(LED_RL, 0);
        }
        return;
    }

    /* 事件来源 */
    if (g_fc_reject != reject_seen) {
        reject_seen = g_fc_reject;
        evt_left = 2;                       /* 解锁被拒：2 次 */
    }
    if (g_rc_lost_cnt != lost_seen) {
        lost_seen = g_rc_lost_cnt;
        evt_left = 3;                       /* 失控保护：3 次 */
    }
    if (g_flip_trig != flip_seen) {
        flip_seen = g_flip_trig;
        evt_left = 4;                       /* 翻转保护：4 次 */
    }
    if (g_batt_alarm_cnt != batt_seen) {
        batt_seen = g_batt_alarm_cnt;
        evt_left = 5;                       /* 低电压告警：5 次 */
    }

    /* 蓝灯：解锁常亮 / 上锁慢闪 */
    if (g_fc_state) {
        if (!blue) {
            blue = 1;
            led_set(LED_B, 1);
        }
    } else if ((now - t_blue) >= 500) {
        t_blue = now;
        blue = !blue;
        led_set(LED_B, blue);
    }

    /* 心跳：D1 蓝灯（PA6，网络名 LED_G_L）每 2 秒"双闪"一次 */
    {
        uint32_t ph = now % 2000u;
        int hb = (ph < 100u) || (ph >= 250u && ph < 350u);
        led_set(LED_GL, hb);
    }

    /* 事件闪烁：红
     *
     * 2026-11-27：新增 g_led_red_en 开关。
     * 现象：M4（左前）那颗 D1 里的**红灯**在不停地间隔闪，蓝灯（心跳）正常。
     * 红灯 = 事件灯（解锁被拒 2 次 / 失控 3 次 / 翻转 4 次 / 低压 5 次），
     * 一直闪说明某个事件计数在持续增长（最可能是失控保护：链路偶尔 >200ms 没帧）。
     * 排查时先把红灯关掉，免得干扰观察；关掉前请先读一次计数器确认是谁在触发。
     */
    if (g_led_red_en == 0) {
        if (evt_on) {
            evt_on = 0;
            led_red(0);
        }
    } else if (evt_left > 0) {
        if ((now - t_evt) >= 150) {
            t_evt = now;
            evt_on = !evt_on;
            led_red(evt_on);
            if (!evt_on) {
                evt_left--;
            }
        }
    } else if (evt_on) {
        evt_on = 0;
        led_red(0);
    }

    /* D2: PC14 is the BLUE LED (net LED_R_R), PC13 is the RED LED (net
     * LED_G_R) — the net names are inverted. VBAT-domain, so dim.
     *   armed    = blue solid
     *   failsafe = red solid
     *   disarmed = blue 1 Hz
     */
    if (g_fc_state == 4) {
        led_set(LED_GR, 1);                           /* red: failsafe */
        led_set(LED_RR, 0);
    } else if (g_fc_state == 1) {
        led_set(LED_GR, 0);
        led_set(LED_RR, 1);                           /* blue: armed */
    } else {
        led_set(LED_GR, 0);
        led_set(LED_RR, (int)((now / 500u) & 1u));    /* blue: disarmed */
    }
}

/* Public wrappers: main.c only needs these three entry points. */
void status_init(void)
{
    led_status_init();
}

void status_tick(uint32_t now)
{
    selftest_tick(now);
    led_status_tick(now);
}

void status_selftest_start(void)
{
    s_test_on = 1;
    s_test_idx = 0;
    s_test_phase = 1;
    s_test_t = millis();
}

void status_selftest_stop(void)
{
    s_test_on = 0;
}
