#ifndef UI_H
#define UI_H

#define UI_PAGE_COUNT 4

/* 10 Hz task: draw one page into the OLED framebuffer and flush it over SPI2. */
void ui_task(void *arg);

#endif /* UI_H */
