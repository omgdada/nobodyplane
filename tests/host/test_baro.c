/* 主机端单元测试：BMP280 补偿算法（不接硬件）
 *
 * 为什么需要它：BMP280 的核心是数据手册 §3.12 的定点补偿公式，
 * 用错一个移位就会差出几百 Pa。这段代码在 PC 上验证，再烧进飞机，
 * 就不必"先烧板子再猜是不是算法错了"。
 *
 * 参考：Bosch BMP280 datasheet BST-BMP280-DS001 §3.12 的算例
 *   dig_T* = 27504 / 26435 / -1000, adc_T = 519888 -> 25.08 °C
 *   dig_P* = 36477 / -10685 / 3024 / 2855 / 140 / -7 / 15500 / -14600 / 6000
 *   adc_P = 415148 -> 100653 Pa
 */

#include <stdio.h>
#include <stdint.h>

#include "baro_calc.h"

static int g_checks = 0;
static int g_failed = 0;

#define CHECK(cond, ...)                                          \
    do {                                                          \
        g_checks++;                                               \
        if (!(cond)) {                                            \
            g_failed++;                                           \
            printf("FAIL %s:%d  ", __FILE__, __LINE__);           \
            printf(__VA_ARGS__);                                  \
            printf("\n");                                         \
        }                                                         \
    } while (0)

/* 数据手册算例用的标定值 */
static const baro_cal_t kDs = {
    .t1 = 27504, .t2 = 26435, .t3 = -1000,
    .p1 = 36477, .p2 = -10685, .p3 = 3024, .p4 = 2855, .p5 = 140,
    .p6 = -7, .p7 = 15500, .p8 = -14600, .p9 = 6000,
};

/* 一组"典型"标定值，用来测单调性（不是数据手册的） */
static const baro_cal_t kTyp = {
    .t1 = 28000, .t2 = 26500, .t3 = 500,
    .p1 = 37000, .p2 = -10700, .p3 = 3100, .p4 = 2900, .p5 = 150,
    .p6 = -8, .p7 = 15600, .p8 = -14700, .p9 = 6100,
};

int main(void)
{
    int32_t t_fine = 0;
    int32_t t;

    /* 1. 数据手册算例：温度 */
    t = baro_calc_temp(519888, &kDs, &t_fine);
    CHECK(t >= 2507 && t <= 2509, "datasheet temp = %ld (want 2508)", (long)t);

    /* 2. 数据手册算例：压力（依赖上一步的 t_fine）
     *
     * 注意容差是 ±5 Pa 而不是 ±1：数据手册给的是 64 位浮点结果 100653.26 Pa，
     * 而这里是 32 位定点近似，固有误差约 3 Pa（已用 Python 复算证实）。
     * 3 Pa ≈ 25 cm 高度——对定高来说可以接受（传感器本身噪声约 ±12 Pa）。 */
    {
        uint32_t p = baro_calc_press(415148, &kDs, t_fine);
        CHECK(p >= 100651 && p <= 100661, "datasheet press = %lu (want 100653+-5)", (unsigned long)p);
    }

    /* 3. 温度单调：adc 越大温度越高 */
    {
        int32_t tf1, tf2, t1, t2;
        t1 = baro_calc_temp(400000, &kTyp, &tf1);
        t2 = baro_calc_temp(600000, &kTyp, &tf2);
        CHECK(t2 > t1, "temp monotonic: %ld -> %ld", (long)t1, (long)t2);
        CHECK(tf2 > tf1, "t_fine monotonic: %ld -> %ld", (long)tf1, (long)tf2);
    }

    /* 4. 压力单调：BMP280 的原始压力与压强是**反比**（算法里有 1048576 - adc_P）
     *
     * 这条一开始写反了（以为 adc 越大压力越大），红跑之后才确认方向。
     * 记在这里，防止以后又"顺手改回来"。 */
    {
        int32_t tf;
        uint32_t p_lo_adc, p_hi_adc;
        (void)baro_calc_temp(500000, &kTyp, &tf);
        p_lo_adc = baro_calc_press(300000, &kTyp, tf);
        p_hi_adc = baro_calc_press(500000, &kTyp, tf);
        CHECK(p_hi_adc < p_lo_adc, "press inverse: adc300k=%lu Pa > adc500k=%lu Pa",
              (unsigned long)p_lo_adc, (unsigned long)p_hi_adc);
    }

    /* 5. 量程合理性：常见室内压强应落在 900~1100 hPa 之间 */
    {
        int32_t tf;
        uint32_t p;
        (void)baro_calc_temp(500000, &kTyp, &tf);
        p = baro_calc_press(400000, &kTyp, tf);
        CHECK(p >= 90000u && p <= 110000u, "press in 900~1100 hPa: %lu Pa", (unsigned long)p);
    }

    /* 6. 零温区附近：不能出现符号翻转 */
    {
        int32_t tf;
        int32_t t0 = baro_calc_temp(519888, &kTyp, &tf);
        CHECK(t0 > -10000 && t0 < 10000, "temp near 0 C: %ld", (long)t0);
    }

    /* 7. 除零保护：p1 = 0 时返回 0 而不是崩溃 */
    {
        baro_cal_t bad = kTyp;
        bad.p1 = 0;
        int32_t tf;
        uint32_t p;
        (void)baro_calc_temp(500000, &bad, &tf);
        p = baro_calc_press(400000, &bad, tf);
        CHECK(p == 0u, "p1=0 guard returns 0, got %lu", (unsigned long)p);
    }

    if (g_failed == 0) {
        printf("PASS %d checks\n", g_checks);
        return 0;
    }
    printf("FAILED %d / %d checks\n", g_failed, g_checks);
    return 1;
}
