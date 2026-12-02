#ifndef UART_H
#define UART_H

#include <stdint.h>

/* USART1: PA9=TX, PA10=RX，115200 8N1。
 * TX 发 RC 帧/日志（中断 + 环形缓冲），RX 中断收机体的 TLM/日志。 */
void uart_init(void);
void uart_write(const char *s);
void uart_write_byte(uint8_t b);
void uart_write_buf(const uint8_t *buf, int len);   /* atomic frame enqueue */

/* 从 RX 环形缓冲取一个字节；返回 1 = 读到，0 = 空 */
int uart_try_read(uint8_t *b);

void log_printf(const char *fmt, ...);

extern volatile uint32_t g_rx_bytes;   /* RX 中断收到的字节数 */
extern volatile uint32_t g_rx_err;     /* ORE/FE/NE/PE 次数 */
extern volatile uint32_t g_rx_drop;    /* RX 环形缓冲满丢弃次数 */
extern volatile uint32_t g_tx_bytes;   /* 实际写入 DR 的字节数 */
extern volatile uint32_t g_tx_drop;    /* TX 环形缓冲满丢弃字节数 */

#endif /* UART_H */
