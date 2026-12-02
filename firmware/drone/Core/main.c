/* 机体固件 v0.3 —— 纯手动电机调试
 *
 * 上电后四路全停，不会自动转。
 * 通过串口（P1-5=TX, P1-6=RX, 115200）手动控制。
 *
 *   m 3 50        M3 转 50%（一直转）
 *   m 3 50 5      M3 转 50%，5 秒后自动停
 *   m all 20 3    四路一起 20%，3 秒
 *   m 0           立即全停
 *   s             立即打印各路状态
 *   t             自检：1→2→3→4 各转 2 秒（20%）
 *   d             I2C 总线扫描
 *   ?             帮助
 *
 * 兜底：30 秒没有新命令自动全停（防止忘记）。
 * 注意：M2 通道硬件有问题（Q2/接插件），测的时候小心。
 */

#include "stm32f4xx.h"
#include "board.h"
#include "clock.h"
#include "uart.h"
#include "led.h"
#include "usb_cdc.h"
#include "imu.h"
#include "i2c.h"
#include "motor.h"
#include "rc_rx.h"
#include "fc.h"
#include "batt.h"
#include "tlm.h"

#include "FreeRTOS.h"
#include "task.h"

#include <string.h>
#include <stdlib.h>
#include <math.h>

#ifndef USE_USB
#define USE_USB 0
#endif

/* ---------------- 调试锚点（SWD 可读） ---------------- */
volatile uint32_t g_stage = 0;
volatile uint32_t g_fault_pc = 0;

/* 事件红灯（D1 的红色灯珠，PA7）总开关：0 = 关掉，方便单独观察蓝灯心跳。
 * 串口命令 "red 0" / "red 1"；也可直接 SWD 写这个符号。 */
volatile uint32_t g_led_red_en = 1;

volatile uint32_t g_fault_lr = 0;
volatile uint32_t g_imu_err = 0;
volatile uint32_t g_cmd_count = 0;
volatile uint32_t g_last_cmd_motor = 0;
volatile uint32_t g_last_cmd_duty = 0;
volatile uint32_t g_uart_rx_bytes = 0;   /* 串口一共收到多少字节（判断线通不通） */
volatile uint32_t g_i2c_count = 0;       /* 软件 I2C 扫描找到的器件数 */
volatile uint8_t  g_i2c_found[8];        /* 找到的器件地址 */
volatile uint32_t g_i2c_c89 = 0, g_i2c_c67 = 0, g_i2c_c45 = 0;
volatile uint8_t  g_i2c_f89[4], g_i2c_f67[4], g_i2c_f45[4];

void hard_fault_report(uint32_t *frame)
{
    g_fault_pc = frame[6];
    g_fault_lr = frame[5];
    g_stage = 0xDEADBEEF;

    /* 立刻把四路电机关掉。
     *
     * 为什么必须在这里做：PWM 是定时器硬件产生的，CPU 卡死时 TIM2/TIM4 会
     * 一直输出最后的占空比 —— 电机就会一直转（2026-11-27 M2 常通那次就是这个
     * 特性放大的，虽然是硬件短路，但软件也没兜底）。
     * 直接写寄存器，不调用 motor_stop_all()：fault 上下文里不能依赖任何软件状态。
     *
     * 0% 占空比 = CCR 0（PWM 是 PWM_HIGH 高有效，见 pwm.c）。 */
    TIM2->CCR1 = 0; TIM2->CCR2 = 0; TIM2->CCR3 = 0; TIM2->CCR4 = 0;
    TIM4->CCR1 = 0; TIM4->CCR2 = 0; TIM4->CCR3 = 0; TIM4->CCR4 = 0;

    /* 故意不喂狗：如果 IWDG 已经开着，2 秒后会复位整机，把所有外设恢复干净。 */
    for (;;) {
    }
}

void HardFault_Handler(void)
{
    __asm volatile(
        "tst lr, #4            \n"
        "ite eq                \n"
        "mrseq r0, msp         \n"
        "mrsne r0, psp         \n"
        "b hard_fault_report   \n");
}

/* ---------------- 常量 ---------------- */
static const uint8_t kConn[5] = { 0, 3, 4, 5, 6 };   /* M1..M4 -> P3..P6 */

/* ---------------- 定时停止 ---------------- */
static uint32_t s_stop_at[5] = { 0, 0, 0, 0, 0 };

/* ---------------- 输入缓冲 ---------------- */
static char     s_line[40];
static int      s_len = 0;
static uint32_t s_last_rx = 0;

/* ---------------- 自检序列 ---------------- */
static int      s_test_on = 0;
static int      s_test_idx = 0;
static int      s_test_phase = 0;
static uint32_t s_test_t = 0;

/* ---------------- 工具 ---------------- */

static int next_int(char **ps)
{
    char *s = *ps;
    while (*s == ' ' || *s == ',' || *s == '=' || *s == ':') {
        s++;
    }
    if (*s < '0' || *s > '9') {
        *ps = s;
        return 0;
    }
    int v = atoi(s);
    while (*s >= '0' && *s <= '9') {
        s++;
    }
    *ps = s;
    return v;
}

static void print_status(void)
{
    log_printf("M1(P3)=%d%%  M2(P4)=%d%%  M3(P5)=%d%%  M4(P6)=%d%%\r\n",
               motor_get(1) / 10, motor_get(2) / 10,
               motor_get(3) / 10, motor_get(4) / 10);
}

/* ---------------- 命令 ---------------- */

static void cmd_scan_i2c(void)
{
    uint8_t found[8];
    int n = i2c_bb_scan(found, 8);
    log_printf("i2c: %d device(s)\r\n", n);
    for (int i = 0; i < n && i < 8; i++) {
        log_printf("  0x%02X\r\n", found[i]);
    }
}

static void handle_line(char *line)
{
    while (*line == ' ') {
        line++;
    }
    if (*line == 0) {
        return;
    }

    if (*line == '?') {
        log_printf("m 3 50 | m 3 50 5 | m all 20 3 | m 0 | s | t | d\r\n");
        log_printf("arm | disarm | rc | batt        (batt = battery voltage)\r\n");
        log_printf("batt sim <mv> | batt prot <0|1> | batt low <mv> | batt crit <mv>\r\n");
        log_printf("batt delay <ms> | batt ramp <ms> | batt hold <ms>\r\n");
        return;
    }
    if (strncmp(line, "batt", 4) == 0) {
        char *p = line + 4;
        while (*p == ' ') {
            p++;
        }
        if (*p == 0) {
            batt_print();
            return;
        }
        if (strncmp(p, "sim", 3) == 0) {
            p += 3;
            int v = next_int(&p);
            g_batt_sim_mv = (v > 0) ? v : 0;
            log_printf("batt: sim = %ld mV (0 = off)\r\n", (long)g_batt_sim_mv);
            return;
        }
        if (strncmp(p, "prot", 4) == 0) {
            p += 4;
            int v = next_int(&p);
            g_batt_prot_en = (v != 0) ? 1u : 0u;
            log_printf("batt: protection = %lu (1 = critical low -> disarm)\r\n",
                       (unsigned long)g_batt_prot_en);
            return;
        }
        if (strncmp(p, "low", 3) == 0) {
            p += 3;
            int v = next_int(&p);
            if (v >= 2500 && v <= 4500) {
                g_batt_low_mv = v;
                log_printf("batt: low threshold = %ld mV\r\n", (long)g_batt_low_mv);
            } else {
                log_printf("usage: batt low <2500-4500>\r\n");
            }
            return;
        }
        if (strncmp(p, "crit", 4) == 0) {
            p += 4;
            int v = next_int(&p);
            if (v >= 2500 && v <= 4500) {
                g_batt_crit_mv = v;
                log_printf("batt: critical threshold = %ld mV\r\n", (long)g_batt_crit_mv);
            } else {
                log_printf("usage: batt crit <2500-4500>\r\n");
            }
            return;
        }
        if (strncmp(p, "delay", 5) == 0) {
            p += 5;
            int v = next_int(&p);
            if (v >= 0 && v <= 60000) {
                g_batt_land_delay_ms = (uint32_t)v;
                log_printf("batt: landing delay = %lu ms\r\n",
                           (unsigned long)g_batt_land_delay_ms);
            } else {
                log_printf("usage: batt delay <0-60000>\r\n");
            }
            return;
        }
        if (strncmp(p, "ramp", 4) == 0) {
            p += 4;
            int v = next_int(&p);
            if (v >= 100 && v <= 120000) {
                g_batt_land_ramp_ms = (uint32_t)v;
                log_printf("batt: landing ramp = %lu ms\r\n",
                           (unsigned long)g_batt_land_ramp_ms);
            } else {
                log_printf("usage: batt ramp <100-120000>\r\n");
            }
            return;
        }
        if (strncmp(p, "hold", 4) == 0) {
            p += 4;
            int v = next_int(&p);
            if (v >= 0 && v <= 60000) {
                g_batt_land_hold_ms = (uint32_t)v;
                log_printf("batt: landing hold = %lu ms\r\n",
                           (unsigned long)g_batt_land_hold_ms);
            } else {
                log_printf("usage: batt hold <0-60000>\r\n");
            }
            return;
        }
        log_printf("usage: batt | batt sim <mv> | batt prot <0|1> | batt low/crit <mv> |"
                   " batt delay/ramp/hold <ms>\r\n");
        return;
    }
    if (strcmp(line, "arm") == 0) {
        rc_arm_override(1);
        int r = fc_arm(1);
        if (r == 0) {
            log_printf("FC: ARMED (thr=%ld)\r\n", (long)fc_sp_thr);
        } else if (r == -2) {
            log_printf("FC: ARM REJECTED - battery critical (%ldmV, need >%ldmV)\r\n",
                       (long)g_batt_mv, (long)g_batt_crit_mv);
            log_printf("    charge the battery first (or 'batt prot 0' only disables landing,"
                       " not this interlock)\r\n");
        } else {
            log_printf("FC: ARM REJECTED - throttle must be <=1060 and sticks centered\r\n");
            log_printf("    now: thr=%ld roll=%ld pitch=%ld yaw=%ld\r\n",
                       (long)fc_sp_thr, (long)fc_sp_roll,
                       (long)fc_sp_pitch, (long)fc_sp_yaw);
        }
        return;
    }
    if (strcmp(line, "disarm") == 0) {
        rc_arm_override(0);
        (void)fc_arm(0);
        motor_stop_all();
        log_printf("FC: DISARMED\r\n");
        return;
    }
    if (strncmp(line, "min ", 4) == 0) {
        int idx = atoi(line + 4);
        char *p2 = line + 4;
        while (*p2 && *p2 != ' ') p2++;
        int v = (*p2) ? atoi(p2 + 1) : -1;
        if (idx >= 1 && idx <= 4 && v >= 0 && v <= 1000) {
            g_motor_min[idx - 1] = (uint32_t)v;
            log_printf("FC: motor%d min = %d permille\r\n", idx, v);
        } else {
            log_printf("usage: min <1-4> <0-1000>\r\n");
        }
        return;
    }
    if (strncmp(line, "stab ", 5) == 0) {
        g_stab_enable = (uint32_t)(atoi(line + 5) ? 1 : 0);
        log_printf("FC: stab (angle loop) = %lu\r\n", (unsigned long)g_stab_enable);
        return;
    }
    if (strcmp(line, "fc") == 0) {
        log_printf("fc: state=%lu loops=%lu thr=%ld\r\n",
                   (unsigned long)g_fc_state, (unsigned long)g_fc_loops,
                   (long)fc_sp_thr);
        log_printf("    sp r=%ld p=%ld y=%ld | ang=%ld,%ld | gyro=%ld,%ld,%ld\r\n",
                   (long)fc_sp_roll, (long)fc_sp_pitch, (long)fc_sp_yaw,
                   (long)g_angle_used[0], (long)g_angle_used[1],
                   (long)g_gyro_used[0], (long)g_gyro_used[1], (long)g_gyro_used[2]);
        log_printf("    rate_sp=%ld,%ld,%ld | pid=%ld,%ld,%ld\r\n",
                   (long)g_rate_sp[0], (long)g_rate_sp[1], (long)g_rate_sp[2],
                   (long)g_pid_out[0], (long)g_pid_out[1], (long)g_pid_out[2]);
        log_printf("    M=%lu,%lu,%lu,%lu | min=%lu,%lu,%lu,%lu\r\n",
                   (unsigned long)g_motor_out[0], (unsigned long)g_motor_out[1],
                   (unsigned long)g_motor_out[2], (unsigned long)g_motor_out[3],
                   (unsigned long)g_motor_min[0], (unsigned long)g_motor_min[1],
                   (unsigned long)g_motor_min[2], (unsigned long)g_motor_min[3]);
        log_printf("    kp=%d/1000 ki=%d/1000 kd=%d/1000 stab=%lu sim=%lu amp=%ld\r\n",
                   (int)(g_kp * 1000), (int)(g_ki * 1000), (int)(g_kd * 1000),
                   (unsigned long)g_stab_enable, (unsigned long)g_sim_mode,
                   (long)g_sim_amp);
        return;
    }
    if (strncmp(line, "red ", 4) == 0) {
        /* red 0 = 关掉事件红灯（方便观察蓝灯心跳）；red 1 = 打开 */
        g_led_red_en = (uint32_t)atoi(line + 4) ? 1u : 0u;
        log_printf("fc: led_red_en=%lu\r\n", (unsigned long)g_led_red_en);
        return;
    }
    if (strncmp(line, "sim ", 4) == 0) {
        int m = atoi(line + 4);
        g_sim_mode = (uint32_t)(m < 0 ? 0 : m);
        log_printf("fc: sim_mode=%lu\r\n", (unsigned long)g_sim_mode);
        return;
    }
    if (strncmp(line, "thr ", 4) == 0) {
        int t = atoi(line + 4);
        if (t < 1000) t = 1000;
        if (t > 2000) t = 2000;
        fc_sp_thr = t;
        log_printf("fc: thr=%ld\r\n", (long)fc_sp_thr);
        return;
    }
    if (strcmp(line, "rc") == 0) {
        rc_rx_print_stats();
        return;
    }
    if (*line == 's' || *line == 'S') {
        print_status();
        return;
    }
    if (*line == 'd' || *line == 'D') {
        cmd_scan_i2c();
        return;
    }
    if (*line == 't' || *line == 'T') {
        s_test_on = 1;
        s_test_idx = 0;
        s_test_phase = 1;
        s_test_t = millis();
        log_printf("selftest: M1..M4, 2s each at 20%%\r\n");
        return;
    }

    char *p = line;
    if (*p == 'm' || *p == 'M') {
        p++;
    }

    /* m all <pct> [sec] */
    {
        char *t = p;
        while (*t == ' ') {
            t++;
        }
        if (strncmp(t, "all", 3) == 0 || strncmp(t, "ALL", 3) == 0) {
            t += 3;
            int pct = next_int(&t);
            int sec = next_int(&t);

            if (pct < 0) pct = 0;
            if (pct > 100) pct = 100;
            if (sec < 0) sec = 0;
            if (sec > 60) sec = 60;

            s_test_on = 0;
            motor_all((uint16_t)(pct * 10));
            uint32_t when = (sec > 0) ? (millis() + (uint32_t)sec * 1000u) : 0u;
            for (int i = 1; i <= 4; i++) {
                s_stop_at[i] = when;
            }
            g_cmd_count++;
            g_last_cmd_motor = 0;
            g_last_cmd_duty = (uint32_t)pct;
            if (sec > 0) {
                log_printf("ALL = %d%%  -> stop in %d s\r\n", pct, sec);
            } else {
                log_printf("ALL = %d%%  (hold, 'm 0' to stop)\r\n", pct);
            }
            return;
        }
    }

    /* m <idx> <pct> [sec] */
    int idx = next_int(&p);
    int pct = next_int(&p);
    int sec = next_int(&p);

    if (idx == 0) {
        s_test_on = 0;
        motor_stop_all();
        for (int i = 1; i <= 4; i++) {
            s_stop_at[i] = 0;
        }
        log_printf("all off\r\n");
        return;
    }
    if (idx < 1 || idx > 4) {
        log_printf("motor must be 1..4\r\n");
        return;
    }

    /* 诊断：把收到的原始行和解析结果都打出来，方便定位 */
    log_printf("[cmd] \"%s\" -> idx=%d pct=%d sec=%d\r\n", line, idx, pct, sec);
    if (pct < 0) pct = 0;
    if (pct > 100) pct = 100;
    if (sec < 0) sec = 0;
    if (sec > 60) sec = 60;

    s_test_on = 0;
    motor_set(idx, (uint16_t)(pct * 10));
    g_cmd_count++;
    g_last_cmd_motor = (uint32_t)idx;
    g_last_cmd_duty = (uint32_t)pct;

    if (sec > 0) {
        s_stop_at[idx] = millis() + (uint32_t)sec * 1000u;
        log_printf("M%d (P%d) = %d%%  -> stop in %d s\r\n", idx, kConn[idx], pct, sec);
    } else {
        s_stop_at[idx] = 0;
        log_printf("M%d (P%d) = %d%%  (hold)\r\n", idx, kConn[idx], pct);
    }
}

/* ---------------- 自检推进 ---------------- */

static void selftest_tick(uint32_t now)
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
 *   蓝灯 LED_B   : 上锁=1Hz 慢闪，解锁=常亮
 *   右绿 LED_GR  : 1Hz 心跳（固件活着）
 *   左绿 LED_GL  : 常亮（供电正常）
 *   左右红 RL/RR : 事件闪烁
 *                   解锁被拒 = 2 次
 *                   失控保护 = 3 次
 *                   上电时闪 N 次 = 上次复位原因
 *                     N=1 POR, 2 NRST, 3 欠压, 4 看门狗, 5 软复位
 */
volatile uint32_t g_reset_cause = 0;
volatile uint32_t g_led_test = 0;      /* 1 = 所有灯常亮（用来确认颜色） */

/* 事件红灯（D1 的红色灯珠，PA7）总开关：0 = 关掉，方便单独观察蓝灯心跳。
 * 用 SWD 写这个变量即可：fc.py 没有专门命令，直接 write32 符号地址。 */

static void led_red(int on)
{
    /* 只用 PA7（D1 的红光，亮度正常）；D2 在 PC13/PC14 备份域，太暗看不到 */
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

static void led_status_tick(uint32_t now)
{
    static uint32_t t_blue = 0, t_evt = 0;
    static int blue = 0;
    static int evt_left = 0, evt_on = 0;
    static uint32_t reject_seen = 0, lost_seen = 0, flip_seen = 0, batt_seen = 0;

    /* 颜色确认模式：1=全亮，2=只亮 PC13(绿)，3=只亮 PC14(红) */
    if (g_led_test) {
        if (g_led_test == 1) {
            for (int i = 0; i < LED_COUNT; i++) {
                led_set((LedId)i, 1);
            }
        } else {
            led_set(LED_GR, (g_led_test == 2) ? 1 : 0);
            led_set(LED_RR, (g_led_test == 3) ? 1 : 0);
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

    /* 心跳：D1（PA6，普通引脚，亮度正常）每 2 秒"双闪"一次
     * 注意：D2 在 PC13/PC14（备份域），驱动只有 ~3mA，天生就暗，所以心跳不放它那儿 */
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

    /* D2（PC13/PC14）：备份域太暗，正式固件里关闭，只用于调试测亮度 */
    led_set(LED_GR, 0);
    led_set(LED_RR, 0);
}

/* ---------------- 地面站遥测（2026-11-30） ----------------
 *
 * 20 Hz 打一行机器可读数据，给 tools/gcs.py 画姿态/波形用。
 * 格式（逗号分隔，字段位置固定）：
 *
 *   $D1,thr,state,roll,pitch,gx,gy,gz,pid_r,pid_p,pid_y,m1,m2,m3,m4,batt_mv,loops
 *
 *   0   $D1      版本标记
 *   1   thr      油门设定 1000..2000
 *   2   state    0=上锁 1=解锁
 *   3   roll     角度（度）
 *   4   pitch    角度（度）
 *   5-7 gx/gy/gz 陀螺（度/秒）
 *   8-10 pid     三轴 PID 输出
 *   11-14 m1..m4 四路输出（‰）
 *   15  batt_mv  电池电压（mV，无效时 0）
 *   16  loops    主循环计数（判断是否复位/卡死）
 *
 * 为什么单独一条：人类看的日志（每 5 秒）和机器解析的流分开，互不干扰。
 * 20 Hz × 约 80 字节 ≈ 1.6 kB/s，占 115200 的 14%。
 */
static void gcs_tick(uint32_t now)
{
    static uint32_t t = 0;
    if ((now - t) < 50u) {
        return;
    }
    t = now;

    int32_t mv = (g_batt_flags & BATT_F_VALID) ? g_batt_mv : 0;

    log_printf("$D1,%ld,%lu,%ld,%ld,%ld,%ld,%ld,%ld,%ld,%ld,%lu,%lu,%lu,%lu,%ld,%lu\r\n",
               (long)fc_sp_thr, (unsigned long)g_fc_state,
               (long)g_angle_used[0], (long)g_angle_used[1],
               (long)g_gyro_used[0], (long)g_gyro_used[1], (long)g_gyro_used[2],
               (long)g_pid_out[0], (long)g_pid_out[1], (long)g_pid_out[2],
               (unsigned long)g_motor_out[0], (unsigned long)g_motor_out[1],
               (unsigned long)g_motor_out[2], (unsigned long)g_motor_out[3],
               (long)mv, (unsigned long)g_fc_loops);
}

/* ================= FreeRTOS tasks ================= */

static TaskHandle_t s_ctl_task = NULL;

volatile uint32_t g_hb_ctl  = 0;
volatile uint32_t g_hb_rc   = 0;
volatile uint32_t g_hb_imu  = 0;
volatile uint32_t g_hb_batt = 0;
volatile uint32_t g_hb_tlm  = 0;
volatile uint32_t g_hb_led  = 0;
volatile uint32_t g_hb_mon  = 0;

/* TIM3 1 kHz: 96 MHz / 96 = 1 MHz, / 1000 = 1 kHz.
 * (The F411 has no TIM6/TIM7; TIM3 is free — TIM2/TIM4 drive the motors.) */
static void tim3_start(void)
{
    RCC->APB1ENR |= RCC_APB1ENR_TIM3EN;
    TIM3->PSC = (uint16_t)((clock_get_hz() / 1000000u) - 1u);
    TIM3->ARR = 1000u - 1u;
    TIM3->DIER = TIM_DIER_UIE;
    TIM3->EGR = TIM_EGR_UG;
    TIM3->SR = 0;
    NVIC_SetPriority(TIM3_IRQn, configLIBRARY_MAX_SYSCALL_INTERRUPT_PRIORITY);
    NVIC_EnableIRQ(TIM3_IRQn);
    TIM3->CR1 = TIM_CR1_CEN;
}

void TIM3_IRQHandler(void)
{
    TIM3->SR = ~TIM_SR_UIF;
    BaseType_t woken = pdFALSE;
    vTaskNotifyGiveFromISR(s_ctl_task, &woken);
    portYIELD_FROM_ISR(woken);
}

/* Priority 7: 1 kHz control. The IMU runs in its own 100 Hz task (prio 5),
 * so this task never blocks on the bit-banged I2C. */
static void control_task(void *arg)
{
    (void)arg;
    tim3_start();

    for (;;) {
        ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
        uint32_t now = millis();

        motor_tick(now);
        for (int i = 1; i <= 4; i++) {
            if (s_stop_at[i] != 0 && (int32_t)(now - s_stop_at[i]) >= 0) {
                s_stop_at[i] = 0;
                motor_set(i, 0);
                log_printf("M%d (P%d) auto stop\r\n", i, kConn[i]);
            }
        }

        fc_step();
        g_hb_ctl++;
    }
}

/* Priority 5: 100 Hz IMU. The software I2C may be stretched by the 1 kHz
 * control task; I2C tolerates that (the MPU6050 has no SCL timeout). */
static void sensor_task(void *arg)
{
    (void)arg;
    TickType_t last = xTaskGetTickCount();

    for (;;) {
        imu_update(0.01f);
        g_hb_imu++;
        vTaskDelayUntil(&last, pdMS_TO_TICKS(10));
    }
}

/* Priority 6: UART1 = RC frames + CLI, 1 kHz poll. */
static void rc_task(void *arg)
{
    (void)arg;
    for (;;) {
        uint32_t now = millis();
        char ch;

        while (uart_try_read(&ch)) {
            s_last_rx = now;
            g_uart_rx_bytes++;

            if (rc_rx_byte((uint8_t)ch)) {
                continue;
            }

            uart_write_byte((uint8_t)ch);
            if (ch == '\r' || ch == '\n') {
                if (s_len > 0) {
                    s_line[s_len] = 0;
                    handle_line(s_line);
                    s_len = 0;
                }
            } else if (s_len < (int)sizeof(s_line) - 1) {
                s_line[s_len++] = ch;
            }
        }
        if (s_len > 0 && (now - s_last_rx) > 1000) {
            s_line[s_len] = 0;
            log_printf("\r\n");
            handle_line(s_line);
            s_len = 0;
        }

        rc_rx_tick(now);
        g_hb_rc++;
        vTaskDelay(1);
    }
}

/* Priority 4: USART2 battery frames, 1 kHz drain. */
static void battery_task(void *arg)
{
    (void)arg;
    for (;;) {
        batt_tick(millis());
#if USE_USB
        usb_poll();
#endif
        g_hb_batt++;
        vTaskDelay(1);
    }
}

/* Priority 3: 20 Hz telemetry + 5 Hz debug prints. */
static void telemetry_task(void *arg)
{
    (void)arg;
    TickType_t last = xTaskGetTickCount();
    uint32_t t_status = 0;
    uint32_t t_imu_print = 0;

    for (;;) {
        uint32_t now = millis();

        if ((now - t_imu_print) >= 200) {
            t_imu_print = now;
            const Imu *im = imu_get();
            if (!im->ok) {
                log_printf("IMU NO_IMU (addr=0x%02X)\r\n", im->addr);
            } else {
                long ax = (long)(im->ax * 1000.0f);
                long ay = (long)(im->ay * 1000.0f);
                long az = (long)(im->az * 1000.0f);
                long mag = (long)(sqrtf(im->ax * im->ax + im->ay * im->ay
                                        + im->az * im->az) * 1000.0f);
                const char *st = (mag > 700 && mag < 1300) ? "OK" : "ACC_BAD";
                log_printf("IMU ROLL=%+5ld PITCH=%+5ld | GX=%+5ld GY=%+5ld GZ=%+5ld"
                           " | AX=%+6ld AY=%+6ld AZ=%+6ld |a|=%5ld T=%4ld ST=%s\r\n",
                           (long)(im->roll * 10.0f), (long)(im->pitch * 10.0f),
                           (long)(im->gx * 10.0f), (long)(im->gy * 10.0f),
                           (long)(im->gz * 10.0f),
                           ax, ay, az, mag,
                           (long)(im->temp * 10.0f), st);
            }
        }

        if ((now - t_status) >= 5000) {
            t_status = now;
            print_status();
            batt_print();
        }

        gcs_tick(now);
        tlm_tick(now);
        g_hb_tlm++;
        vTaskDelayUntil(&last, pdMS_TO_TICKS(20));
    }
}

/* Priority 2: LEDs / selftest, 10 Hz. */
static void led_task(void *arg)
{
    (void)arg;
    for (;;) {
        uint32_t now = millis();
        selftest_tick(now);
        led_status_tick(now);
        g_hb_led++;
        vTaskDelay(10);
    }
}

/* Priority 1: heartbeat monitor. Only kicks the IWDG if every task is alive. */
static void monitor_task(void *arg)
{
    (void)arg;
    uint32_t last[6] = {0, 0, 0, 0, 0, 0};

    for (;;) {
        vTaskDelay(1000);
        uint32_t cur[6] = {g_hb_ctl, g_hb_rc, g_hb_imu,
                           g_hb_batt, g_hb_tlm, g_hb_led};
        int ok = 1;
        for (int i = 0; i < 6; i++) {
            if (cur[i] == last[i]) {
                ok = 0;
            }
            last[i] = cur[i];
        }
        if (ok) {
            wdg_kick();
        }
        g_hb_mon++;
    }
}

void vApplicationStackOverflowHook(TaskHandle_t xTask, char *pcTaskName)
{
    (void)xTask;
    (void)pcTaskName;
    taskDISABLE_INTERRUPTS();
    for (;;) {
    }
}

void vApplicationMallocFailedHook(void)
{
    taskDISABLE_INTERRUPTS();
    for (;;) {
    }
}

int main(void)
{
    g_stage = 1;
    clock_init();
    g_stage = 2;
    uart_init();
    g_stage = 3;
    led_init();
    g_stage = 4;
    g_stage = 5;
    motor_init();
    fc_init();
    batt_init();
    tlm_init();

#if CLK_MHZ >= 48
    /* USB CDC 默认关闭：飞行/台架都不需要它，而它一旦初始化，
     * 没插主机时可能产生中断风暴，把 1 kHz 主循环拖到几十 Hz
     * （2026-11-26 实测：开着 USB 时 g_fc_loops 只有 36/s，心跳灯都看不出闪）。
     * 需要 USB 虚拟串口时用 -DUSE_USB=1 编译。 */
#  if USE_USB
    usb_init();
#  endif
#endif

    log_printf("\r\n\r\n=== nobodyplane DRONE v0.3 (manual motor debug) ===\r\n");
    log_printf("core clock : %lu Hz\r\n", (unsigned long)clock_get_hz());
    log_printf("device id  : 0x%03lX\r\n", (unsigned long)(DBGMCU->IDCODE & 0xFFFu));
    log_printf("uart       : P1-5(TX) P1-6(RX) @115200\r\n");
    log_printf("batt       : nRF51 P0.04/AIN5 -> USART2 PA3 @115200 (type 0x03)\r\n\r\n");
    log_printf("ALL MOTORS OFF. commands:\r\n");
    log_printf("  m 3 50      M3 50%% hold\r\n");
    log_printf("  m 3 50 5    M3 50%% for 5 s\r\n");
    log_printf("  m all 20 3  all 20%% for 3 s\r\n");
    log_printf("  m 0 / s / t / d / ?\r\n\r\n");
    log_printf("NO PROPS!\r\n\r\n");

    /* 串口助手里看 IMU 的列说明（纯 ASCII，任何终端都能显示） */
    log_printf("IMU line format (5 Hz):\r\n");
    log_printf("  IMU ROLL=xx.x PITCH=xx.x | GX=xx.x GY=xx.x GZ=xx.x"
               " | AX=xxxx AY=xxxx AZ=xxxx |a|=xxxx T=xx.x ST=OK\r\n");
    log_printf("  ROLL/PITCH = deg x10,  G* = deg/s x10,  A* = g x1000,"
               "  |a| = g x1000 (rest ~1000)\r\n");
    log_printf("  ST=OK      -> accel trusted, angle corrected by gravity\r\n");
    log_printf("  ST=ACC_BAD -> |a| out of 0.7~1.3 g, angle is gyro-only and will drift\r\n");
    log_printf("  ST=NO_IMU  -> chip not detected\r\n\r\n");

    /* LED 状态灯：自检 + 用红灯闪 N 次报告上次复位原因 */
    led_status_init();

    g_stage = 6;

    /* 先用 GPIO 软件模拟 I2C 扫三组可能的引脚，绕开硬件 I2C：
     *   PB8/PB9（板载 IMU，代码默认）
     *   PB6/PB7（I2C1 的另一组复用脚）
     *   PB4/PB5（P1 外接模块）
     */
    {
        int n;

        n = i2c_bb_scan2(8, 9, (uint8_t *)g_i2c_f89, 4);
        g_i2c_c89 = (uint32_t)(n < 0 ? 0 : n);

        n = i2c_bb_scan2(6, 7, (uint8_t *)g_i2c_f67, 4);
        g_i2c_c67 = (uint32_t)(n < 0 ? 0 : n);

        n = i2c_bb_scan2(4, 5, (uint8_t *)g_i2c_f45, 4);
        g_i2c_c45 = (uint32_t)(n < 0 ? 0 : n);

        log_printf("i2c scan PB8/9=%lu PB6/7=%lu PB4/5=%lu\r\n",
                   (unsigned long)g_i2c_c89, (unsigned long)g_i2c_c67,
                   (unsigned long)g_i2c_c45);
        g_i2c_count = g_i2c_c89 + g_i2c_c67 + g_i2c_c45;
        for (int i = 0; i < (int)g_i2c_c89 && i < 4; i++) log_printf("  PB8/9: 0x%02X\r\n", g_i2c_f89[i]);
        for (int i = 0; i < (int)g_i2c_c67 && i < 4; i++) log_printf("  PB6/7: 0x%02X\r\n", g_i2c_f67[i]);
        for (int i = 0; i < (int)g_i2c_c45 && i < 4; i++) log_printf("  PB4/5: 0x%02X\r\n", g_i2c_f45[i]);
    }

    int imu_ret = imu_init();
    g_imu_err = (uint32_t)(imu_ret < 0 ? -imu_ret : 0);
    if (imu_ret == 0) {
        log_printf("imu: ok at 0x%02X\r\n", imu_get()->addr);
        /* 零偏校准：采样 300 次（约 0.6 秒），期间机体必须静止 */
        log_printf("imu: calibrating, keep the board still...\r\n");
        imu_calibrate(300);
        log_printf("imu: calibrated\r\n\r\n");
    } else {
        log_printf("imu: not found (err=%d)\r\n\r\n", imu_ret);
    }

    xTaskCreate(control_task,   "ctl",  512, NULL, 7, &s_ctl_task);
    xTaskCreate(rc_task,        "rc",   512, NULL, 6, NULL);
    xTaskCreate(sensor_task,    "imu",  384, NULL, 5, NULL);
    xTaskCreate(battery_task,   "batt", 384, NULL, 4, NULL);
    xTaskCreate(telemetry_task, "tlm",  384, NULL, 3, NULL);
    xTaskCreate(led_task,       "led",  256, NULL, 2, NULL);
    xTaskCreate(monitor_task,   "mon",  256, NULL, 1, NULL);

    log_printf("tasks: ctl=1kHz rc=1kHz imu=100Hz batt=1kHz tlm=20Hz led=10Hz mon=1Hz\r\n");
    log_printf("heap free: %lu bytes\r\n", (unsigned long)xPortGetFreeHeapSize());

    vTaskStartScheduler();

    /* vTaskStartScheduler() only returns if the idle task could not be created. */
    for (;;) {
    }
}
