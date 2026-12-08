#include "preflight_core.h"

/* NaN 也会让 in_range 返回 0（比较为假），从而判 PARAM 失败。 */
static int in_range_f(float v, float lo, float hi)
{
    return (v >= lo) && (v <= hi);
}

static int in_range_i(int v, int lo, int hi)
{
    return (v >= lo) && (v <= hi);
}

uint32_t preflight_eval(const preflight_in_t *in, uint32_t *warn)
{
    uint32_t fail = 0;
    uint32_t w = 0;

    if (!in->imu_ok) {
        fail |= PF_IMU;
    }
    if (!in->batt_valid) {
        fail |= PF_BATT;
    }
    if (in->batt_crit) {
        fail |= PF_BATT_CRIT;
    }
    if (!in->rc_seen || in->rc_lost) {
        fail |= PF_RC;
    }
    if (!in_range_f(in->kp, 0.0f, 10.0f)
        || !in_range_f(in->ki, 0.0f, 5.0f)
        || !in_range_f(in->kd, 0.0f, 1.0f)
        || !in_range_f(in->kpa, 0.0f, 20.0f)
        || !in_range_i(in->maxout, 100, 1000)
        || !in_range_i(in->idle, 0, 600)) {
        fail |= PF_PARAM;
    }
    for (int i = 0; i < 3; i++) {
        if (!in_range_f(in->kp_scale[i], 0.0f, 2.0f)
            || !in_range_f(in->ki_scale[i], 0.0f, 2.0f)) {
            fail |= PF_PARAM;
        }
    }
    for (int i = 0; i < 4; i++) {
        if (!in_range_i(in->trim[i], -200, 200)) {
            fail |= PF_PARAM;
        }
    }

    if (in->batt_low) {
        w |= PF_BATT_LOW;
    }
    if (!in->flip_en) {
        w |= PF_FLIP_OFF;
    }

    if (warn) {
        *warn = w;
    }
    return fail;
}
