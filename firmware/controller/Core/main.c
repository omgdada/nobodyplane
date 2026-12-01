/* 手柄固件 v0.1 —— 第 1 步：摇杆 + 按键 + OLED
 *
 * 上电后：OLED 显示 4 个摇杆的位置和电池电压，USART1(115200) 打印原始值。
 * 插上 USB 转串口看 PA9(TX) 就能看到日志。
 */

#include "stm32f1xx.h"
#include "board.h"
#include "clock.h"
#include "uart.h"
#include "adc.h"
#include "stick.h"
#include "keys.h"
#include "oled.h"
#include <string.h>     /* strcat / strcpy */
#include <stdio.h>      /* snprintf */
#include "nrf24.h"
#include "rc.h"
#include "tlm.h"

#include <stdio.h>

/* ---------------------------------------------------------------- GPIO */

static void gpio_init(void)
{
    RCC->APB2ENR |= RCC_APB2ENR_IOPAEN | RCC_APB2ENR_IOPBEN
                  | RCC_APB2ENR_IOPCEN | RCC_APB2ENR_AFIOEN;

    /* 关掉 JTAG，只保留 SWD（PB3 要当 LED 用；PB4 空出来） */
    AFIO->MAPR = (AFIO->MAPR & ~AFIO_MAPR_SWJ_CFG) | AFIO_MAPR_SWJ_CFG_JTAGDISABLE;

    /* LED0 = PB7，LED1 = PB3，推挽输出 2MHz */
    GPIOB->CRL = (GPIOB->CRL & ~(0xFu << 28)) | (0x2u << 28);
    GPIOB->CRL = (GPIOB->CRL & ~(0xFu << 12)) | (0x2u << 12);

    /* 蜂鸣器 PC14 推挽输出 */
    GPIOC->CRH = (GPIOC->CRH & ~(0xFu << 24)) | (0x2u << 24);

    /* 按键：上拉输入（0b1000），按下 = 低电平
     *   KEY_L = PB11, KEY_STICK1 = PB10, KEY_STICK2 = PA8, KEY_R = PC15
     *   NRF_IRQ = PC13 也先当输入上拉 */
    GPIOB->CRH = (GPIOB->CRH & ~(0xFu << 12)) | (0x8u << 12);
    GPIOB->CRH = (GPIOB->CRH & ~(0xFu << 8))  | (0x8u << 8);
    GPIOA->CRH = (GPIOA->CRH & ~(0xFu << 0))  | (0x8u << 0);
    GPIOC->CRH = (GPIOC->CRH & ~(0xFu << 28)) | (0x8u << 28);
    GPIOC->CRH = (GPIOC->CRH & ~(0xFu << 20)) | (0x8u << 20);

    /* 上电默认关灯、关蜂鸣器 */
    DS2_PORT->BSRR = (1u << DS2_PIN);
    DS3_PORT->BSRR = (1u << DS3_PIN);
    BEEP_PORT->BRR  = (1u << BEEP_PIN);
}

/* ---------------------------------------------------------------- 显示 */

/* 射频诊断模式：
 *   0 = 正常，100Hz 发 RC 帧
 *   1 = CE 输出 1Hz 方波（找 pin 1 用）
 *   2 = 持续满功率发射（量 VDD_PA 用）
 *
 * 切换方式（两种，任选）：
 *   a) 按右侧按键 KEY_R（或左摇杆按下）手动循环
 *   b) 开机时按住不放：见下
 *
 * ⚠️ 2026-11-24 修正：**删除了"上电自动切诊断模式"**。
 *    原逻辑是"10 秒自动进 M1、60 秒自动进 M2"，本意是方便测 VDD_PA，
 *    但它会在起飞 1 分钟后把手柄切到 M2 —— M2 发的是**固定 thr=1500、摇杆全 0**
 *    的帧，等于**空中失去操控**。现在只能手动按键切换，正常运行永远是 M0。
 */
static int     s_rf_mode = 0;
static uint8_t s_manual = 0;      /* 用户按过键就不再自动切换 */

/* 串口文本日志开关：默认 0（不打印），避免和 RC 二进制帧抢串口带宽。
 * 需要看摇杆/电池数值时，用 SWD 把 g_log_tx 写 1。 */
volatile uint32_t g_log_tx = 0;

/* 台架测试用：非 0 时用它代替真实电池电压（mV），方便验证"低电灯语"。
 * 例：SWD 写 3400 → LED1 应每 2 秒闪一下。 */
volatile uint32_t g_batt_mv_sim = 0;

/* ---- 解锁状态（组合键锁存）----
 * KEY_L + KEY_R 同时按住 3 秒 → 切换"解锁/上锁"。
 * 解锁后即使松手也保持（F_ARM 每帧都发），油门持续有效。 */
#define ARM_COMBO_MS 3000u
static int      s_armed_latch = 0;     /* 1 = 已解锁（锁存） */
static uint32_t s_combo_ms = 0;        /* 组合键按下的起始时刻 */
static uint8_t  s_combo_latched = 0;   /* 同一次按住只切换一次 */

static void rf_set_mode(int m)
{
    /* 2026-11-27：模式没变就直接返回 —— 这个函数会打印 ~110 字节日志，
     * 如果被放进热循环调用（曾经每 10ms 调一次），会以 100 次/秒把串口灌满。 */
    if (m == s_rf_mode) {
        return;
    }
    nrf_standby();
    s_rf_mode = m;
    if (m != 2) {
        nrf_flush_tx();           /* 清掉 M2 堆在 FIFO 里的数据 */
    }
    log_printf("\r\n[RF MODE %d] %s\r\n", s_rf_mode,
               (s_rf_mode == 0) ? "normal 100Hz TX" :
               (s_rf_mode == 1) ? "CE 1Hz square (find pin 1)" :
                                  "continuous max TX (measure VDD_PA)");
    log_printf("             CONFIG=0x%02X RF_SETUP=0x%02X STATUS=0x%02X OBSERVE=0x%02X\r\n",
               nrf_read_reg(0x00), nrf_read_reg(0x06),
               nrf_read_reg(0x07), nrf_read_reg(0x08));
}

/* 手柄电量图标：24x9 外框 + 正极，内部按 3.2V..4.2V 填充。
 * 填充从 x+1 开始，紧贴左/上/下边框，避免中间出现一条黑线。
 * 低电（<3.5V）时内部填充闪烁；mv<2.0V 视为 SW1 在充电档，画空框。 */
static void draw_battery_icon(int x, int y, int w, int h,
                              uint32_t mv, uint32_t now)
{
    int pct;

    if (mv >= 4200u) {
        pct = 100;
    } else if (mv <= 3200u) {
        pct = 0;
    } else {
        pct = (int)((mv - 3200u) * 100u / 1000u);
    }

    /* 外框 + 正极 */
    oled_frame(x, y, w, h);
    for (int j = 0; j < 3; j++) {
        oled_pixel(x + w, y + 3 + j, 1);
        oled_pixel(x + w + 1, y + 3 + j, 1);
    }

    /* 低电闪烁：每 400ms 灭一次填充，外框始终保留 */
    int low = (mv > 2000u) && (mv < 3500u);
    if (low && ((now / 400u) & 1u)) {
        return;
    }

    /* 内部填充：22px 宽，紧贴边框（x+1..x+w-2） */
    int fill = (w - 2) * pct / 100;
    for (int i = 0; i < fill; i++) {
        for (int j = 1; j < h - 1; j++) {
            oled_pixel(x + 1 + i, y + j, 1);
        }
    }
}

/* ---------------- 统一标题栏：标题 + 页码点 + 分隔线 ---------------- */
#define PAGE_COUNT 4
static int s_page = 0;

static void draw_header(const char *title)
{
    oled_str(0, 0, title);

    int x = 128 - PAGE_COUNT * 6 - 2;
    for (int i = 0; i < PAGE_COUNT; i++) {
        if (i == s_page) {
            oled_fill_rect(x + i * 6, 1, 4, 4, 1);
        } else {
            oled_frame(x + i * 6, 1, 4, 4);
        }
    }
    oled_hline(0, 9, 128);
}

static void draw_flight(uint32_t now)
{
    char buf[24];
    int y;

    if (s_rf_mode != 0) {
        draw_header("RF DIAG");
        snprintf(buf, sizeof(buf), "M%d %s", s_rf_mode,
                 (s_rf_mode == 1) ? "CE 1Hz" : "RF FULL");
        oled_str(0, 12, buf);
        snprintf(buf, sizeof(buf), "TX %lu", (unsigned long)nrf_sent());
        oled_str(0, 21, buf);
        snprintf(buf, sizeof(buf), "CFG %02X", nrf_read_reg(0x00));
        oled_str(0, 30, buf);
        if (s_rf_mode == 1) {
            oled_str(0, 48, "FIND THE PIN");
            oled_str(0, 56, "BLINKS 1Hz");
        } else {
            oled_str(0, 48, "MEASURE C5 PAD");
            oled_str(0, 56, "SHOULD BE 1.8V");
        }
        return;
    }

    draw_header("FLIGHT");
    oled_str(80, 0, s_armed_latch ? "ARM" : "DIS");

    y = 12;
    oled_str(0, y, "ROL");
    oled_bar(30, y, 96, 7, stick_get(ST_ROLL)->value, 500);

    y = 21;
    oled_str(0, y, "PIT");
    oled_bar(30, y, 96, 7, stick_get(ST_PITCH)->value, 500);

    y = 30;
    oled_str(0, y, "YAW");
    oled_bar(30, y, 96, 7, stick_get(ST_YAW)->value, 500);

    y = 39;
    oled_str(0, y, "THR");
    /* 油门没有中位（杆不回中），用"从左到右"的百分比条 + 数字 */
    {
        int32_t pm = stick_throttle_permille();
        char tb[8];
        snprintf(tb, sizeof(tb), "%3ld%%", (long)(pm / 10));
        oled_str(104, y, tb);
        oled_bar_pos(30, y, 68, 7, (int)pm, 1000);
    }

    {
        uint32_t hmv = g_batt_mv_sim ? g_batt_mv_sim : stick_battery_mv();
        uint32_t dmv = g_drone_valid ? g_drone_mv : 0;

        if (hmv > 2000u && hmv < 6000u) {
            snprintf(buf, sizeof(buf), "H%lu.%02luV",
                     (unsigned long)(hmv / 1000), (unsigned long)((hmv % 1000) / 10));
        } else {
            strcpy(buf, "H--.-V");          /* 没接电池 / SW1 不在 BAT 档 */
            hmv = 0;
        }
        oled_str(0, 48, buf);
        draw_battery_icon(38, 48, 18, 8, hmv, now);

        if (g_drone_valid) {
            snprintf(buf, sizeof(buf), "D%lu.%02luV",
                     (unsigned long)(dmv / 1000), (unsigned long)((dmv % 1000) / 10));
        } else {
            strcpy(buf, "D--.-V");
        }
        oled_str(64, 48, buf);
        draw_battery_icon(102, 48, 18, 8, dmv, now);
    }

    /* 第 56 行：链路状态（按键状态只放在 DEBUG 页，飞行页不显示） */
    if (g_drone_valid) {
        oled_str(0, 56, "LINK OK");
    } else {
        oled_str(0, 56, "LINK --");
    }
}

/* ---------------- 第 2 页：电池/链路 ---------------- */

static void key_string(char *kb)
{
    kb[0] = 0;
    if (keys_down(KEY_L)) {
        strcat(kb, "L");
    }
    if (keys_down(KEY_R)) {
        if (kb[0]) strcat(kb, "+");
        strcat(kb, "R");
    }
    if (keys_down(KEY_STICK1)) {
        if (kb[0]) strcat(kb, "+");
        strcat(kb, "STOP");
    }
    if (keys_down(KEY_STICK2)) {
        if (kb[0]) strcat(kb, "+");
        strcat(kb, "S2");
    }
    if (!kb[0]) {
        strcpy(kb, "-");
    }
}

static const char *batt_status(uint32_t mv, int valid)
{
    if (!valid || mv <= 2000u || mv >= 6000u) {
        return "--";
    }
    if (mv <= 3300u) {
        return "CRIT";
    }
    if (mv <= 3500u) {
        return "LOW";
    }
    return "OK";
}

static void draw_batt_row(int y, char label, uint32_t mv, int valid, uint32_t now)
{
    char b[20];
    if (valid && mv > 2000u && mv < 6000u) {
        snprintf(b, sizeof(b), "%c %lu.%02luV", label,
                 (unsigned long)(mv / 1000), (unsigned long)((mv % 1000) / 10));
    } else {
        snprintf(b, sizeof(b), "%c --.-V", label);
    }
    oled_str(0, y, b);
    draw_battery_icon(46, y - 1, 24, 9, valid ? mv : 0, now);
    oled_str(76, y, batt_status(mv, valid));
}

static void draw_battery_page(uint32_t now)
{
    uint32_t hmv = g_batt_mv_sim ? g_batt_mv_sim : stick_battery_mv();
    int hvalid = (hmv > 2000u && hmv < 6000u);

    draw_header("BATTERY");

    draw_batt_row(12, 'H', hmv, hvalid, now);
    draw_batt_row(24, 'D', g_drone_mv, (int)g_drone_valid, now);

    oled_str(0, 40, "LOW 3.50 CRIT 3.30");
    oled_str(0, 50, "H=HAND D=DRONE");
}

/* ---------------- 第 3 页：机体遥测姿态 ---------------- */

static void draw_telemetry_page(void)
{
    char buf[24];
    int32_t roll  = g_drone_valid ? g_drone_roll : 0;
    int32_t pitch = g_drone_valid ? g_drone_pitch : 0;
    int32_t yawr  = g_drone_valid ? g_drone_yawr : 0;

    draw_header("TELEMETRY");

    if (g_drone_valid) {
        snprintf(buf, sizeof(buf), "STATE %s",
                 (g_drone_state == 2) ? "ARMED" : "DISARM");
    } else {
        strcpy(buf, "STATE --");
    }
    oled_str(0, 12, buf);

    if (g_drone_valid) {
        snprintf(buf, sizeof(buf), "HEALTH %02lX AGE %luMS",
                 (unsigned long)g_drone_health,
                 (unsigned long)(g_drone_age_ms > 9999u ? 9999u : g_drone_age_ms));
    } else {
        strcpy(buf, "HEALTH -- AGE --");
    }
    oled_str(0, 21, buf);

    oled_str(0, 31, "ROL");
    oled_bar(30, 31, 96, 7, (int)roll, 900);

    oled_str(0, 40, "PIT");
    oled_bar(30, 40, 96, 7, (int)pitch, 900);

    oled_str(0, 49, "YAW");
    oled_bar(30, 49, 96, 7, (int)yawr, 500);

    snprintf(buf, sizeof(buf), "T%lu C%lu L%lu",
             (unsigned long)g_drone_frames, (unsigned long)g_drone_crc,
             (unsigned long)g_drone_lost_cnt);
    oled_str(0, 58, buf);
}

/* ---------------- 第 4 页：射频/调试 ---------------- */

static void draw_debug_page(void)
{
    char buf[24];
    char kb[20];

    draw_header("DEBUG");

    snprintf(buf, sizeof(buf), "RF M%d CH%d", s_rf_mode, NRF_CHANNEL);
    oled_str(0, 12, buf);

    snprintf(buf, sizeof(buf), "TXDS %lu", (unsigned long)g_nrf_txds);
    oled_str(0, 21, buf);

    snprintf(buf, sizeof(buf), "RT %lu TMO %lu",
             (unsigned long)g_nrf_maxrt, (unsigned long)g_nrf_timeout);
    oled_str(0, 30, buf);

    snprintf(buf, sizeof(buf), "OBS %02lX FIFO %02lX",
             (unsigned long)g_nrf_observe, (unsigned long)g_nrf_fifo);
    oled_str(0, 39, buf);

    key_string(kb);
    snprintf(buf, sizeof(buf), "KEY %s", kb);
    oled_str(0, 48, buf);

    snprintf(buf, sizeof(buf), "THR %ld%%",
             (long)(stick_throttle_permille() / 10));
    oled_str(0, 57, buf);
}

static int s_r_prev = 0;
static uint32_t s_page_last_ms = 0;
static uint32_t s_r_press_ms = 0;
static int s_r_long_fired = 0;
static int s_r_l_seen = 0;

/* 调试锚点：KEY_R 按下次数 / 长按触发次数 / 实际切页次数（SWD 可读） */
volatile uint32_t g_key_r_clicks = 0;
volatile uint32_t g_key_r_longs  = 0;
volatile uint32_t g_page_switches = 0;

static void draw(uint32_t now)
{
    /* 每次切页先清屏：否则第 2/3 页会叠在第 1 页上，看起来像乱码 */
    oled_clear();

    if (s_rf_mode != 0) {
        draw_flight(now);            /* M1/M2 诊断界面优先 */
        return;
    }
    if (s_page == 1) {
        draw_battery_page(now);
    } else if (s_page == 2) {
        draw_telemetry_page();
    } else if (s_page == 3) {
        draw_debug_page();
    } else {
        draw_flight(now);
    }
}

/* ---------------------------------------------------------------- main */

int main(void)
{
    clock_init();
    gpio_init();
    systick_init();
    uart_init();
    adc_init();
    oled_init();
    stick_init();
    keys_init();
    tlm_init();

    log_printf("\r\n=== nobodyplane controller v0.1 ===\r\n");
    log_printf("calibrating sticks, keep them centered...\r\n");

    delay_ms(100);
    stick_calibrate();

    log_printf("center: ROL=%d PIT=%d YAW=%d THR=%d\r\n",
               stick_get(ST_ROLL)->center, stick_get(ST_PITCH)->center,
               stick_get(ST_YAW)->center, stick_get(ST_THR)->center);

    /* ---- nRF24L01 ---- */
    int nrf = nrf_init();
    log_printf("nrf24      : init=%d  CONFIG=0x%02X RF_CH=%d STATUS=0x%02X\r\n",
               nrf, nrf_read_reg(0x00), nrf_read_reg(0x05), nrf_read_reg(0x07));
    log_printf("             addr=NBPL1 ch=%d 1Mbps 16B payload\r\n", NRF_CHANNEL);
    if (nrf == 0) {
        log_printf("nrf24 ready, sending RC frames at 100Hz\r\n");
    } else {
        log_printf("nrf24 FAILED - check SPI1 (PA5/6/7) CE(PA3) CSN(PA4)\r\n");
    }
    log_printf("\r\n");

    /* 射频模式只在这里设一次（M0 = 正常 100Hz + 串口帧）。
     * 千万不要放进主循环：rf_set_mode() 会打印 ~110 字节日志，
     * 100 次/秒就会把 115200 的串口灌满（详见循环内的注释）。 */
    rf_set_mode(0);

    uint32_t t_fast = 0;
    uint32_t t_draw = 0;
    uint32_t t_log = 0;
    uint8_t  seq = 0;
    int blink = 0;

    for (;;) {
        uint32_t now = millis();

        /* 收机体 TLM（10Hz，USART1 RX） */
        tlm_tick(now);

        /* ---- 射频诊断模式的动作（放在最外层，跑得越快越好） ---- */
        if (s_rf_mode == 1) {
            /* CE = 1Hz 方波：500ms 高 / 500ms 低 */
            nrf_ce(((now / 500u) & 1u) == 0u);
        } else if (s_rf_mode == 2) {
            /* M2：尽可能快地连续发帧。
             * 每帧 nrf_send() 会自己拉 CE->高->低，单帧约 0.3~1ms，
             * 不会违反手册"连续 TX 不超过 4ms"的限制。 */
            uint8_t frame[RC_LEN];
            rc_build(frame, seq++, 1500, 0, 0, 0, 0, 0);
            nrf_send(frame, RC_LEN);
            for (int i = 0; i < RC_LEN; i++) {
                uart_write_byte(frame[i]);   /* 有线联调：同一帧走串口 */
            }
        }

        if ((now - t_fast) >= 10) {
            t_fast = now;
            stick_update();
            keys_update();

            /* KEY_R 长按 800ms 切页（2026-11-30 改为长按）。
             * 短按不动作，避免和调试/组合键冲突；
             * 只要 R 按住期间 L 也按过，就判定为解锁组合键，不切页。 */
            {
                int r_down = keys_down(KEY_R);

                if (r_down && !s_r_prev) {
                    s_r_press_ms = now;
                    s_r_long_fired = 0;
                    s_r_l_seen = keys_down(KEY_L);
                    g_key_r_clicks++;
                }

                if (r_down) {
                    if (keys_down(KEY_L)) {
                        s_r_l_seen = 1;
                    }
                    if (!s_r_long_fired && !s_r_l_seen
                        && (uint32_t)(now - s_r_press_ms) >= 800u
                        && (s_page_last_ms == 0
                            || (uint32_t)(now - s_page_last_ms) >= 500u)) {
                        g_key_r_longs++;
                        g_page_switches++;
                        s_page_last_ms = now;
                        s_r_long_fired = 1;
                        s_page++;
                        if (s_page >= PAGE_COUNT) {
                            s_page = 0;
                        }
                    }
                }

                s_r_prev = r_down;
            }

            /* 2026-11-27：**取消**用按键切换射频诊断模式（手柄恒为 M0）。
             *
             * ⚠️ 注意：**不能在循环里调用 rf_set_mode()** —— 它内部会打印两行日志
             * （约 110 字节）。每 10 ms 调一次 = 100 次/秒 ≈ 11 kB/s，
             * 正好把 115200 的串口灌满，导致：
             *   机体串口收到大量垃圾 → 中断风暴 → 主循环 951 → 35 次/秒；
             *   帧被日志挤掉 → 帧率掉到 61~92、CRC 错升高。
             * 模式只在 main() 初始化时设一次（见下方 rf_set_mode(0)）。 */
            (void)s_manual;

            /* ---- 解锁改成"组合键锁存"（2026-11-27）----
             *
             * 用户要求：**KEY_L + KEY_R 同时按住 3 秒 → 解锁并锁存**，
             * 解锁后松开按键也保持解锁，油门可以自由控制转速；
             * 再按一次组合键 3 秒 → 上锁。
             *
             * 所以 KEY_R 不能再当急停（它要参与组合键），
             * 急停移到「左摇杆按下」(KEY_STICK1)。
             */
            {
                int combo = keys_down(KEY_L) && keys_down(KEY_R);

                if (combo && !s_combo_latched) {
                    if (s_combo_ms == 0) {
                        s_combo_ms = now;          /* 组合键计时起点 */
                    } else if ((now - s_combo_ms) >= ARM_COMBO_MS) {
                        s_armed_latch = !s_armed_latch;   /* 切换 解锁/上锁 */
                        s_combo_latched = 1;              /* 同一次按住只切一次 */
                        s_combo_ms = 0;
                    }
                } else if (!combo) {
                    s_combo_ms = 0;
                    s_combo_latched = 0;
                }
            }

            /* 急停：左摇杆按下（单击立即生效，不参与组合键） */
            int estop = keys_down(KEY_STICK1);

            /* ---- 手柄端灯语（2026-11-28，2026-11-30 扩展）----
             *
             * 软件能控制的是 DS2（PB7）和 DS3（PB3）；DS1 是硬件充电指示。
             *
             *   DS2：未解锁 1 Hz 慢闪 / 已解锁 常亮
             *   DS3：故障提示，按优先级只显示最严重的一个
             *        3 短闪/2s = 飞机失控（TLM 的 state==4）
             *        2 短闪/2s = 飞机低电（TLM health bit2）
             *        1 短闪/2s = 手柄低电（<3.5 V）
             *   蜂鸣器：飞机失控时每 2 秒短鸣一次
             *
             * 低电阈值 3.5 V；若读数 <2.0 V（SW1 在 BAT_CHG 档，采到充电节点）不提示。 */
            {
                uint32_t mv = stick_battery_mv();
                if (g_batt_mv_sim) {
                    mv = g_batt_mv_sim;          /* 台架模拟用 */
                }
                int h_low  = (mv > 2000u) && (mv < 3500u);
                int d_lost = (g_drone_valid && g_drone_state == 4);
                int d_low  = (g_drone_valid && (g_drone_health & 0x04u));

                int bursts = 0;
                if (d_lost)      bursts = 3;
                else if (d_low)  bursts = 2;
                else if (h_low)  bursts = 1;

                /* 每 2 秒一组：亮 100ms / 灭 100ms，闪 bursts 次 */
                int on3 = 0;
                if (bursts > 0) {
                    uint32_t ph = now % 2000u;
                    int idx = (int)(ph / 100u);
                    if (idx < bursts * 2 && (idx % 2) == 0) {
                        on3 = 1;
                    }
                }

                /* DS2：解锁常亮，否则 1Hz 慢闪 */
                int on2 = s_armed_latch ? 1 : (int)(((now / 500u) & 1u) == 0u);
                if (on2) {
                    DS2_PORT->BRR = (1u << DS2_PIN);
                } else {
                    DS2_PORT->BSRR = (1u << DS2_PIN);
                }

                /* DS3：故障提示 */
                if (on3) {
                    DS3_PORT->BRR = (1u << DS3_PIN);
                } else {
                    DS3_PORT->BSRR = (1u << DS3_PIN);
                }

                /* 蜂鸣器：只在"飞机失控"时响，每 2 秒 100ms，别太吵 */
                {
                    int beep = d_lost && ((now % 2000u) < 100u);
                    if (beep) {
                        BEEP_PORT->BSRR = (1u << BEEP_PIN);   /* 高 = 响 */
                    } else {
                        BEEP_PORT->BRR = (1u << BEEP_PIN);
                    }
                }
            }


            /* Test 1（无线诊断）：mode 3 = 接收测试，不发帧，只计数 */
            if (s_rf_mode == 3) {
                static int s_rx_inited = 0;
                if (!s_rx_inited) { nrf_rx_mode(); s_rx_inited = 1; }
                nrf_rx_poll();
            }

            /* 每 10ms 发一帧 RC（100Hz） */
            if (s_rf_mode == 0) {
                uint8_t frame[RC_LEN];
                /* 油门用**绝对行程**（杆不回中）：0‰ → 1000，1000‰ → 2000 */
                uint16_t thr = (uint16_t)(1000 + stick_throttle_permille());
                uint8_t flags = 0;
                if (s_armed_latch) {
                    flags |= F_ARM;            /* 锁存：解锁后一直发 */
                }
                if (estop) {
                    flags |= F_ESTOP;          /* 机体优先级最高：立即停桨 */
                    s_armed_latch = 0;         /* 急停同时把手柄侧也上锁 */
                }
                rc_build(frame, seq++, thr,
                         stick_get(ST_YAW)->value,
                         stick_get(ST_PITCH)->value,
                         stick_get(ST_ROLL)->value,
                         flags,
                         (uint8_t)(stick_battery_mv() / 100));
                nrf_send(frame, RC_LEN);
                for (int i = 0; i < RC_LEN; i++) {
                    uart_write_byte(frame[i]);   /* 有线联调：同一帧走串口 */
                }
            }
        }

        if ((now - t_draw) >= 100) {
            t_draw = now;
            draw(now);
            oled_flush();

        }

        if ((now - t_log) >= 500) {
            t_log = now;
            /* 2026-11-27：默认不打印 —— 这条文本日志会和 RC 二进制帧抢串口，
             * 让机体的帧解析器断帧。需要看摇杆时把 g_log_tx 设为 1。 */
            if (g_log_tx) {
                log_printf("R%+4d P%+4d Y%+4d T%+4d bat=%lumV key L%dR%dS%dS%d\r\n",
                           stick_get(ST_ROLL)->value, stick_get(ST_PITCH)->value,
                           stick_get(ST_YAW)->value, stick_get(ST_THR)->value,
                           (unsigned long)stick_battery_mv(),
                           keys_down(KEY_L), keys_down(KEY_R),
                           keys_down(KEY_STICK1), keys_down(KEY_STICK2));
            }
        }
    }
}
