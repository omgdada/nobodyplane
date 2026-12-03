#ifndef LED_H
#define LED_H

typedef enum {
    LED_B = 0,    /* DS2/M3 蓝 PB12（高电平亮） */
    LED_GL,       /* D1/M4 蓝 PA6（高电平亮；网络名 LED_G_L，实际蓝灯） */
    LED_RL,       /* D1/M4 红 PA7（高电平亮；网络名 LED_R_L，实际红灯） */
    LED_GR,       /* D2/M2 红 PC13（低电平亮；网络名 LED_G_R，实际红灯） */
    LED_RR,       /* D2/M2 蓝 PC14（低电平亮；网络名 LED_R_R，实际蓝灯） */
    LED_COUNT
} LedId;

void led_init(void);
void led_set(LedId id, int on);
void led_all(int on);

#endif /* LED_H */
