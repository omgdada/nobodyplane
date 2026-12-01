#include "motor.h"
#include "pwm.h"
#include "clock.h"

#define MOTOR_COUNT      4
#define SAFE_TIMEOUT_MS  30000u   /* 兜底保护：30 秒无新命令才全停（定时的活交给上层） */
#define SELFTEST_DUTY    120u     /* 12%：有刷电机通常 8~15% 才能稳定转起来 */
#define SELFTEST_STEP_MS 1000u

static uint16_t s_duty[MOTOR_COUNT];
static uint32_t s_last_cmd_ms = 0;
static int      s_selftest = 0;
static int      s_selftest_idx = 0;
static uint32_t s_selftest_t = 0;

void motor_init(void)
{
    pwm_init();
    motor_stop_all();
}

void motor_set(int idx, uint16_t duty)
{
    if (idx < 1 || idx > MOTOR_COUNT) {
        return;
    }
    if (duty > 1000u) {
        duty = 1000u;
    }
    s_duty[idx - 1] = duty;
    pwm_set(idx, duty);
    s_last_cmd_ms = millis();
}

void motor_all(uint16_t duty)
{
    for (int i = 1; i <= MOTOR_COUNT; i++) {
        motor_set(i, duty);
    }
}

void motor_stop_all(void)
{
    for (int i = 0; i < MOTOR_COUNT; i++) {
        s_duty[i] = 0;
    }
    pwm_all_off();
    s_last_cmd_ms = millis();
}

void motor_tick(uint32_t now_ms)
{
    if (s_selftest) {
        return;   /* 自检期间不超时 */
    }
    int any = 0;
    for (int i = 0; i < MOTOR_COUNT; i++) {
        if (s_duty[i] > 0) {
            any = 1;
        }
    }
    if (any && (now_ms - s_last_cmd_ms) > SAFE_TIMEOUT_MS) {
        motor_stop_all();
    }
}

int motor_selftest_tick(uint32_t now_ms)
{
    if (!s_selftest) {
        /* 开始 */
        s_selftest = 1;
        s_selftest_idx = 1;
        s_selftest_t = now_ms;
        motor_all(0);
        motor_set(s_selftest_idx, SELFTEST_DUTY);
        return 1;
    }

    if ((now_ms - s_selftest_t) >= SELFTEST_STEP_MS) {
        s_selftest_t = now_ms;
        motor_set(s_selftest_idx, 0);
        s_selftest_idx++;

        if (s_selftest_idx > MOTOR_COUNT) {
            s_selftest = 0;
            motor_stop_all();
            return 0;
        }
        motor_set(s_selftest_idx, SELFTEST_DUTY);
    }
    return 1;
}

int motor_get(int idx)
{
    if (idx < 1 || idx > MOTOR_COUNT) {
        return 0;
    }
    return s_duty[idx - 1];
}
