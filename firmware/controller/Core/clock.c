#include "clock.h"
#include "stm32f1xx.h"

static volatile uint32_t s_tick = 0;

void clock_init(void)
{
    /* 1. 打开外部 8MHz 晶振并等待稳定 */
    RCC->CR |= RCC_CR_HSEON;
    while ((RCC->CR & RCC_CR_HSERDY) == 0) {
    }

    /* 2. Flash 等待周期：72MHz 需要 2 个等待周期 + 预取 */
    FLASH->ACR = FLASH_ACR_PRFTBE | FLASH_ACR_LATENCY_2;

    /* 3. 分频 + PLL：AHB/1，APB1/2（36MHz），APB2/1（72MHz），ADC/6（12MHz） */
    RCC->CFGR = RCC_CFGR_HPRE_DIV1
              | RCC_CFGR_PPRE1_DIV2
              | RCC_CFGR_PPRE2_DIV1
              | RCC_CFGR_ADCPRE_DIV6
              | RCC_CFGR_PLLSRC          /* PLL 时钟源 = HSE */
              | RCC_CFGR_PLLMULL9;       /* 8MHz x 9 = 72MHz */

    /* 4. 启动 PLL */
    RCC->CR |= RCC_CR_PLLON;
    while ((RCC->CR & RCC_CR_PLLRDY) == 0) {
    }

    /* 5. 切换到 PLL 作为系统时钟 */
    RCC->CFGR = (RCC->CFGR & ~RCC_CFGR_SW) | RCC_CFGR_SW_PLL;
    while ((RCC->CFGR & RCC_CFGR_SWS) != RCC_CFGR_SWS_PLL) {
    }

    SystemCoreClock = 72000000u;
}

void systick_init(void)
{
    SysTick_Config(SystemCoreClock / 1000u);
}

void SysTick_Handler(void)
{
    s_tick++;
}

uint32_t millis(void)
{
    return s_tick;
}

void delay_ms(uint32_t ms)
{
    uint32_t start = s_tick;
    while ((s_tick - start) < ms) {
    }
}
