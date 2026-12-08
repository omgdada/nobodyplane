#ifndef PID_CORE_H
#define PID_CORE_H

#include <stdint.h>

/* 纯 PID 数学，不依赖 HAL / FreeRTOS / 全局变量，便于主机 gcc 单测。
 * 与 fc.c 原来的 pid_axis() 行为一致：
 *   P = kp * kp_scale * err
 *   I += ki * ki_scale * err * dt   （限幅 ±200）
 *   D = kd * (err - prev_err) / dt
 *   输出限幅 ±max_out
 */
typedef struct {
    float   i;
    int32_t prev_err;
} pid_core_t;

void    pid_core_reset(pid_core_t *s);
int32_t pid_core_step(pid_core_t *s,
                      float kp, float ki, float kd,
                      float kp_scale, float ki_scale,
                      int32_t sp, int32_t meas,
                      float dt, int32_t max_out);

#endif /* PID_CORE_H */
