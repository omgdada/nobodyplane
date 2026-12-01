#ifndef I2C_H
#define I2C_H

#include <stdint.h>

/* 硬件 I2C1：PB8 = SCL, PB9 = SDA（AF4），400kHz 快速模式 */

void i2c1_init(void);

int i2c_write_reg(uint8_t dev, uint8_t reg, const uint8_t *data, int len);
int i2c_read_reg(uint8_t dev, uint8_t reg, uint8_t *data, int len);
int i2c_write_reg8(uint8_t dev, uint8_t reg, uint8_t val);
int i2c_read_reg8(uint8_t dev, uint8_t reg, uint8_t *val);

/* 返回 0 表示设备有应答 */
int i2c_probe(uint8_t dev);

/* 总线恢复：从机把 SDA 拽住时，打 9 个 SCL 时钟 + STOP 释放总线。
 * i2c_read/write 内部检测到 BUSY 时会自动调用它，一般不需要手动调。 */
void i2c_bus_recover(void);

/* 用 GPIO 软件模拟 I2C 扫一遍总线（完全绕开硬件 I2C 外设），
 * 用来判断"是芯片不在"还是"硬件 I2C 驱动有问题"。
 * 找到的设备地址会写进 out[]，返回找到的个数。 */
int i2c_bb_scan(uint8_t *out, int max);

/* 在指定的 PB 引脚对上做软件扫描（scl/sda 为 PB 编号） */
int i2c_bb_scan2(int scl, int sda, uint8_t *out, int max);

#endif /* I2C_H */
