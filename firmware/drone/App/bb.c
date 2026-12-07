#include "bb.h"
#include "fc.h"
#include "rc_rx.h"
#include "batt.h"

#include <string.h>

_Static_assert(sizeof(bb_rec_t) == BB_REC_SIZE, "bb_rec_t must be 24 bytes");
_Static_assert(sizeof(bb_hdr_t) == 84, "bb_hdr_t must be 84 bytes");

volatile bb_hdr_t g_bb_hdr;
bb_rec_t          g_bb_buf[BB_CAP];

static enum { BB_IDLE, BB_WAIT, BB_REC, BB_STOPPED } s_state = BB_IDLE;
static uint32_t s_decim;
static uint32_t s_thr_ms;
static uint32_t s_idle_ms;
static uint32_t s_start_ms;
static uint32_t s_flip_base;   /* 本次解锁时的 g_flip_trig 基线 */

static int32_t bb_thr(void)
{
    return (g_thr_bench > 0) ? g_thr_bench : fc_sp_thr;
}

void bb_init(void)
{
    memset((void *)&g_bb_hdr, 0, sizeof(g_bb_hdr));
    g_bb_hdr.magic    = BB_MAGIC;
    g_bb_hdr.version  = BB_VERSION;
    g_bb_hdr.rec_size = BB_REC_SIZE;
    g_bb_hdr.rate_hz  = BB_RATE_HZ;
    g_bb_hdr.capacity = BB_CAP;
    g_bb_hdr.count    = 0;
    s_state = BB_IDLE;
}

void bb_arm(uint32_t now_ms)
{
    (void)now_ms;
    g_bb_hdr.count  = 0;
    g_bb_hdr.flags  = 0;
    g_bb_hdr.start_ms = 0;
    g_bb_hdr.end_ms   = 0;

    g_bb_hdr.kp      = g_kp;
    g_bb_hdr.ki      = g_ki;
    g_bb_hdr.kd      = g_kd;
    g_bb_hdr.kpa     = g_kp_angle;
    g_bb_hdr.maxout  = g_fc_max_out;
    g_bb_hdr.idle    = g_idle_duty;
    for (int i = 0; i < 3; i++) {
        g_bb_hdr.kp_scale[i] = g_kp_scale[i];
        g_bb_hdr.ki_scale[i] = g_ki_scale[i];
    }
    g_bb_hdr.stab      = g_stab_enable ? 1u : 0u;
    g_bb_hdr.pid_mask  = (uint8_t)g_pid_enable_mask;
    g_bb_hdr.batt_comp = g_batt_comp_en ? 1u : 0u;
    g_bb_hdr.flip_en   = g_flip_prot_en ? 1u : 0u;
    g_bb_hdr.sp_scale  = (int16_t)g_fc_sp_scale;
    g_bb_hdr.trim_roll  = (int16_t)(g_trim_roll * 10.0f);
    g_bb_hdr.trim_pitch = (int16_t)(g_trim_pitch * 10.0f);

    s_decim   = 0;
    s_thr_ms  = 0;
    s_idle_ms = 0;
    s_start_ms = 0;
    s_flip_base = g_flip_trig;
    s_state = BB_WAIT;
}

void bb_begin(uint32_t now_ms)
{
    s_start_ms = now_ms;
    s_decim    = 0;
    s_idle_ms  = 0;
    g_bb_hdr.start_ms = now_ms;
    s_state = BB_REC;
}

void bb_stop(uint32_t now_ms)
{
    if (s_state == BB_REC) {
        g_bb_hdr.end_ms = now_ms;
    }
    s_state = BB_STOPPED;
}

void bb_tick(uint32_t now_ms)
{
    if (s_state == BB_WAIT) {
        if (bb_thr() > 1050) {
            if (++s_thr_ms >= 200u) {
                bb_begin(now_ms);   /* 不 return：本拍就写第一条，t_ms=0 */
            } else {
                return;
            }
        } else {
            s_thr_ms = 0;
            return;
        }
    }

    if (s_state != BB_REC) {
        return;
    }

    if (bb_thr() <= 1020) {
        if (++s_idle_ms >= 1000u) {
            g_bb_hdr.end_ms = now_ms;
            s_state = BB_STOPPED;
            return;
        }
    } else {
        s_idle_ms = 0;
    }

    if ((s_decim++ & (BB_DECIM - 1u)) != 0u) {
        return;
    }

    if (g_bb_hdr.count >= BB_CAP) {
        g_bb_hdr.flags |= BB_F_FULL;
        s_state = BB_STOPPED;
        return;
    }

    bb_rec_t *r = &g_bb_buf[g_bb_hdr.count];
    r->t_ms = (uint16_t)(now_ms - s_start_ms);
    for (int i = 0; i < 3; i++) {
        r->gyro[i] = (int16_t)g_gyro_used[i];
        r->pid[i]  = (int16_t)g_pid_out[i];
    }
    for (int i = 0; i < 2; i++) {
        r->angle[i] = (int16_t)g_angle_used[i];
    }
    for (int i = 0; i < 4; i++) {
        uint32_t d = g_motor_out[i];
        if (d > 1000u) {
            d = 1000u;
        }
        r->motor[i] = (uint8_t)((d + 2u) / 4u);
    }

    uint8_t f = (g_fc_state != 0u) ? BB_F_ARMED : 0u;
    if (rc_rx_lost()) {
        f |= BB_F_FAILSAFE;
    }
    if (g_flip_trig != s_flip_base) {
        f |= BB_F_FLIP;
    }
    if ((g_batt_flags & BATT_F_LOW) != 0u) {
        f |= BB_F_LOWBAT;
    }
    if (g_thr_cap_en && g_thr_cap < 2000) {
        f |= BB_F_THRCAP;
    }
    r->flags = f;
    r->rsv = 0;

    g_bb_hdr.count++;
    g_bb_hdr.end_ms = now_ms;
    if (g_bb_hdr.count >= BB_CAP) {
        g_bb_hdr.flags |= BB_F_FULL;
        s_state = BB_STOPPED;
    }
}
