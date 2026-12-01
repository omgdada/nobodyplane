#ifndef STICK_H
#define STICK_H

#include <stdint.h>

typedef enum {
    ST_ROLL = 0,
    ST_PITCH,
    ST_YAW,
    ST_THR,
    ST_COUNT
} StickId;

typedef struct {
    int16_t raw;     /* ADC 原始值 0..4095 */
    int16_t value;   /* 换算后 -500..+500，中位强制 0 */
    int16_t center;  /* 上电校准的中点 */
} Stick;

void stick_init(void);
/* 上电时摇杆必须全部回中，函数会采样求中点 */
void stick_calibrate(void);
/* 每 10ms 调一次 */
void stick_update(void);

const Stick *stick_get(StickId id);

/* 油门的绝对行程 0..1000‰（油门杆不回中，不能用"相对中位"的 value） */
int32_t stick_throttle_permille(void);

/* 电池电压（毫伏）：PA0 上是电池的一半，分压 49.9K/49.9K */
uint32_t stick_battery_mv(void);

#endif /* STICK_H */
