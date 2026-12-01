#ifndef ADC_H
#define ADC_H

#include <stdint.h>

/* ADC1 + DMA1_CH1，循环扫描 5 个通道。
 *
 * ⚠️ adc_get() 的参数是**扫描顺序索引**（0..ADC_CH_COUNT-1），
 * 不是 ADC 通道号！2026-11-27 就是因为把通道号 8/9 直接当索引用，
 * 导致 YAW/油门恒为 0（`thr` 永远是 1500，永远解不了锁）。
 *
 *   索引 0 = 电池分压 (PA0, 通道0)
 *   索引 1 = 横滚     (PA1, 通道1)
 *   索引 2 = 俯仰     (PA2, 通道2)
 *   索引 3 = 偏航     (PB0, 通道8)
 *   索引 4 = 油门     (PB1, 通道9)
 */
#define ADC_IDX_BAT    0
#define ADC_IDX_ROLL   1
#define ADC_IDX_PITCH  2
#define ADC_IDX_YAW    3
#define ADC_IDX_THRUST 4

void adc_init(void);
uint16_t adc_get(int idx);       /* idx = 扫描索引（ADC_IDX_*），不是通道号 */
void adc_get_all(uint16_t *out);

#endif /* ADC_H */
