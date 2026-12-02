#ifndef IMU_H
#define IMU_H

#include <stdint.h>

typedef struct {
    float roll;        /* 横滚角，度 */
    float pitch;       /* 俯仰角，度 */
    float gx, gy, gz;  /* 角速度，度/秒（已扣零偏） */
    float ax, ay, az;  /* 加速度，单位 g */
    float temp;        /* 摄氏度 */
    uint8_t addr;      /* 实际地址：0x68 或 0x69 */
    uint8_t ok;        /* 1 = 初始化成功 */
} Imu;

/* 返回 0 成功，负数失败（-1 = 找不到芯片，-2 = WHO_AM_I 不对） */
int imu_init(void);

/* 静止放在桌上时调用，采样求陀螺零偏 */
void imu_calibrate(int samples);

/* dt 单位秒，建议 0.01 */
void imu_update(float dt);

const Imu *imu_get(void);

/* Mounting orientation (0=chip up, 1=flip X, 2=flip Y, 3=rotate Z 180). */
extern volatile uint32_t g_imu_mount;

#endif /* IMU_H */
