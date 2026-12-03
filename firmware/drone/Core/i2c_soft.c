#include "i2c_soft.h"
#include "board.h"
#include "stm32f4xx.h"

/* 软件模拟 I2C，接外部 GY-9250 模块
 *   SCL = PB5 (P1 排针第 4 脚 E_SCL)
 *   SDA = PB4 (P1 排针第 3 脚 E_SDA)
 * 开漏模拟：拉低 = 切成输出 0；释放 = 切回输入（靠模块上的 4.7K 上拉）
 */

#define SCL_PIN SOFT_I2C_SCL_PIN
#define SDA_PIN SOFT_I2C_SDA_PIN

#define PIN_MASK (((1u) << SCL_PIN) | ((1u) << SDA_PIN))

static void bb_delay(void)
{
    for (volatile int i = 0; i < 60; i++) {
    }
}

static void scl_low(void)
{
    GPIOB->BSRR = (1u << (SCL_PIN + 16));
    GPIOB->MODER = (GPIOB->MODER & ~(3u << (SCL_PIN * 2))) | (1u << (SCL_PIN * 2));
}

static void scl_high(void)
{
    GPIOB->MODER &= ~(3u << (SCL_PIN * 2));
}

static void sda_low(void)
{
    GPIOB->BSRR = (1u << (SDA_PIN + 16));
    GPIOB->MODER = (GPIOB->MODER & ~(3u << (SDA_PIN * 2))) | (1u << (SDA_PIN * 2));
}

static void sda_high(void)
{
    GPIOB->MODER &= ~(3u << (SDA_PIN * 2));
}

static int sda_read(void)
{
    return (GPIOB->IDR >> SDA_PIN) & 1u;
}

static void bb_start(void)
{
    sda_high(); scl_high(); bb_delay();
    sda_low();  bb_delay();
    scl_low();  bb_delay();
}

static void bb_stop(void)
{
    sda_low();  bb_delay();
    scl_high(); bb_delay();
    sda_high(); bb_delay();
}

static int bb_write_byte(uint8_t b)
{
    for (int i = 7; i >= 0; i--) {
        if (b & (1u << i)) {
            sda_high();
        } else {
            sda_low();
        }
        bb_delay();
        scl_high(); bb_delay();
        scl_low();  bb_delay();
    }
    sda_high(); bb_delay();
    scl_high(); bb_delay();
    int nack = sda_read();
    scl_low(); bb_delay();
    return nack;
}

static uint8_t bb_read_byte(int ack)
{
    uint8_t v = 0;
    sda_high();
    for (int i = 7; i >= 0; i--) {
        bb_delay();
        scl_high(); bb_delay();
        v = (uint8_t)((v << 1) | (sda_read() ? 1u : 0u));
        scl_low(); bb_delay();
    }
    if (ack) {
        sda_low();
    } else {
        sda_high();
    }
    bb_delay();
    scl_high(); bb_delay();
    scl_low(); bb_delay();
    sda_high();
    return v;
}

void i2c1_init(void)
{
    RCC->AHB1ENR |= RCC_AHB1ENR_GPIOBEN;
    GPIOB->BSRR = PIN_MASK;                 /* 输出寄存器先写 1 */

    /* 只清 PB4/PB5 的 MODER，千万不能碰别的脚。
     * 旧代码写成 ~(PIN_MASK * 3u)：PIN_MASK=0x30，乘 3 得 0x90，
     * 实际清掉的是 bit7（PB3 的 MODER 高位）和 bit4，把 UART1_RX(PB3)
     * 从“复用”改成了“输入”，有线链路因此一个字节都收不到。 */
    GPIOB->MODER &= ~((3u << (SCL_PIN * 2)) | (3u << (SDA_PIN * 2)));

    GPIOB->PUPDR = (GPIOB->PUPDR
                    & ~((3u << (SCL_PIN * 2)) | (3u << (SDA_PIN * 2))))
                 | (1u << (SCL_PIN * 2)) | (1u << (SDA_PIN * 2));
    bb_delay();
}

int i2c_probe(uint8_t dev)
{
    bb_start();
    int nack = bb_write_byte((uint8_t)(dev << 1));
    bb_stop();
    return (nack == 0) ? 0 : -1;
}

int i2c_write_reg(uint8_t dev, uint8_t reg, const uint8_t *data, int len)
{
    bb_start();
    if (bb_write_byte((uint8_t)(dev << 1)) != 0) {
        bb_stop();
        return -1;
    }
    if (bb_write_byte(reg) != 0) {
        bb_stop();
        return -2;
    }
    for (int i = 0; i < len; i++) {
        if (bb_write_byte(data[i]) != 0) {
            bb_stop();
            return -3;
        }
    }
    bb_stop();
    return 0;
}

int i2c_read_reg(uint8_t dev, uint8_t reg, uint8_t *data, int len)
{
    if (len <= 0) {
        return -1;
    }

    bb_start();
    if (bb_write_byte((uint8_t)(dev << 1)) != 0) {
        bb_stop();
        return -1;
    }
    if (bb_write_byte(reg) != 0) {
        bb_stop();
        return -2;
    }

    bb_start();
    if (bb_write_byte((uint8_t)((dev << 1) | 1)) != 0) {
        bb_stop();
        return -3;
    }

    for (int i = 0; i < len; i++) {
        data[i] = bb_read_byte(i < (len - 1));
    }
    bb_stop();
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

/* 诊断用：软件扫描 */
int i2c_bb_scan(uint8_t *out, int max)
{
    int n = 0;
    for (uint8_t a = 0x08; a < 0x78; a++) {
        if (i2c_probe(a) == 0) {
            if (n < max) {
                out[n] = a;
            }
            n++;
        }
    }
    return n;
}

/* 诊断用：指定引脚对的扫描（main.c 里对 PB8/9、PB6/7、PB4/5 各扫一遍）。
 *
 * 注意：这个版本（IMU_SOFT=1）的总线固定走 PB4/PB5，没有"任意引脚"的能力。
 * 所以只有当请求的正是 PB4/PB5 时才真扫；
 * 其它引脚对返回 -1（main.c 会当成 0），避免误报"别的引脚上也有器件"。
 * 之所以必须有这个函数：走软件 I2C 时 i2c.c 不参与编译，而 main.c 无条件调用它，
 * 不提供就会链接失败（undefined reference）。
 */
int i2c_bb_scan2(int scl, int sda, uint8_t *out, int max)
{
    if (scl == SCL_PIN && sda == SDA_PIN) {
        return i2c_bb_scan(out, max);
    }
    return -1;
}
