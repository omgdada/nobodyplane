#include "stm32f4xx.h"
#include "board.h"
#include "i2c_probe.h"
#include <stdint.h>

/* 独立 I2C 探测：不依赖之前任何 I2C 代码
 * 目的：验证"是不是 SCL/SDA 接反了"
 *   orient 0: SCL=PB8, SDA=PB9（原理图的接法）
 *   orient 1: SCL=PB9, SDA=PB8（反接）
 * 结果全部存进全局变量，用 ST-Link 直接读，不需要串口
 */

volatile uint32_t g_probe[16];
volatile uint32_t g_probe_done = 0;

static int s_scl = 8;
static int s_sda = 9;

static void dly(void)
{
    for (volatile int i = 0; i < 150; i++) {
    }
}

static void pin_low(int p)
{
    GPIOB->BSRR = (1u << (p + 16));
    GPIOB->MODER = (GPIOB->MODER & ~(3u << (p * 2))) | (1u << (p * 2));
}

static void pin_rel(int p)
{
    GPIOB->MODER &= ~(3u << (p * 2));
}

static int pin_rd(int p)
{
    return (GPIOB->IDR >> p) & 1u;
}

static void bb_start(void)
{
    pin_rel(s_sda); pin_rel(s_scl); dly();
    pin_low(s_sda); dly();
    pin_low(s_scl); dly();
}

static void bb_stop(void)
{
    pin_low(s_sda); dly();
    pin_rel(s_scl); dly();
    pin_rel(s_sda); dly();
}

static int bb_write(uint8_t b)
{
    for (int i = 7; i >= 0; i--) {
        if (b & (1u << i)) {
            pin_rel(s_sda);
        } else {
            pin_low(s_sda);
        }
        dly();
        pin_rel(s_scl); dly();
        pin_low(s_scl); dly();
    }
    pin_rel(s_sda); dly();
    pin_rel(s_scl); dly();
    int nack = pin_rd(s_sda);
    pin_low(s_scl); dly();
    return nack;
}

static int probe_addr(uint8_t a)
{
    bb_start();
    int nack = bb_write((uint8_t)(a << 1));
    bb_stop();
    return nack;              /* 0 = ACK */
}

void i2c_probe_matrix(int scl_pin, int sda_pin)
{
    RCC->AHB1ENR |= RCC_AHB1ENR_GPIOBEN;
    for (int i = 0; i < 16; i++) {
        g_probe[i] = 0xFFFFFFFF;
    }

    /* 1. 内部上拉打开时的空闲电平 */
    s_scl = scl_pin; s_sda = sda_pin;
    GPIOB->PUPDR |= (1u << 16) | (1u << 18);
    pin_rel(s_scl); pin_rel(s_sda);
    dly();
    g_probe[0] = (uint32_t)((pin_rd(s_scl) << 8) | pin_rd(s_sda));

    /* 2. 关掉内部上拉后的电平（判断外部上拉在不在） */
    GPIOB->PUPDR &= ~((3u << 16) | (3u << 18));
    dly();
    g_probe[1] = (uint32_t)((pin_rd(s_scl) << 8) | pin_rd(s_sda));
    GPIOB->PUPDR |= (1u << 16) | (1u << 18);

    /* 3. 两种引脚顺序 × 四个候选地址 */
    static const uint8_t addrs[4] = { 0x68, 0x69, 0x76, 0x77 };

    for (int o = 0; o < 2; o++) {
        s_scl = (o == 0) ? scl_pin : sda_pin;
        s_sda = (o == 0) ? sda_pin : scl_pin;
        for (int i = 0; i < 4; i++) {
            g_probe[2 + o * 4 + i] = (uint32_t)(probe_addr(addrs[i]) & 1);
        }
    }

    /* 恢复 */
    GPIOB->MODER &= ~((3u << (scl_pin * 2)) | (3u << (sda_pin * 2)));
    g_probe_done = 1;
}
