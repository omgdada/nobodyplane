#ifndef BARO_H
#define BARO_H

#include <stdint.h>

/* BMP280 气压计（外挂 GY-BMP280 模块，I2C 0x76 / 0x77）。
 *
 * 板载那颗（U4）实测不应答（debug-log #12/#17），所以这里按"外挂模块"设计：
 *   - 地址自适应：先试 0x76（SDO 接地），再试 0x77（SDO 接 VCC）
 *   - 用 CHIP_ID(0xD0) == 0x58 确认，避免把别的器件当成气压计
 *
 * 总线用的是现有的 i2c.h 接口：IMU_SOFT=1 时是 PB4/PB5 软件 I2C（和 GY-521 共用），
 * 默认构建时是 PB8/PB9 硬件 I2C。驱动本身不关心是哪条。
 *
 * 只在 CLI 里按需调用（`baro` 命令），不加定时任务——定高环还没做，
 * 不能让它影响 1 kHz 控制路径。
 */

/* 最近一次成功读数（SWD 可读，方便不接串口也能看） */
extern volatile uint32_t g_baro_ok;      /* 1 = 已识别并配置 */
extern volatile uint32_t g_baro_addr;    /* 0x76 / 0x77 */
extern volatile uint32_t g_baro_pa;      /* 压强 Pa */
extern volatile int32_t  g_baro_tc;      /* 温度 0.01 °C */
extern volatile uint32_t g_baro_fail;    /* 连续失败次数 */

/* 探测 + 读标定 + 配置。返回 0 成功，<0 失败。可重复调用。 */
int baro_init(void);

/* 读一次并更新 g_baro_*。返回 0 成功。未初始化时返回 -1。 */
int baro_read(void);

/* 打印一行状态（给 CLI 用）。 */
void baro_print(void);

#endif /* BARO_H */
