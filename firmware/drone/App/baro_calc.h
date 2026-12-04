#ifndef BARO_CALC_H
#define BARO_CALC_H

#include <stdint.h>

/* BMP280 补偿算法（纯函数，不碰 I2C / 不碰硬件）。
 *
 * 单独拆出来的原因：这是整个气压计驱动里唯一"容易错且可验证"的部分。
 * 数据手册 §3.12 给了标准算例，可以在 PC 上跑（见 tests/host/test_baro.c），
 * 不必烧板子就能确认公式没写错。
 */

typedef struct {
    uint16_t t1;
    int16_t  t2, t3;
    uint16_t p1;
    int16_t  p2, p3, p4, p5, p6, p7, p8, p9;
} baro_cal_t;

/* 返回温度，单位 0.01 °C（2508 = 25.08 °C），并写入 t_fine（压力补偿要用）。 */
int32_t baro_calc_temp(int32_t adc_t, const baro_cal_t *c, int32_t *t_fine);

/* 返回压强，单位 Pa。t_fine 必须是 baro_calc_temp() 刚算出来的值。
 * p1 == 0（标定数据无效）时返回 0，调用方据此判断"读数无效"。 */
uint32_t baro_calc_press(int32_t adc_p, const baro_cal_t *c, int32_t t_fine);

#endif /* BARO_CALC_H */
