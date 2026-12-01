#ifndef LED_H
#define LED_H

typedef enum {
    LED_B = 0,    /* 蓝  PB12 */
    LED_GL,       /* 左绿 PA6 */
    LED_RL,       /* 左红 PA7 */
    LED_GR,       /* 右绿 PC13 */
    LED_RR,       /* 右红 PC14 */
    LED_COUNT
} LedId;

void led_init(void);
void led_set(LedId id, int on);
void led_all(int on);

#endif /* LED_H */
