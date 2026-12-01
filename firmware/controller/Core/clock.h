#ifndef CLOCK_H
#define CLOCK_H

#include <stdint.h>

/* 8MHz 外部晶振 -> PLL x9 -> 72MHz，APB1=36MHz，APB2=72MHz */
void clock_init(void);

/* 1ms 系统节拍 */
void systick_init(void);
uint32_t millis(void);
void delay_ms(uint32_t ms);

#endif /* CLOCK_H */
