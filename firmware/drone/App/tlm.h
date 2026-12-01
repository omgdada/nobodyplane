#ifndef TLM_H
#define TLM_H

#include <stdint.h>

/* 机体 -> 手柄的遥测帧（10Hz，走 USART1 TX，P1 pin5）
 *
 * 外层是 UART 帧：AA 55 10 02 <16B TLM> CRC8
 * TLM 帧格式见 docs/software/protocol.md §3：
 *   0    magic 0x5A
 *   1    seq
 *   2-3  vbat_mv
 *   4-5  roll_d10
 *   6-7  pitch_d10
 *   8-9  yawrate
 *   10   state
 *   11   health
 *   12   thr_out
 *   13   link_q
 *   14-15 CRC16
 */

void tlm_init(void);
void tlm_tick(uint32_t now_ms);

extern volatile uint32_t g_tlm_frames;   /* 已发送帧数 */
extern volatile uint32_t g_tlm_sent;     /* 已发送字节数 */
extern volatile uint32_t g_tlm_seq;

#endif /* TLM_H */
