#ifndef UART_H
#define UART_H

#include <stdint.h>

/* USART1：PA15=TX, PB3=RX（AF7），115200 8N1，从 P1 排针引出 */
void uart_init(void);
void uart_write(const char *s);
void uart_write_byte(uint8_t b);
void log_printf(const char *fmt, ...);

/* 非阻塞读一个字节：返回 1 表示读到了 */
int uart_try_read(char *c);

/* 调试锚点（SWD 可读） */
extern volatile uint32_t g_uart_err;   /* 帧错误/噪声/溢出（中断里数的坏字节） */
extern volatile uint32_t g_uart_ovf;   /* 环形缓冲满导致的丢字节（主循环太慢） */
extern volatile uint32_t g_uart_tx_drop; /* 发送缓冲满导致的丢字节（日志太多） */

#endif /* UART_H */
