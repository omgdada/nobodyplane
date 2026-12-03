#include "clock.h"
#include "stm32f4xx.h"
#include "FreeRTOS.h"
#include "task.h"

/* 目标主频，可以在命令行覆盖：make CFLAGS+=-DCLK_MHZ=48
 *   16  = 只用内部 HSI，不开 PLL（最保险）
 *   24 / 32 / 48 / 96 = PLL from HSE
 */
#ifndef CLK_MHZ
#define CLK_MHZ 16
#endif

static uint32_t s_hz = 16000000u;
static void dwt_init(void);

/* 每个主频对应的 PLLN 和 Flash 等待周期（VOS1，2.7~3.6V） */
#if   CLK_MHZ == 16
#  define USE_PLL 0
#elif CLK_MHZ == 24
#  define USE_PLL 1
#  define PLL_N 48
#  define FLASH_WS 0
#elif CLK_MHZ == 32
#  define USE_PLL 1
#  define PLL_N 64
#  define FLASH_WS 1
#elif CLK_MHZ == 48
#  define USE_PLL 1
/* 板上 HSE 实测是 16MHz（丝印 16000，原理图标 8MHz 是错的）。
 * 16MHz / 16 × 192 ÷ 2 = 96MHz ← 真实主频
 * 所以 s_hz 必须写 96e6，否则 SysTick 会把 3 秒当 1.5 秒。 */
#  define PLL_M 16
#  define PLL_N 192
#  define REAL_MHZ 96
#  define FLASH_WS 3
#elif CLK_MHZ == 96
#  define USE_PLL 1
#  define PLL_M 16
#  define PLL_N 384
#  define REAL_MHZ 192
#  define FLASH_WS 5            /* 实际 192MHz（超频），仅实验用 */
#else
#  error "CLK_MHZ must be 16 / 24 / 32 / 48 / 96"
#endif

/* 允许命令行覆盖 Flash 等待周期：make CLK_MHZ=48 WS=2 */
#ifdef WS
#  undef FLASH_WS
#  define FLASH_WS WS
#endif

void clock_init(void)
{
#if USE_PLL
    /* 1. PWR 时钟 + Scale 1 */
    RCC->APB1ENR |= RCC_APB1ENR_PWREN;
    PWR->CR |= PWR_CR_VOS;

    /* 2. 外部 8MHz 晶振 */
    RCC->CR |= RCC_CR_HSEON;
    while ((RCC->CR & RCC_CR_HSERDY) == 0) {
    }

    /* 3. Flash 等待周期 —— 必须在提速之前设好 */
    FLASH->ACR = (uint32_t)FLASH_WS          /* 3 位：0/1/2/3 WS */
               | FLASH_ACR_PRFTEN
               | FLASH_ACR_ICEN
               | FLASH_ACR_DCEN;

    /* 4. PLL: M 由 PLL_M 决定（HSE 16MHz → 1MHz 输入），N 见上表，P=÷2 */
    RCC->PLLCFGR = ((uint32_t)PLL_M << RCC_PLLCFGR_PLLM_Pos)
                 | ((uint32_t)PLL_N << RCC_PLLCFGR_PLLN_Pos)
                 | (0u << RCC_PLLCFGR_PLLP_Pos)      /* 0 = /2 */
                 | RCC_PLLCFGR_PLLSRC_HSE
                 | (4u << RCC_PLLCFGR_PLLQ_Pos);

    /* 5. 总线分频：APB1 不能超过 50MHz（F411 数据手册上限）
     *
     * 注意 CLK_MHZ 是「档位名」，不是真实主频：CLK_MHZ=48 这一档实际是 96MHz。
     * 所以必须按 REAL_MHZ 判断，不能按 CLK_MHZ。
     *
     * 2026-11-27 修正：原来按 CLK_MHZ<=48 走 DIV1，结果 APB1 = 96MHz（超规格一倍），
     * I2C1 的 CR2 却按 48MHz 写 → 实际 SCL 是设定值的 2 倍。现在 APB1 = 48MHz：
     *   - I2C1 时钟 = 48MHz，与 i2c.c 的 CR2 一致
     *   - TIM2/TIM4 的时钟仍 = 96MHz（APB1 分频≠1 时定时器时钟自动 ×2），PWM 不变
     *   - USART1 在 APB2，仍是 96MHz，BRR=0x341 不变
     */
    RCC->CFGR = RCC_CFGR_HPRE_DIV1;
#if REAL_MHZ > 50
    RCC->CFGR |= RCC_CFGR_PPRE1_DIV2 | RCC_CFGR_PPRE2_DIV1;
#else
    RCC->CFGR |= RCC_CFGR_PPRE1_DIV1 | RCC_CFGR_PPRE2_DIV1;
#endif

    /* 6. 启动 PLL 并切换 */
    RCC->CR |= RCC_CR_PLLON;
    while ((RCC->CR & RCC_CR_PLLRDY) == 0) {
    }

    RCC->CFGR |= RCC_CFGR_SW_PLL;
    while ((RCC->CFGR & RCC_CFGR_SWS) != RCC_CFGR_SWS_PLL) {
    }

    s_hz = (uint32_t)REAL_MHZ * 1000000u;   /* 真实主频，不是 CLK_MHZ */
#else
    s_hz = 16000000u;   /* HSI */
#endif

    dwt_init();
}

uint32_t clock_get_hz(void)
{
    return s_hz;
}

/* DWT cycle counter is used by delay_ms() before the FreeRTOS scheduler
 * starts (SysTick belongs to FreeRTOS, so there is no millis() yet). */
static void dwt_init(void)
{
    CoreDebug->DEMCR |= CoreDebug_DEMCR_TRCENA_Msk;
    DWT->CYCCNT = 0;
    DWT->CTRL |= DWT_CTRL_CYCCNTENA_Msk;
}

/* FreeRTOS owns SysTick (1 kHz tick, see FreeRTOSConfig.h).
 * xTaskGetTickCount() is the 1 ms timebase used by the rest of the firmware.
 * Before vTaskStartScheduler() it returns 0, which is fine for the init code. */
uint32_t millis(void)
{
    return (uint32_t)xTaskGetTickCount();
}

/* Busy-wait delay based on the DWT cycle counter. Used during init,
 * before the FreeRTOS scheduler (and therefore before millis() works). */
void delay_ms(uint32_t ms)
{
    uint32_t start = DWT->CYCCNT;
    uint32_t cycles = (s_hz / 1000u) * ms;
    while ((DWT->CYCCNT - start) < cycles) {
        __asm volatile("nop");
    }
}
