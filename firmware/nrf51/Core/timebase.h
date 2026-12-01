#ifndef TIMEBASE_H
#define TIMEBASE_H

#include <stdint.h>

/* 毫秒时基：RTC0 + LFCLK(RC)，不占用 TIMER/RADIO。
 *
 * 精度约 ±250 ppm（RC 振荡器），对电池采样(200ms)和串口节拍足够。
 * 注意：RTC 计数器是 24 位的，time_ms() 每 512 秒回绕一次；
 *       所有超时判断请写成 (now - last) >= timeout 的形式。
 */
void     time_init(void);
uint32_t time_ms(void);

/* 1 = RTC/LFCLK 正常；2 = 退到 TIMER1；0 = 都不可用 */
extern volatile uint32_t g_time_ok;

#endif /* TIMEBASE_H */
