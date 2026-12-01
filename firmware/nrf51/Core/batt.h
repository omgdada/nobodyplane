#ifndef BATT_H
#define BATT_H

#include <stdint.h>
#include "nrf51.h"
#include "nrf51_bitfields.h"

/* 机体电池电压采集（nRF51822 侧）
 *
 * 硬件：+BATT -- R2 49.9K --+-- R3 49.9K -- P0.05(VBAT_SINK)
 *                           |
 *                     P0.04 / AIN5   (C1 跨在 R3 上)
 *
 * 板上 R3 的下端没有直接接 GND，而是接到 P0.05/AIN6（网络名 VBAT_SINK）。
 * 所以固件必须把 P0.05 输出低，分压才成立；ADC 采 P0.04/AIN5。
 * 4.2V 电池 -> 中点 2.1V。
 * nRF51 的 ADC 用内部 1.2V 基准 + 1/3 输入预分频，量程 0..3.6V，
 * 10 位分辨率 -> 3.52mV/LSB（ADC 脚），换算到电池约 7.04mV/LSB。
 *
 * 每 200ms 采 8 次求平均，再做一阶低通，抑制电机换向尖峰。
 */

/* 采样脚：P0.04 = AIN5（分压中点）。
 * 另一端 P0.05/AIN6（网络名 VBAT_SINK）在板上没有直接接地，
 * 必须由固件输出低电平把它拉到地，R2/R3 才真正形成分压。
 * 网表：VBAT = R2-2/R3-1/U1-8(P0.04)，VBAT_SINK = R3-2/C1-1/U1-9(P0.05)。
 */
#define BATT_ADC_PIN        4
#define BATT_ADC_PSEL       ADC_CONFIG_PSEL_AnalogInput5
#define BATT_SINK_PIN       5   /* 输出低，作为分压的下端 */

/* 分压比：Vbat = Vpin * NUM / DEN */
#define BATT_DIV_NUM        2
#define BATT_DIV_DEN        1

/* ADC 满量程：VREF 1.2V / (1/3) = 3.6V，对应 10 位 1023 */
#define BATT_ADC_FULL_MV    3600

/* 告警门限（带 50mV 回差，避免在门限附近闪） */
#define BATT_LOW_MV         3500
#define BATT_LOW_CLEAR_MV   3550
#define BATT_CRIT_MV        3300
#define BATT_CRIT_CLEAR_MV  3350

#define BATT_F_VALID        0x01u
#define BATT_F_LOW          0x02u
#define BATT_F_CRIT         0x04u
#define BATT_F_SAT          0x08u   /* ADC 接近满量程，检查分压/接线 */

void batt_init(void);

/* 主循环里反复调用；每 200ms 完成一次采样。
 * 返回 1 = 本次更新了电压值（调用方可以发一帧串口上报）。 */
int  batt_poll(uint32_t now_ms);

/* 按 1S LiPo 的近似放电曲线换算电量百分比（0..100）。 */
int  batt_pct_from_mv(int32_t mv);

/* SWD 调试锚点 */
extern volatile uint32_t g_batt_raw;      /* 8 次平均后的 ADC 原始值 0..1023 */
extern volatile int32_t  g_batt_pin_mv;   /* ADC 脚电压（mV） */
extern volatile int32_t  g_batt_mv;       /* 滤波后的电池电压（mV） */
extern volatile uint32_t g_batt_samples;  /* 已完成的采样批次 */
extern volatile uint32_t g_batt_flags;    /* BATT_F_* */
extern volatile uint8_t  g_batt_pct;      /* 0..100 */

#endif /* BATT_H */
