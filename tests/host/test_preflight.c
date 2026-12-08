/* 主机端单测：preflight_core.c（gcc 编译，不接硬件）。 */
#include <stdio.h>
#include <math.h>

#include "preflight_core.h"

static int fails;

#define CHECK(cond, msg) do { \
    if (!(cond)) { printf("FAIL: %s\n", msg); fails++; } \
} while (0)

static preflight_in_t good(void)
{
    preflight_in_t in;
    in.imu_ok = 1;
    in.batt_valid = 1;
    in.batt_crit = 0;
    in.batt_low = 0;
    in.rc_seen = 1;
    in.rc_lost = 0;
    in.kp = 1.0f;
    in.ki = 0.0f;
    in.kd = 0.0f;
    in.kpa = 4.0f;
    in.maxout = 400;
    in.idle = 160;
    for (int i = 0; i < 3; i++) {
        in.kp_scale[i] = 1.0f;
        in.ki_scale[i] = 1.0f;
    }
    for (int i = 0; i < 4; i++) {
        in.trim[i] = 0;
    }
    in.flip_en = 1;
    return in;
}

int main(void)
{
    preflight_in_t in;
    uint32_t warn;

    in = good();
    CHECK(preflight_eval(&in, &warn) == 0, "all good fail");
    CHECK(warn == 0, "all good warn");

    in = good(); in.imu_ok = 0;
    CHECK(preflight_eval(&in, &warn) & PF_IMU, "imu fail");

    in = good(); in.batt_valid = 0;
    CHECK(preflight_eval(&in, &warn) & PF_BATT, "batt invalid");

    in = good(); in.batt_crit = 1;
    CHECK(preflight_eval(&in, &warn) & PF_BATT_CRIT, "batt crit");

    in = good(); in.rc_seen = 0;
    CHECK(preflight_eval(&in, &warn) & PF_RC, "rc never seen");

    in = good(); in.rc_lost = 1;
    CHECK(preflight_eval(&in, &warn) & PF_RC, "rc lost");

    in = good(); in.kp = 11.0f;
    CHECK(preflight_eval(&in, &warn) & PF_PARAM, "kp out of range");

    in = good(); in.kp = NAN;
    CHECK(preflight_eval(&in, &warn) & PF_PARAM, "kp NaN");

    in = good(); in.kp_scale[1] = 2.5f;
    CHECK(preflight_eval(&in, &warn) & PF_PARAM, "kp_scale out of range");

    in = good(); in.trim[2] = 201;
    CHECK(preflight_eval(&in, &warn) & PF_PARAM, "trim out of range");

    in = good(); in.batt_low = 1;
    CHECK(preflight_eval(&in, &warn) == 0, "low batt is warn only");
    CHECK(warn & PF_BATT_LOW, "low batt warn bit");

    in = good(); in.flip_en = 0;
    CHECK(preflight_eval(&in, &warn) == 0, "flip off is warn only");
    CHECK(warn & PF_FLIP_OFF, "flip off warn bit");

    if (fails) {
        printf("FAIL %d\n", fails);
        return 1;
    }
    printf("PASS\n");
    return 0;
}
