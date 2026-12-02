#ifndef BATT_H
#define BATT_H

#include <stdint.h>

/* 飞控侧电池电压（数据来自 nRF51822 的 P0.04/AIN5 分压采样）
 *
 * 链路：nRF51 ADC -> UART 帧(0x03 BATT) -> STM32 USART2 (PA2/PA3)
 *
 * 帧格式（见 docs/software/protocol.md §4）：
 *   AA 55 06 03 <mv:u16> <adc_raw:u16> <pct:u8> <flags:u8> <crc8>
 *
 * 本模块负责：
 *   - USART2 初始化与字节流重新分帧
 *   - 合理性检查 + 一阶低通滤波
 *   - 低电压 / 严重低电压告警（带回差）
 *   - 可选的低压保护（默认关闭；打开后严重低压持续 N 秒自动上锁停桨）
 */

#define BATT_F_VALID   0x01u
#define BATT_F_LOW     0x02u
#define BATT_F_CRIT    0x04u
#define BATT_F_SAT     0x08u

void batt_init(void);

/* Send one 6-byte state frame to the nRF51 (for DS1):
 *   AA 55 01 10 <state> <crc8>
 * state: 0=disarmed, 1=armed, 4=failsafe. */
void batt_send_state(uint8_t state);

/* 主循环里反复调用：收串口字节、更新状态、执行可选保护 */
void batt_tick(uint32_t now_ms);

/* 串口命令 "batt" 用 */
void batt_print(void);

/* ---------------- 可调参数 ---------------- */
extern volatile int32_t  g_batt_low_mv;    /* 低压门限，默认 3500 */
extern volatile int32_t  g_batt_crit_mv;   /* 严重低压门限，默认 3300 */
extern volatile uint32_t g_batt_prot_en;   /* 1 = 严重低压自动缓降/停桨（默认 0） */
extern volatile int32_t  g_batt_sim_mv;    /* 台架模拟电压，0 = 关闭 */

/* 严重低压缓降时序（都可串口在线改） */
extern volatile uint32_t g_batt_land_delay_ms; /* 进入严重低压后等多久开始降油门，默认 3000 */
extern volatile uint32_t g_batt_land_ramp_ms;  /* 油门上限 2000->1100 的斜坡时间，默认 12000 */
extern volatile uint32_t g_batt_land_hold_ms;  /* 降到最低后保持多久再停桨，默认 8000 */
extern volatile uint32_t g_batt_land_state;    /* 0=空闲 1=等待 2=缓降 3=保持 */
extern volatile int32_t  g_batt_land_cap;      /* 当前油门上限（1000..2000） */

/* ---------------- SWD 调试锚点 ---------------- */
extern volatile int32_t  g_batt_mv;        /* 滤波后的电压（mV） */
extern volatile int32_t  g_batt_mv_raw;    /* 最近一帧的原始电压（mV） */
extern volatile uint32_t g_batt_adc_raw;   /* nRF51 送来的 10 位 ADC 平均值 */
extern volatile uint32_t g_batt_pct;       /* 0..100 */
extern volatile uint32_t g_batt_flags;     /* BATT_F_* */
extern volatile uint32_t g_batt_age_ms;    /* 距最近一帧的时间 */
extern volatile uint32_t g_batt_frames;    /* 校验通过的 BATT 帧数 */
extern volatile uint32_t g_batt_crc_err;   /* CRC 错误帧数 */
extern volatile uint32_t g_batt_bad;       /* 长度/数值异常的帧数 */
extern volatile uint32_t g_batt_spike;     /* 被尖峰过滤掉的帧数 */
extern volatile uint32_t g_batt_lost_cnt;  /* 链路超时次数 */
extern volatile uint32_t g_batt_uart_err;  /* USART2 溢出/帧错误次数 */
extern volatile uint32_t g_batt_alarm_cnt; /* 进入低压/严重低压的次数（LED 用） */
extern volatile uint32_t g_batt_cut_cnt;   /* 低压保护动作次数 */

#endif /* BATT_H */
