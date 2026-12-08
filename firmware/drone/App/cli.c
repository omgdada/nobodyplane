#include "cli.h"
#include "main.h"
#include "status.h"
#include "cfg.h"
#include "stm32f4xx.h"
#include "clock.h"
#include "uart.h"
#include "imu.h"
#include "motor.h"
#include "batt.h"
#include "tlm.h"
#include "fc.h"
#include "rc_rx.h"
#include "i2c.h"
#include "baro.h"
#include "bb.h"

#include <stdlib.h>
#include <string.h>

/* CLI-only counters and line buffer. */
volatile uint32_t g_cmd_count = 0;
volatile uint32_t g_last_cmd_motor = 0;
volatile uint32_t g_last_cmd_duty = 0;

char     s_line[40];
int      s_len = 0;
uint32_t s_last_rx = 0;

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

void print_status(void)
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

void handle_line(char *line)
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
        log_printf("save                           (write trim/PID to flash)\r\n");
        log_printf("baro                           (read BMP280: T / P / altitude)\r\n");
        log_printf("bb                             (blackbox count/capacity)\r\n");
        log_printf("preflight                      (IMU/battery/RC/params check)\r\n");
        log_printf("mtrim <1-4> <-200..200>        (per-motor thrust trim)\r\n");
        return;
    }
    if (strcmp(line, "save") == 0) {
        g_cfg_save_req = 1;
        log_printf("cfg: save requested\r\n");
        return;
    }
    if (strcmp(line, "baro") == 0) {
        baro_print();
        return;
    }
    if (strcmp(line, "bb") == 0) {
        log_printf("bb: magic=%08lX v%u count=%u/%u rate=%u full=%u\r\n",
                   (unsigned long)g_bb_hdr.magic,
                   (unsigned)g_bb_hdr.version,
                   (unsigned)g_bb_hdr.count,
                   (unsigned)g_bb_hdr.capacity,
                   (unsigned)g_bb_hdr.rate_hz,
                   (unsigned)((g_bb_hdr.flags & BB_F_FULL) ? 1u : 0u));
        return;
    }
    if (strcmp(line, "preflight") == 0) {
        uint32_t f = fc_preflight();
        log_printf("preflight: %s fail=0x%04lX warn=0x%04lX\r\n",
                   f ? "FAIL" : "PASS",
                   (unsigned long)f,
                   (unsigned long)g_preflight_warn_mask);
        return;
    }
    if (strncmp(line, "mtrim ", 6) == 0) {
        int idx = atoi(line + 6);
        char *p = line + 6;
        while (*p && *p != ' ') p++;
        if (idx < 1 || idx > 4 || *p != ' ') {
            log_printf("mtrim <1-4> <-200..200>\r\n");
            return;
        }
        int v = atoi(p + 1);
        if (v > 200)  v = 200;
        if (v < -200) v = -200;
        g_motor_trim[idx - 1] = v;
        log_printf("mtrim M%d=%d\r\n", idx, v);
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
        status_selftest_start();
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

            status_selftest_stop();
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
        status_selftest_stop();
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

    status_selftest_stop();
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
void gcs_tick(uint32_t now)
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

/* Feed one byte of the UART1 stream that is not part of an RC frame. */
void cli_feed(uint8_t ch)
{
    s_last_rx = millis();

    uart_write_byte(ch);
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

/* Flush a partial line after 1 s of silence. */
void cli_tick(uint32_t now)
{
    if (s_len > 0 && (now - s_last_rx) > 1000u) {
        s_line[s_len] = 0;
        log_printf("\r\n");
        handle_line(s_line);
        s_len = 0;
    }
}
