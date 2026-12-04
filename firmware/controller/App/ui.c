#include "ui.h"
#include "app_state.h"
#include "board.h"
#include "clock.h"
#include "keys.h"
#include "nrf24.h"
#include "oled.h"
#include "stick.h"
#include "tlm.h"

#include "FreeRTOS.h"
#include "task.h"

#include <stdio.h>
#include <string.h>

/* H/D battery voltages are sampled once per second. Drawing them at 10 Hz
 * made the last digit flicker; sticks/keys still redraw at 10 Hz. */
static uint32_t s_hmv = 0;
static uint32_t s_dmv = 0;
static int      s_dvalid = 0;

/* ---------------------------------------------------------------- 显示 */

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

static void draw_header(const char *title)
{
    oled_str(0, 0, title);

    int x = 128 - UI_PAGE_COUNT * 6 - 2;
    for (int i = 0; i < UI_PAGE_COUNT; i++) {
        if (i == g_page) {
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

    if (g_rf_mode != 0) {
        draw_header("RF DIAG");
        snprintf(buf, sizeof(buf), "M%d %s", g_rf_mode,
                 (g_rf_mode == 1) ? "CE 1Hz" : "RF FULL");
        oled_str(0, 12, buf);
        snprintf(buf, sizeof(buf), "TX %lu", (unsigned long)nrf_sent());
        oled_str(0, 21, buf);
        snprintf(buf, sizeof(buf), "CFG %02lX", (unsigned long)g_nrf_config);
        oled_str(0, 30, buf);
        if (g_rf_mode == 1) {
            oled_str(0, 48, "FIND THE PIN");
            oled_str(0, 56, "BLINKS 1Hz");
        } else {
            oled_str(0, 48, "MEASURE C5 PAD");
            oled_str(0, 56, "SHOULD BE 1.8V");
        }
        return;
    }

    draw_header("FLIGHT");
    oled_str(80, 0, g_armed_latch ? "ARM" : "DIS");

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
        char tb[16];
        snprintf(tb, sizeof(tb), "%3ld%%", (long)(pm / 10));
        oled_str(104, y, tb);
        oled_bar_pos(30, y, 68, 7, (int)pm, 1000);
    }

    {
        uint32_t hmv = s_hmv;
        uint32_t dmv = s_dvalid ? s_dmv : 0;

        if (hmv > 2000u && hmv < 6000u) {
            snprintf(buf, sizeof(buf), "H%lu.%02luV",
                     (unsigned long)(hmv / 1000), (unsigned long)((hmv % 1000) / 10));
        } else {
            strcpy(buf, "H--.-V");          /* 没接电池 / SW1 不在 BAT 档 */
            hmv = 0;
        }
        oled_str(0, 48, buf);
        draw_battery_icon(38, 48, 18, 8, hmv, now);

        if (s_dvalid) {
            snprintf(buf, sizeof(buf), "D%lu.%02luV",
                     (unsigned long)(dmv / 1000), (unsigned long)((dmv % 1000) / 10));
        } else {
            strcpy(buf, "D--.-V");
        }
        oled_str(64, 48, buf);
        draw_battery_icon(102, 48, 18, 8, dmv, now);
    }

    /* 第 56 行：链路状态（按键状态只放在 DEBUG 页，飞行页不显示） */
    if (s_dvalid) {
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
    uint32_t hmv = s_hmv;
    int hvalid = (hmv > 2000u && hmv < 6000u);

    draw_header("BATTERY");

    draw_batt_row(12, 'H', hmv, hvalid, now);
    draw_batt_row(24, 'D', s_dmv, s_dvalid, now);

    oled_str(0, 40, "LOW 3.50 CRIT 3.30");
    oled_str(0, 50, "H=HAND D=DRONE");
}

/* ---------------- 第 3 页：机体遥测姿态 ---------------- */

/* 健康位只在故障时显示最短提示：0x04 是"低电=置位"，其余是"正常=置位"。 */
static const char *health_tag(uint32_t h)
{
    if (!(h & 0x01u))  return "IMU!";
    if (!(h & 0x02u))  return "RF!";
    if (h & 0x04u)     return "BAT!";
    if (!(h & 0x08u))  return "FLIP!";
    if (!(h & 0x10u))  return "CAL!";
    return "";
}

static void draw_telemetry_page(uint32_t now)
{
    char buf[24];
    int32_t roll  = g_drone_valid ? g_drone_roll : 0;
    int32_t pitch = g_drone_valid ? g_drone_pitch : 0;
    int32_t yawr  = g_drone_valid ? g_drone_yawr : 0;

    draw_header("TELEMETRY");

    /* 1) 状态最重要：解锁/上锁/失控；失控时闪烁，故障时在状态后加提示。 */
    const char *state = "STATE --";
    const char *tag = "";
    if (g_drone_valid) {
        if (g_drone_state == 4)      state = "FAILSAFE";
        else if (g_drone_state == 2) state = "ARMED";
        else                         state = "DISARM";
        if (g_drone_state != 4) tag = health_tag(g_drone_health);
    }
    if (!(g_drone_valid && g_drone_state == 4 && ((now / 250u) & 1u))) {
        if (tag[0]) snprintf(buf, sizeof(buf), "%s %s", state, tag);
        else        snprintf(buf, sizeof(buf), "%s", state);
        oled_str(0, 12, buf);
    }

    /* 2) 链路是否活着：超过 1 s 手柄判失效，姿态数字随之显示 "--"。 */
    if (g_drone_valid) {
        uint32_t age = g_drone_age_ms;
        if (age > 9999u) age = 9999u;
        snprintf(buf, sizeof(buf), "LINK OK  AGE %luMS", (unsigned long)age);
    } else {
        strcpy(buf, "LINK LOST");
    }
    oled_str(0, 21, buf);

    /* 3) 姿态：数字 + 条；roll/pitch 为 0.1°，yaw 为 °/s。 */
    oled_str(0, 31, "ROL");
    oled_str(0, 40, "PIT");
    oled_str(0, 49, "YAW");
    if (g_drone_valid) {
        snprintf(buf, sizeof(buf), "%+ld", (long)(roll / 10));
        oled_str(22, 31, buf);
        oled_bar(48, 31, 78, 7, (int)roll, 900);

        snprintf(buf, sizeof(buf), "%+ld", (long)(pitch / 10));
        oled_str(22, 40, buf);
        oled_bar(48, 40, 78, 7, (int)pitch, 900);

        snprintf(buf, sizeof(buf), "%+ld", (long)yawr);
        oled_str(22, 49, buf);
        oled_bar(48, 49, 78, 7, (int)yawr, 500);
    } else {
        oled_str(22, 31, "--");
        oled_str(22, 40, "--");
        oled_str(22, 49, "--");
    }
}

/* ---------------- 第 4 页：射频/调试 ---------------- */

static void draw_debug_page(void)
{
    char buf[24];
    char kb[20];

    draw_header("DEBUG");

    snprintf(buf, sizeof(buf), "RF M%d CH%d", g_rf_mode, NRF_CHANNEL);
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

static void draw(uint32_t now)
{
    /* 每次切页先清屏：否则第 2/3 页会叠在第 1 页上，看起来像乱码 */
    oled_clear();

    if (g_rf_mode != 0) {
        draw_flight(now);            /* M1/M2 诊断界面优先 */
        return;
    }
    if (g_page == 1) {
        draw_battery_page(now);
    } else if (g_page == 2) {
        draw_telemetry_page(now);
    } else if (g_page == 3) {
        draw_debug_page();
    } else {
        draw_flight(now);
    }
}

void ui_task(void *arg)
{
    (void)arg;

    TickType_t last = xTaskGetTickCount();
    uint32_t batt_last = 0;
    int      batt_init = 0;

    for (;;) {
        uint32_t now = millis();

        /* Sample the two battery voltages at 1 Hz, not at the 10 Hz UI rate. */
        if (!batt_init || (uint32_t)(now - batt_last) >= 1000u) {
            batt_init = 1;
            batt_last = now;
            s_hmv = g_batt_mv_sim ? g_batt_mv_sim : stick_battery_mv();
            s_dmv = g_drone_mv;
            s_dvalid = (int)g_drone_valid;
        }

        draw(now);
        oled_flush();
        g_hb_ui++;
        vTaskDelayUntil(&last, pdMS_TO_TICKS(100));
    }
}
