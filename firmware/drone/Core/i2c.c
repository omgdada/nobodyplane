#include "i2c.h"
#include "stm32f4xx.h"

/* 等待标志的超时（循环次数）。
 * 原来是 200000 —— 总线被拽死时，单次 wait_flag 要空转 200000 次（约 10~20ms），
 * 而 imu_update 每 10ms 就调一次 I2C，结果主循环被拖到 20Hz（心跳灯都看不出来）。
 * 改成 3000（约 0.2ms）后，失败能快速返回，主循环不受影响。
 * I2C 正常时标志是微秒级就置位的，这个值绰绰有余。 */
#define I2C_TIMEOUT 3000

/* I2C1 挂的 APB1 时钟与目标 SCL 频率（2026-11-27 由 100kHz 提到 400kHz Fast mode） */
#define I2C_PCLK1_HZ  48000000u
#define I2C_SPEED_HZ  400000u

static int wait_flag(volatile uint32_t *reg, uint32_t flag, int expect_set)
{
    int n = I2C_TIMEOUT;
    while (n--) {
        int is_set = ((*reg & flag) != 0);
        if (is_set == expect_set) {
            return 0;
        }
    }
    return -1;
}

static void i2c_clear_addr(void)
{
    (void)I2C1->SR1;
    (void)I2C1->SR2;
}

/* ---------------- 总线恢复（Bus clear） ----------------
 * 从机卡在"读某个字节"的中间、或总线被拽住时，SDA 会一直被拉低，
 * 之后所有事务都失败（SR2.BUSY 永远不清）。
 * 标准救法（NXP I2C 规范 3.1.16）：主机把 SCL 打 9 个时钟让从机吐完剩下的位，
 * 再产生一个 STOP，然后重新初始化 I2C 外设。
 *
 * 注意：必须用 GPIO 手动打，不能靠 I2C 外设——外设已经卡住了。
 */
void i2c_bus_recover(void)
{
    I2C1->CR1 = 0;                                  /* 关掉 I2C，让引脚可控 */

    /* PB8/PB9 → 通用开漏输出 + 上拉 */
    GPIOB->MODER = (GPIOB->MODER & ~((3u << 16) | (3u << 18))) | (1u << 16) | (1u << 18);
    GPIOB->OTYPER |= (1u << 8) | (1u << 9);
    GPIOB->PUPDR = (GPIOB->PUPDR & ~((3u << 16) | (3u << 18))) | (1u << 16) | (1u << 18);

    GPIOB->BSRR = (1u << 8) | (1u << 9);            /* 两条线都释放为高 */
    for (volatile int i = 0; i < 400; i++) {
    }

    for (int k = 0; k < 9; k++) {                   /* 9 个时钟 */
        GPIOB->BSRR = (1u << (8 + 16));             /* SCL = 0 */
        for (volatile int i = 0; i < 400; i++) {
        }
        GPIOB->BSRR = (1u << 8);                    /* SCL = 1 */
        for (volatile int i = 0; i < 400; i++) {
        }
    }

    /* STOP：SCL 高电平期间，SDA 由低变高 */
    GPIOB->BSRR = (1u << (8 + 16));
    for (volatile int i = 0; i < 400; i++) {
    }
    GPIOB->BSRR = (1u << (9 + 16));
    for (volatile int i = 0; i < 400; i++) {
    }
    GPIOB->BSRR = (1u << 8);
    for (volatile int i = 0; i < 400; i++) {
    }
    GPIOB->BSRR = (1u << 9);
    for (volatile int i = 0; i < 400; i++) {
    }

    i2c1_init();                                    /* 重新初始化外设 */
}

/* 每次事务前检查总线是否空闲；忙就先做一次恢复，再试一次 */
static int i2c_wait_idle(void)
{
    if (wait_flag(&I2C1->SR2, I2C_SR2_BUSY, 0) == 0) {
        return 0;
    }
    i2c_bus_recover();
    return wait_flag(&I2C1->SR2, I2C_SR2_BUSY, 0);
}

void i2c1_init(void)
{
    RCC->APB1ENR |= RCC_APB1ENR_I2C1EN;
    RCC->AHB1ENR |= RCC_AHB1ENR_GPIOBEN;

    /* PB8/PB9：复用开漏，AF4 */
    GPIOB->MODER = (GPIOB->MODER & ~((3u << 16) | (3u << 18)))
                 | (2u << 16) | (2u << 18);
    GPIOB->OTYPER |= (1u << 8) | (1u << 9);          /* 开漏 */
    GPIOB->OSPEEDR |= (2u << 16) | (2u << 18);
    GPIOB->PUPDR = (GPIOB->PUPDR & ~((3u << 16) | (3u << 18)))
                 | (1u << 16) | (1u << 18);          /* 内部上拉（外部还有 4.7K） */
    GPIOB->AFR[1] = (GPIOB->AFR[1] & ~((0xFu << 0) | (0xFu << 4)))
                  | (4u << 0) | (4u << 4);

    I2C1->CR1 = 0;
    I2C1->CR1 |= I2C_CR1_SWRST;
    I2C1->CR1 &= ~I2C_CR1_SWRST;

    /* 2026-11-27：APB1 已改成 /2 = 48MHz（见 clock.c），CR2 与之一致。
     *
     * 提速到 400kHz（Fast mode）：
     *   CCR   = PCLK1 / (3 * 400k) = 48M / 1.2M = 40，且必须置 F/S 位（CCR bit15）
     *   TRISE = 300ns * 48MHz + 1 = 15   （Fast mode 的 SCL 上升沿上限）
     *
     * 原来 100kHz 读 MPU9250 的 14 字节要 ~1.5ms，而 imu_update 每 10ms 调一次，
     * 吃掉主循环 15%，循环只有 857Hz。400kHz 后降到 ~0.4ms，循环回到 ~980Hz。
     * MPU9250 支持 400kHz，外部 4.7k 上拉也够（Fast mode 上限 4.7k）。 */
    I2C1->CR2   = (uint16_t)(I2C_PCLK1_HZ / 1000000u);            /* 48 */
    I2C1->CCR   = (uint16_t)(I2C_PCLK1_HZ / (3u * I2C_SPEED_HZ))  /* 40 */
                | (1u << 15);                                     /* F/S = Fast mode */
    I2C1->TRISE = (uint16_t)((I2C_PCLK1_HZ / 1000000u) * 300u / 1000u + 1u);  /* 15 */
    I2C1->CR1 |= I2C_CR1_PE;
}

int i2c_probe(uint8_t dev)
{
    if (i2c_wait_idle() != 0) {
        return -1;
    }
    I2C1->CR1 |= I2C_CR1_START;
    if (wait_flag(&I2C1->SR1, I2C_SR1_SB, 1) != 0) {
        return -1;
    }
    I2C1->DR = (uint16_t)(dev << 1);
    if (wait_flag(&I2C1->SR1, I2C_SR1_ADDR, 1) != 0) {
        I2C1->CR1 |= I2C_CR1_STOP;
        return -1;
    }
    i2c_clear_addr();
    I2C1->CR1 |= I2C_CR1_STOP;
    return 0;
}

int i2c_write_reg(uint8_t dev, uint8_t reg, const uint8_t *data, int len)
{
    if (i2c_wait_idle() != 0) {
        return -1;
    }

    I2C1->CR1 |= I2C_CR1_START;
    if (wait_flag(&I2C1->SR1, I2C_SR1_SB, 1) != 0) {
        return -2;
    }

    I2C1->DR = (uint16_t)(dev << 1);
    if (wait_flag(&I2C1->SR1, I2C_SR1_ADDR, 1) != 0) {
        I2C1->CR1 |= I2C_CR1_STOP;
        return -3;
    }
    i2c_clear_addr();

    if (wait_flag(&I2C1->SR1, I2C_SR1_TXE, 1) != 0) {
        I2C1->CR1 |= I2C_CR1_STOP;
        return -4;
    }
    I2C1->DR = reg;

    for (int i = 0; i < len; i++) {
        if (wait_flag(&I2C1->SR1, I2C_SR1_TXE, 1) != 0) {
            I2C1->CR1 |= I2C_CR1_STOP;
            return -5;
        }
        I2C1->DR = data[i];
    }

    if (wait_flag(&I2C1->SR1, I2C_SR1_BTF, 1) != 0) {
        I2C1->CR1 |= I2C_CR1_STOP;
        return -6;
    }
    I2C1->CR1 |= I2C_CR1_STOP;
    return 0;
}

int i2c_read_reg(uint8_t dev, uint8_t reg, uint8_t *data, int len)
{
    if (len <= 0) {
        return -1;
    }
    if (i2c_wait_idle() != 0) {
        return -1;
    }

    /* 写寄存器地址 */
    I2C1->CR1 |= I2C_CR1_START;
    if (wait_flag(&I2C1->SR1, I2C_SR1_SB, 1) != 0) {
        return -2;
    }
    I2C1->DR = (uint16_t)(dev << 1);
    if (wait_flag(&I2C1->SR1, I2C_SR1_ADDR, 1) != 0) {
        I2C1->CR1 |= I2C_CR1_STOP;
        return -3;
    }
    i2c_clear_addr();

    if (wait_flag(&I2C1->SR1, I2C_SR1_TXE, 1) != 0) {
        I2C1->CR1 |= I2C_CR1_STOP;
        return -4;
    }
    I2C1->DR = reg;
    if (wait_flag(&I2C1->SR1, I2C_SR1_BTF, 1) != 0) {
        I2C1->CR1 |= I2C_CR1_STOP;
        return -5;
    }

    /* 重复起始 + 读 */
    I2C1->CR1 |= I2C_CR1_START;
    if (wait_flag(&I2C1->SR1, I2C_SR1_SB, 1) != 0) {
        I2C1->CR1 |= I2C_CR1_STOP;
        return -6;
    }
    I2C1->DR = (uint16_t)((dev << 1) | 1);

    if (len == 1) {
        I2C1->CR1 &= ~I2C_CR1_ACK;
        if (wait_flag(&I2C1->SR1, I2C_SR1_ADDR, 1) != 0) {
            I2C1->CR1 |= I2C_CR1_STOP;
            return -7;
        }
        i2c_clear_addr();
        I2C1->CR1 |= I2C_CR1_STOP;
        if (wait_flag(&I2C1->SR1, I2C_SR1_RXNE, 1) != 0) {
            return -8;
        }
        data[0] = (uint8_t)I2C1->DR;
        I2C1->CR1 |= I2C_CR1_ACK;
        return 0;
    }

    I2C1->CR1 |= I2C_CR1_ACK;
    if (wait_flag(&I2C1->SR1, I2C_SR1_ADDR, 1) != 0) {
        I2C1->CR1 |= I2C_CR1_STOP;
        return -7;
    }
    i2c_clear_addr();

    for (int i = 0; i < len; i++) {
        if (i == len - 2) {
            if (wait_flag(&I2C1->SR1, I2C_SR1_BTF, 1) != 0) {
                I2C1->CR1 |= I2C_CR1_STOP;
                return -9;
            }
            I2C1->CR1 &= ~I2C_CR1_ACK;
            data[i] = (uint8_t)I2C1->DR;
        } else if (i == len - 1) {
            I2C1->CR1 |= I2C_CR1_STOP;
            if (wait_flag(&I2C1->SR1, I2C_SR1_RXNE, 1) != 0) {
                return -10;
            }
            data[i] = (uint8_t)I2C1->DR;
        } else {
            if (wait_flag(&I2C1->SR1, I2C_SR1_RXNE, 1) != 0) {
                I2C1->CR1 |= I2C_CR1_STOP;
                return -11;
            }
            data[i] = (uint8_t)I2C1->DR;
        }
    }
    I2C1->CR1 |= I2C_CR1_ACK;
    return 0;
}

int i2c_write_reg8(uint8_t dev, uint8_t reg, uint8_t val)
{
    return i2c_write_reg(dev, reg, &val, 1);
}

int i2c_read_reg8(uint8_t dev, uint8_t reg, uint8_t *val)
{
    return i2c_read_reg(dev, reg, val, 1);
}

/* ============================================================
 *  软件模拟 I2C 扫描（只用 GPIO，PB8=SCL, PB9=SDA）
 *  开漏模拟：要拉低就把引脚切成输出 0，要释放就切回输入（靠外部上拉）
 * ============================================================ */

static int s_scl = 8;
static int s_sda = 9;

static void bb_delay(void)
{
    for (volatile int i = 0; i < 40; i++) {
    }
}

static void bb_low(int pin)
{
    GPIOB->BSRR = (1u << (pin + 16));
    GPIOB->MODER = (GPIOB->MODER & ~(3u << (pin * 2))) | (1u << (pin * 2));
}

static void bb_release(int pin)
{
    GPIOB->MODER &= ~(3u << (pin * 2));      /* 输入 = 高阻，靠上拉拉高 */
}

static int bb_read(int pin)
{
    return (GPIOB->IDR >> pin) & 1u;
}

static void bb_start(void)
{
    bb_release(s_sda); bb_release(s_scl); bb_delay();
    bb_low(s_sda); bb_delay();
    bb_low(s_scl); bb_delay();
}

static void bb_stop(void)
{
    bb_low(s_sda); bb_delay();
    bb_release(s_scl); bb_delay();
    bb_release(s_sda); bb_delay();
}

static int bb_write_byte(uint8_t b)
{
    for (int i = 7; i >= 0; i--) {
        if (b & (1u << i)) { bb_release(s_sda); } else { bb_low(s_sda); }
        bb_delay();
        bb_release(s_scl); bb_delay();
        bb_low(s_scl); bb_delay();
    }
    bb_release(s_sda); bb_delay();          /* 释放 SDA 等 ACK */
    bb_release(s_scl); bb_delay();
    int nack = bb_read(s_sda);
    bb_low(s_scl); bb_delay();
    return nack;                            /* 0 = 有应答 */
}

/* 在任意一对 PB 引脚上扫总线 */
int i2c_bb_scan2(int scl, int sda, uint8_t *out, int max)
{
    int n = 0;
    s_scl = scl;
    s_sda = sda;

    GPIOB->BSRR = (1u << s_scl) | (1u << s_sda);   /* 输出寄存器先置高 */
    bb_release(s_scl);
    bb_release(s_sda);

    for (uint8_t a = 0x08; a < 0x78; a++) {
        bb_start();
        int nack = bb_write_byte((uint8_t)(a << 1));
        bb_stop();
        if (nack == 0) {
            if (n < max) {
                out[n] = a;
            }
            n++;
        }
        bb_delay();
    }

    /* 恢复成复用功能给硬件 I2C 用 */
    GPIOB->MODER = (GPIOB->MODER & ~((3u << (scl * 2)) | (3u << (sda * 2))))
                 | (2u << (scl * 2)) | (2u << (sda * 2));
    return n;
}

int i2c_bb_scan(uint8_t *out, int max)
{
    return i2c_bb_scan2(8, 9, out, max);
}
