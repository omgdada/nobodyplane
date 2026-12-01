#include "led.h"
#include "board.h"

static GPIO_TypeDef *port_of(int id)
{
    switch (id) {
    case LED_B:  return LED_B_PORT;
    case LED_GL: return LED_GL_PORT;
    case LED_RL: return LED_RL_PORT;
    case LED_GR: return LED_GR_PORT;
    case LED_RR: return LED_RR_PORT;
    default:     return LED_B_PORT;
    }
}

static int pin_of(int id)
{
    switch (id) {
    case LED_B:  return LED_B_PIN;
    case LED_GL: return LED_GL_PIN;
    case LED_RL: return LED_RL_PIN;
    case LED_GR: return LED_GR_PIN;
    case LED_RR: return LED_RR_PIN;
    default:     return LED_B_PIN;
    }
}

/* 极性：蓝色 LED 是高电平点亮，其余 4 颗是共阳极，引脚拉低才亮 */
static int active_low(int id)
{
    return id != LED_B;
}

void led_init(void)
{
    RCC->AHB1ENR |= RCC_AHB1ENR_GPIOAEN | RCC_AHB1ENR_GPIOBEN | RCC_AHB1ENR_GPIOCEN;
    /* PC13/PC14 在备份域，先把 PWR 时钟打开（只是点灯，不用改 DBP） */
    RCC->APB1ENR |= RCC_APB1ENR_PWREN;

    for (int i = 0; i < LED_COUNT; i++) {
        GPIO_TypeDef *p = port_of(i);
        int pin = pin_of(i);
        p->MODER   = (p->MODER   & ~(3u << (pin * 2))) | (1u << (pin * 2)); /* 通用输出 */
        p->OTYPER &= ~(1u << pin);                                          /* 推挽 */
        p->OSPEEDR = (p->OSPEEDR & ~(3u << (pin * 2)));                     /* 低速 */
        p->PUPDR   = (p->PUPDR   & ~(3u << (pin * 2)));
        /* 默认全灭：蓝色拉低，其余（共阳极）拉高 */
        if (active_low(i)) {
            p->BSRR = (1u << pin);
        } else {
            p->BSRR = (1u << (pin + 16));
        }
    }
}

/* 极性：蓝色 LED 是高电平点亮，其余 4 颗是共阳极，引脚拉低才亮 */
void led_set(LedId id, int on)
{
    if (id < 0 || id >= LED_COUNT) {
        return;
    }
    GPIO_TypeDef *p = port_of(id);
    int pin = pin_of(id);
    int level = active_low(id) ? !on : on;

    if (level) {
        p->BSRR = (1u << pin);
    } else {
        p->BSRR = (1u << (pin + 16));
    }
}

void led_all(int on)
{
    for (int i = 0; i < LED_COUNT; i++) {
        led_set((LedId)i, on);
    }
}
