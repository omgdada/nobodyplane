#ifndef OLED_H
#define OLED_H

/* 0.96" 128x64，SSD1306，4 线 SPI（SPI2） */

void oled_init(void);
void oled_clear(void);
void oled_flush(void);

void oled_pixel(int x, int y, int on);
void oled_frame(int x, int y, int w, int h);          /* 空心矩形 */
void oled_fill_rect(int x, int y, int w, int h, int on); /* 实心/反色矩形 */
void oled_hline(int x, int y, int w);                 /* 水平线 */
void oled_bar(int x, int y, int w, int h, int v, int vmax); /* 以中线为零点的条形图 */
/* 从左往右填充（0..vmax），给"没有中位"的量用（如油门） */
void oled_bar_pos(int x, int y, int w, int h, int v, int vmax);
void oled_char(int x, int y, char c);
void oled_str(int x, int y, const char *s);

#endif /* OLED_H */
