#ifndef NRF_UART_H
#define NRF_UART_H

#include <stdint.h>

/* nRF51822 -> STM32F411 的本地串口（USART2，115200 8N1）
 *
 * 引脚：P0.30 = TXD -> STM32 PA3 (USART2_RX)
 *       P0.00 = RXD <- STM32 PA2 (USART2_TX)
 * 注意：原理图的网络名是「以 nRF 为视角」的，和 board.h 正好相反；
 *       实际接线以 board.h / debug-log #27 为准。
 *
 * 只发不带硬件流控；发送用 64 字节环形缓冲 + 主循环轮询，
 * 不占用中断，也不会因为等串口把 RADIO 收包卡住。
 */

#define UART_TYPE_RC    0x01
#define UART_TYPE_TLM   0x02
#define UART_TYPE_BATT  0x03
#define UART_TYPE_STATE 0x10   /* STM32 -> nRF51: AA 55 01 10 <state> <crc> */
#define UART_TYPE_LOG   0x7F

void uart_init(void);

/* 主循环里反复调用，把环形缓冲里的字节喂给 UART。 */
void uart_poll(void);

/* 电池上报帧：AA 55 06 03 <mv:u16> <raw:u16> <pct:u8> <flags:u8> <crc8> */
void uart_send_batt(int32_t mv, uint16_t raw, uint8_t pct, uint8_t flags);

/* SWD 调试锚点 */
extern volatile uint32_t g_uart_frames;   /* 已入队的帧数 */
extern volatile uint32_t g_uart_drop;     /* 缓冲满丢掉的帧数 */
extern volatile uint32_t g_uart_sent;     /* 已发完的字节数 */

/* Drone state received from the STM32 (for DS1).
 * 0=disarmed, 1=armed, 4=failsafe. */
extern volatile uint32_t g_drone_state;
extern volatile uint32_t g_drone_state_ms;
extern volatile uint32_t g_drone_state_ok;

#endif /* NRF_UART_H */
