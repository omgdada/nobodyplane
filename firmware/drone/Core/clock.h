#ifndef CLOCK_H
#define CLOCK_H

#include <stdint.h>

/* 8MHz 外部晶振 -> PLL -> 96MHz
 *   AHB = 96MHz, APB1 = 48MHz, APB2 = 48MHz
 *   USB 需要 48MHz：PLLQ = 4
 */
void clock_init(void);

void systick_init(void);
uint32_t millis(void);
void delay_ms(uint32_t ms);

/* 当前系统主频（Hz），启动后可以打印出来核对 */
uint32_t clock_get_hz(void);

#endif /* CLOCK_H */
