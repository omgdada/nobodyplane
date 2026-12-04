#include "baro_calc.h"

/* Bosch BMP280 数据手册 §3.12 的 32 位定点算法。
 * 不要"优化"这里的移位：它们是定点小数位，改一位就差出几十 Pa。
 */

int32_t baro_calc_temp(int32_t adc_t, const baro_cal_t *c, int32_t *t_fine)
{
    int32_t var1, var2;

    var1 = ((((adc_t >> 3) - ((int32_t)c->t1 << 1))) * ((int32_t)c->t2)) >> 11;
    var2 = (((((adc_t >> 4) - ((int32_t)c->t1)) * ((adc_t >> 4) - ((int32_t)c->t1))) >> 12)
            * ((int32_t)c->t3)) >> 14;

    *t_fine = var1 + var2;
    return (*t_fine * 5 + 128) >> 8;
}

uint32_t baro_calc_press(int32_t adc_p, const baro_cal_t *c, int32_t t_fine)
{
    int32_t var1, var2;
    uint32_t p;

    var1 = (((int32_t)t_fine) >> 1) - (int32_t)64000;
    var2 = (((var1 >> 2) * (var1 >> 2)) >> 11) * ((int32_t)c->p6);
    var2 = var2 + ((var1 * ((int32_t)c->p5)) << 1);
    var2 = (var2 >> 2) + (((int32_t)c->p4) << 16);
    var1 = (((c->p3 * (((var1 >> 2) * (var1 >> 2)) >> 13)) >> 3)
            + ((((int32_t)c->p2) * var1) >> 1)) >> 18;
    var1 = ((((32768 + var1)) * ((int32_t)c->p1)) >> 15);

    if (var1 == 0) {
        return 0; /* 标定数据无效，别做除法 */
    }

    p = (((uint32_t)(((int32_t)1048576) - adc_p) - (var2 >> 12))) * 3125u;
    if (p < 0x80000000u) {
        p = (p << 1) / ((uint32_t)var1);
    } else {
        p = (p / (uint32_t)var1) * 2u;
    }

    var1 = (((int32_t)c->p9) * ((int32_t)(((p >> 3) * (p >> 3)) >> 13))) >> 12;
    var2 = (((int32_t)(p >> 2)) * ((int32_t)c->p8)) >> 13;
    p = (uint32_t)((int32_t)p + ((var1 + var2 + (int32_t)c->p7) >> 4));

    return p;
}
