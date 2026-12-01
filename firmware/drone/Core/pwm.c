#include "pwm.h"
#include "board.h"
#include "stm32f4xx.h"

/* APB1 预分频不是 1，所以定时器时钟 = 2 x PCLK1 = 96MHz
 * 20kHz -> ARR = 96e6 / 20e3 - 1 = 4799
 */
#define PWM_ARR 4799u

static void gpio_af(GPIO_TypeDef *port, int pin, int af)
{
    port->MODER   = (port->MODER   & ~(3u << (pin * 2))) | (2u << (pin * 2));
    port->OSPEEDR = (port->OSPEEDR & ~(3u << (pin * 2))) | (2u << (pin * 2));
    port->PUPDR   = (port->PUPDR   & ~(3u << (pin * 2)));
    if (pin < 8) {
        port->AFR[0] = (port->AFR[0] & ~(0xFu << (pin * 4))) | ((uint32_t)af << (pin * 4));
    } else {
        port->AFR[1] = (port->AFR[1] & ~(0xFu << ((pin - 8) * 4))) | ((uint32_t)af << ((pin - 8) * 4));
    }
}

void pwm_init(void)
{
    RCC->AHB1ENR |= RCC_AHB1ENR_GPIOAEN | RCC_AHB1ENR_GPIOBEN;
    RCC->APB1ENR |= RCC_APB1ENR_TIM2EN | RCC_APB1ENR_TIM4EN;

    /* 先把引脚拉低（MOS 栅极有 10K 下拉，这里是双保险） */
    GPIOB->BSRR = (1u << (7 + 16)) | (1u << (6 + 16)) | (1u << (10 + 16));
    GPIOA->BSRR = (1u << (5 + 16));

    gpio_af(GPIOB, 7, 2);    /* TIM4_CH2 */
    gpio_af(GPIOB, 6, 2);    /* TIM4_CH1 */
    gpio_af(GPIOB, 10, 1);   /* TIM2_CH3 */
    gpio_af(GPIOA, 5, 1);    /* TIM2_CH1 */

    /* TIM2: CH1 + CH3 */
    TIM2->PSC = 0;
    TIM2->ARR = PWM_ARR;
    TIM2->CCR1 = 0;
    TIM2->CCR3 = 0;
    TIM2->CCMR1 = (6u << 4) | (6u << 12);      /* CH1/CH2 PWM mode 1 */
    TIM2->CCMR2 = (6u << 4);                    /* CH3 PWM mode 1 */
    TIM2->CCER  = TIM_CCER_CC1E | TIM_CCER_CC3E;
    TIM2->EGR = TIM_EGR_UG;
    TIM2->CR1 = TIM_CR1_ARPE | TIM_CR1_CEN;

    /* TIM4: CH1 + CH2 */
    TIM4->PSC = 0;
    TIM4->ARR = PWM_ARR;
    TIM4->CCR1 = 0;
    TIM4->CCR2 = 0;
    TIM4->CCMR1 = (6u << 4) | (6u << 12);
    TIM4->CCER  = TIM_CCER_CC1E | TIM_CCER_CC2E;
    TIM4->EGR = TIM_EGR_UG;
    TIM4->CR1 = TIM_CR1_ARPE | TIM_CR1_CEN;
}

/* 调试：记录最后一次写入的电机号和计算出的 CCR */
volatile uint32_t g_last_motor = 0;
volatile uint32_t g_last_ccr = 0;

void pwm_set(int motor, uint16_t duty)
{
    if (duty > 1000u) {
        duty = 1000u;
    }
    uint32_t ccr = ((uint32_t)(PWM_ARR + 1u) * duty) / 1000u;

    g_last_motor = (uint32_t)motor;
    g_last_ccr = ccr;

    switch (motor) {
    case 1: TIM4->CCR2 = ccr; break;    /* PB7 */
    case 2: TIM4->CCR1 = ccr; break;    /* PB6 */
    case 3: TIM2->CCR3 = ccr; break;    /* PB10 */
    case 4: TIM2->CCR1 = ccr; break;    /* PA5 */
    default: break;
    }
}

void pwm_all_off(void)
{
    TIM2->CCR1 = 0;
    TIM2->CCR3 = 0;
    TIM4->CCR1 = 0;
    TIM4->CCR2 = 0;
}
