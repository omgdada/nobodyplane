#ifndef MOTOR_H
#define MOTOR_H

#include <stdint.h>

/* 电机层：4 路 PWM + 安全超时
 * 安全策略：任何一路在转，如果 3 秒内没有新命令，自动全部停转。
 * 这样即使串口断了/人手离开，电机也不会一直转。
 */

void motor_init(void);

/* 1..4，duty 0..1000（千分比） */
void motor_set(int idx, uint16_t duty);
void motor_all(uint16_t duty);
void motor_stop_all(void);

/* 每秒调用一次即可（或者更频繁也行） */
void motor_tick(uint32_t now_ms);

/* 自检：依次让 1~4 号各转 1 秒，返回 1 表示还在进行中 */
int motor_selftest_tick(uint32_t now_ms);

int motor_get(int idx);

#endif /* MOTOR_H */
