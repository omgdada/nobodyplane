#ifndef TLM_H
#define TLM_H

#include <stdint.h>

/* 手柄侧 TLM 接收：解析机体 USART1 TX 发来的 16B TLM 帧。
 *
 * 外层 UART：AA 55 10 02 <16B> CRC8
 * 只取 vbat_mv / state / health；1 秒收不到就标记 invalid。
 */
void tlm_init(void);
void tlm_tick(uint32_t now_ms);

extern volatile uint32_t g_drone_mv;      /* 机体电池 mV */
extern volatile uint32_t g_drone_valid;   /* 1 = 最近 1s 内收到有效帧 */
extern volatile uint32_t g_drone_state;   /* 1 DISARMED / 2 ARMED */
extern volatile uint32_t g_drone_health;
extern volatile uint32_t g_drone_frames;
extern volatile uint32_t g_drone_crc;
extern volatile uint32_t g_drone_age_ms;
extern volatile uint32_t g_drone_lost_cnt;
extern volatile int32_t  g_drone_roll;    /* 度 x10 */
extern volatile int32_t  g_drone_pitch;   /* 度 x10 */
extern volatile int32_t  g_drone_yawr;    /* 度/秒 */

#endif /* TLM_H */
