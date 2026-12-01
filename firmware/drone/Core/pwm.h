#ifndef PWM_H
#define PWM_H

#include <stdint.h>

/* 4 路电机 PWM（有刷，低边 MOS 开关）
 *   电机 1: PB7  -> TIM4_CH2
 *   电机 2: PB6  -> TIM4_CH1
 *   电机 3: PB10 -> TIM2_CH3
 *   电机 4: PA5  -> TIM2_CH1
 * 频率 20kHz（超出人耳范围，避免啸叫）
 */

void pwm_init(void);

/* duty: 0..1000（千分比） */
void pwm_set(int motor, uint16_t duty);
void pwm_all_off(void);

#endif /* PWM_H */
