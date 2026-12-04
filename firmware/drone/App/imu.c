#include "imu.h"
#include "i2c.h"
#include "board.h"
#include "clock.h"

#include <math.h>

/* MPU9250 寄存器 */
#define REG_SMPLRT_DIV    0x19
#define REG_CONFIG        0x1A
#define REG_GYRO_CONFIG   0x1B
#define REG_ACCEL_CONFIG  0x1C
#define REG_INT_PIN_CFG   0x37
#define REG_ACCEL_XOUT_H  0x3B
#define REG_PWR_MGMT_1    0x6B
#define REG_WHO_AM_I      0x75

/* ±2g -> 16384 LSB/g，±500dps -> 65.5 LSB/(deg/s) */
#define ACCEL_SCALE  (1.0f / 16384.0f)
#define GYRO_SCALE   (1.0f / 65.5f)
#define RAD2DEG      57.29578f

static Imu s_imu;
static float s_gx_bias = 0.0f;
static float s_gy_bias = 0.0f;
static float s_gz_bias = 0.0f;

/* Low-passed accelerometer angle (vibration rejection). */
static float s_roll_acc_lp = 0.0f;
static float s_pitch_acc_lp = 0.0f;
static int   s_acc_lp_init = 0;

static int16_t be16(const uint8_t *p)
{
    return (int16_t)(((uint16_t)p[0] << 8) | p[1]);
}

int imu_init(void)
{
    uint8_t who = 0;
    uint8_t addr = 0;

    i2c1_init();

    /* 0x71 = MPU9250, 0x68 = MPU6050（GY-521 模块），寄存器兼容 */
    if (i2c_read_reg8(0x68, REG_WHO_AM_I, &who) == 0 && (who == 0x71 || who == 0x68)) {
        addr = 0x68;
    } else if (i2c_read_reg8(0x69, REG_WHO_AM_I, &who) == 0 && (who == 0x71 || who == 0x68)) {
        addr = 0x69;
    } else {
        s_imu.ok = 0;
        return (who == 0) ? -1 : -2;
    }

    s_imu.addr = addr;

    i2c_write_reg8(addr, REG_PWR_MGMT_1, 0x80);   /* 软复位 */
    delay_ms(100);
    i2c_write_reg8(addr, REG_PWR_MGMT_1, 0x01);   /* 时钟源 = 陀螺 X 轴 PLL */
    delay_ms(10);
    i2c_write_reg8(addr, REG_SMPLRT_DIV, 0x04);   /* 1kHz/(1+4) = 200Hz */
    i2c_write_reg8(addr, REG_CONFIG, 0x04);   /* DLPF 20 Hz: suppress motor vibration */       /* DLPF 41Hz，够用且噪声小 */
    i2c_write_reg8(addr, REG_GYRO_CONFIG, 0x08);  /* ±500 dps */
    i2c_write_reg8(addr, REG_ACCEL_CONFIG, 0x00); /* ±2 g */
    i2c_write_reg8(addr, REG_INT_PIN_CFG, 0x02);  /* 旁路模式（以后读磁力计用） */

    s_imu.ok = 1;
    s_imu.roll = 0.0f;
    s_imu.pitch = 0.0f;
    return 0;
}

void imu_calibrate(int samples)
{
    if (!s_imu.ok || samples <= 0) {
        return;
    }

    float sx = 0.0f, sy = 0.0f, sz = 0.0f;
    uint8_t buf[14];
    int got = 0;

    for (int i = 0; i < samples; i++) {
        if (i2c_read_reg(s_imu.addr, REG_ACCEL_XOUT_H, buf, 14) == 0) {
            sx += (float)be16(&buf[8]);
            sy += (float)be16(&buf[10]);
            sz += (float)be16(&buf[12]);
            got++;
        }
        delay_ms(2);
    }

    if (got > 0) {
        s_gx_bias = (sx / (float)got) * GYRO_SCALE;
        s_gy_bias = (sy / (float)got) * GYRO_SCALE;
        s_gz_bias = (sz / (float)got) * GYRO_SCALE;
    }
}

volatile uint32_t g_imu_fail = 0;      /* 连续读取失败次数（诊断用） */
volatile uint8_t  g_imu_raw[14];       /* 最近一次读到的 14 字节原始数据（调试用） */
static volatile uint32_t s_last_ok_ms = 0;  /* 最近一次成功读取的 millis */

int imu_present(void)
{
    if (!s_imu.ok || g_imu_fail >= 50u) {
        return 0;
    }
    /* 运行中拔线时 g_imu_fail 要涨到 50 才触发，10 Hz 下最多 5 秒；
     * 用 200 ms 新鲜度兜住这段窗口。 */
    if ((uint32_t)(millis() - s_last_ok_ms) > 200u) {
        return 0;
    }
    /* 拔线后 I2C 可能仍 ACK 但数据全 0：全 0 帧视为不健康。 */
    for (int i = 0; i < 14; i++) {
        if (g_imu_raw[i] != 0u) {
            return 1;
        }
    }
    return 0;
}

/* 安装方向（SWD 可改，改完断电重启）：
 *   0 = 芯片朝上，X 朝机头（默认）
 *   1 = 绕 X 翻转：芯片朝下，X 仍朝机头
 *   2 = 绕 Y 翻转：芯片朝下，Y 仍朝左
 *   3 = 绕 Z 转 180°：芯片朝上，X 朝机尾
 */
volatile uint32_t g_imu_mount = 1;

void imu_update(float dt)
{
    if (!s_imu.ok) {
        return;
    }

    /* 连续失败很多次 → 总线/芯片有问题。
     * 这时不能还每 10ms 去撞一次（每次失败要等 I2C 超时，会把主循环拖到几十 Hz），
     * 改成每 50 次调用（约 500ms）才重试一次。恢复后自动回到正常频率。 */
    if (g_imu_fail > 50u) {
        static uint32_t s_skip = 0;
        if (++s_skip < 50u) {
            return;
        }
        s_skip = 0;
    }

    uint8_t buf[14];
    if (i2c_read_reg(s_imu.addr, REG_ACCEL_XOUT_H, buf, 14) != 0) {
        g_imu_fail++;
        return;
    }
    g_imu_fail = 0;
    s_last_ok_ms = millis();

    for (int i = 0; i < 14; i++) {
        g_imu_raw[i] = buf[i];         /* 留一份原始数据，方便用 SWD 核对 */
    }

    float ax = (float)be16(&buf[0]) * ACCEL_SCALE;
    float ay = (float)be16(&buf[2]) * ACCEL_SCALE;
    float az = (float)be16(&buf[4]) * ACCEL_SCALE;
    float temp;
    if (s_imu.addr == 0x68) {
        temp = (float)be16(&buf[6]) / 340.0f + 36.53f;   /* MPU6050 */
    } else {
        temp = (float)be16(&buf[6]) / 333.87f + 21.0f;  /* MPU9250 */
    }
    float gx = (float)be16(&buf[8])  * GYRO_SCALE - s_gx_bias;
    float gy = (float)be16(&buf[10]) * GYRO_SCALE - s_gy_bias;
    float gz = (float)be16(&buf[12]) * GYRO_SCALE - s_gz_bias;

    /* 安装方向补偿（先扣零偏，再转到机体系） */
    switch (g_imu_mount & 3u) {
    case 1:   /* 绕 X 翻转：Y/Z 反 */
        ay = -ay; az = -az;
        gy = -gy; gz = -gz;
        break;
    case 2:   /* 绕 Y 翻转：X/Z 反 */
        ax = -ax; az = -az;
        gx = -gx; gz = -gz;
        break;
    case 3:   /* 绕 Z 转 180°：X/Y 反 */
        ax = -ax; ay = -ay;
        gx = -gx; gy = -gy;
        break;
    default:
        break;
    }

    s_imu.ax = ax;
    s_imu.ay = ay;
    s_imu.az = az;
    s_imu.temp = temp;
    s_imu.gx = gx;
    s_imu.gy = gy;
    s_imu.gz = gz;

    /* 加速度模长接近 1g 时，才认为它测的是重力方向 */
    float mag = sqrtf(ax * ax + ay * ay + az * az);
    float roll_acc = s_imu.roll;
    float pitch_acc = s_imu.pitch;

    if (mag > 0.7f && mag < 1.3f) {
        float ra = atan2f(ay, az) * RAD2DEG;
        float pa = atan2f(-ax, sqrtf(ay * ay + az * az)) * RAD2DEG;

        /* 1.6 Hz low-pass on the accelerometer angle: motor vibration
         * shows up as a fast oscillation here; the gyro still handles
         * the fast attitude changes. */
        if (!s_acc_lp_init) {
            s_roll_acc_lp = ra;
            s_pitch_acc_lp = pa;
            s_acc_lp_init = 1;
        }
        s_roll_acc_lp  += 0.10f * (ra - s_roll_acc_lp);
        s_pitch_acc_lp += 0.10f * (pa - s_pitch_acc_lp);
        roll_acc  = s_roll_acc_lp;
        pitch_acc = s_pitch_acc_lp;
    }

    /* 互补滤波：陀螺积分 98% + 加速度计 2% */
    s_imu.roll  = 0.98f * (s_imu.roll  + gx * dt) + 0.02f * roll_acc;
    s_imu.pitch = 0.98f * (s_imu.pitch + gy * dt) + 0.02f * pitch_acc;
}

const Imu *imu_get(void)
{
    return &s_imu;
}
