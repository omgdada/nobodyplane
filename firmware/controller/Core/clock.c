#include "clock.h"
#include "stm32f1xx.h"
#include "FreeRTOS.h"
#include "task.h"

/* 8 MHz HSE -> PLL x9 -> 72 MHz.
 * APB1 = 36 MHz, APB2 = 72 MHz, ADC = 12 MHz. */
static uint32_t s_hz = 72000000u;

static void dwt_init(void)
{
    CoreDebug->DEMCR |= CoreDebug_DEMCR_TRCENA_Msk;
    DWT->CYCCNT = 0;
    DWT->CTRL |= DWT_CTRL_CYCCNTENA_Msk;
}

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

    SystemCoreClock = s_hz;
    dwt_init();
}

uint32_t clock_get_hz(void)
{
    return s_hz;
}

/* FreeRTOS owns SysTick (1 kHz tick, see FreeRTOSConfig.h).
 * xTaskGetTickCount() is the 1 ms timebase used by the rest of the firmware.
 * Before vTaskStartScheduler() it returns 0, which is fine for init code. */
uint32_t millis(void)
{
    return (uint32_t)xTaskGetTickCount();
}

/* Busy-wait based on the DWT cycle counter during init; after the scheduler
 * starts, yield to other tasks instead of burning CPU. */
void delay_ms(uint32_t ms)
{
    if (xTaskGetSchedulerState() == taskSCHEDULER_RUNNING) {
        vTaskDelay(pdMS_TO_TICKS(ms));
        return;
    }

    uint32_t start = DWT->CYCCNT;
    uint32_t cycles = (s_hz / 1000u) * ms;
    while ((DWT->CYCCNT - start) < cycles) {
        __asm volatile("nop");
    }
}
