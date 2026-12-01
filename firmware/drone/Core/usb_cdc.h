#ifndef USB_CDC_H
#define USB_CDC_H

#include <stdint.h>

/* 极简 USB 全速 CDC-ACM 设备（STM32F411 内置 OTG_FS）
 *
 * 要求：系统时钟必须 48MHz（USB 需要精确 48MHz，只有 PLL 能提供）
 * 引脚：PA11 = USB_DM, PA12 = USB_DP
 *
 * 用法：
 *   usb_init();        初始化（要在时钟配好之后）
 *   主循环里调 usb_poll()
 *   用 usb_printf() 输出，用 usb_available()/usb_read() 收数据
 */

void usb_init(void);
void usb_poll(void);

int  usb_ready(void);                 /* 主机已经配置完成 */
int  usb_write(const char *data, int len);   /* 返回实际排入的字节数 */
void usb_printf(const char *fmt, ...);

int  usb_available(void);             /* 有多少字节可读 */
int  usb_read(char *buf, int max);    /* 返回读到的字节数 */

#endif /* USB_CDC_H */
