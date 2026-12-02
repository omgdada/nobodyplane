/* 手柄固件 —— FreeRTOS 版
 *
 * 初始化外设后创建 7 个任务（见 App/app_tasks.c），主循环不再直接处理
 * 摇杆/按键/OLED/串口。任务划分：
 *   input 100 Hz  摇杆 + 按键 + 解锁/切页
 *   rc     1 kHz  100 Hz RC 帧（先 UART，后 nRF）+ RF 诊断模式
 *   tlm   100 Hz  收机体 TLM
 *   ui     10 Hz  OLED 绘制 + 刷新
 *   led    50 Hz  DS2/DS3/蜂鸣器
 *   log     2 Hz  可选文本日志
 *   mon     1 Hz  任务心跳监视
 */

#include "stm32f1xx.h"
#include "board.h"
#include "clock.h"
#include "uart.h"
#include "adc.h"
#include "stick.h"
#include "keys.h"
#include "oled.h"
#include "nrf24.h"
#include "tlm.h"
#include "rc_tx.h"
#include "app_tasks.h"
#include "app_state.h"

#include <stdio.h>

/* ---------------------------------------------------------------- GPIO */

static void gpio_init(void)
{
    RCC->APB2ENR |= RCC_APB2ENR_IOPAEN | RCC_APB2ENR_IOPBEN
                  | RCC_APB2ENR_IOPCEN | RCC_APB2ENR_AFIOEN;

    /* 关掉 JTAG，只保留 SWD（PB3 要当 LED 用；PB4 空出来） */
    AFIO->MAPR = (AFIO->MAPR & ~AFIO_MAPR_SWJ_CFG) | AFIO_MAPR_SWJ_CFG_JTAGDISABLE;

    /* LED0 = PB7，LED1 = PB3，推挽输出 2MHz */
    GPIOB->CRL = (GPIOB->CRL & ~(0xFu << 28)) | (0x2u << 28);
    GPIOB->CRL = (GPIOB->CRL & ~(0xFu << 12)) | (0x2u << 12);

    /* 蜂鸣器 PC14 推挽输出 */
    GPIOC->CRH = (GPIOC->CRH & ~(0xFu << 24)) | (0x2u << 24);

    /* 按键：上拉输入（0b1000），按下 = 低电平
     *   KEY_L = PB11, KEY_STICK1 = PB10, KEY_STICK2 = PA8, KEY_R = PC15
     *   NRF_IRQ = PC13 也先当输入上拉 */
    GPIOB->CRH = (GPIOB->CRH & ~(0xFu << 12)) | (0x8u << 12);
    GPIOB->CRH = (GPIOB->CRH & ~(0xFu << 8))  | (0x8u << 8);
    GPIOA->CRH = (GPIOA->CRH & ~(0xFu << 0))  | (0x8u << 0);
    GPIOC->CRH = (GPIOC->CRH & ~(0xFu << 28)) | (0x8u << 28);
    GPIOC->CRH = (GPIOC->CRH & ~(0xFu << 20)) | (0x8u << 20);

    /* 上电默认关灯、关蜂鸣器 */
    DS2_PORT->BSRR = (1u << DS2_PIN);
    DS3_PORT->BSRR = (1u << DS3_PIN);
    BEEP_PORT->BRR  = (1u << BEEP_PIN);
}

/* ---------------------------------------------------------------- main */

static uint32_t reset_cause_capture(void)
{
    uint32_t csr = RCC->CSR;
    uint32_t cause = 0;

    if (csr & RCC_CSR_IWDGRSTF)      cause = 4;
    else if (csr & RCC_CSR_WWDGRSTF) cause = 6;
    else if (csr & RCC_CSR_SFTRSTF)  cause = 5;
    else if (csr & RCC_CSR_PORRSTF)  cause = 1;
    else if (csr & RCC_CSR_PINRSTF)  cause = 2;

    RCC->CSR |= RCC_CSR_RMVF;        /* clear the flags for next boot */
    return cause;
}

int main(void)
{
    g_reset_cause = reset_cause_capture();

    clock_init();
    gpio_init();
    uart_init();
    adc_init();
    oled_init();
    stick_init();
    keys_init();
    tlm_init();

    log_printf("\r\n=== nobodyplane controller v0.2 (FreeRTOS) ===\r\n");
    log_printf("reset cause: %lu\r\n", (unsigned long)g_reset_cause);
    log_printf("calibrating sticks, keep them centered...\r\n");

    delay_ms(100);
    stick_calibrate();

    log_printf("center: ROL=%d PIT=%d YAW=%d THR=%d\r\n",
               stick_get(ST_ROLL)->center, stick_get(ST_PITCH)->center,
               stick_get(ST_YAW)->center, stick_get(ST_THR)->center);

    /* ---- nRF24L01 ---- */
    int nrf = nrf_init();
    log_printf("nrf24      : init=%d  CONFIG=0x%02X RF_CH=%d STATUS=0x%02X\r\n",
               nrf, nrf_read_reg(0x00), nrf_read_reg(0x05), nrf_read_reg(0x07));
    log_printf("             addr=NBPL1 ch=%d 1Mbps 16B payload\r\n", NRF_CHANNEL);
    if (nrf == 0) {
        log_printf("nrf24 ready, sending RC frames at 100Hz\r\n");
    } else {
        log_printf("nrf24 FAILED - check SPI1 (PA5/6/7) CE(PA3) CSN(PA4)\r\n");
    }
    log_printf("\r\n");

    /* Normal mode M0. rf_set_mode() is only called on mode changes, so its
     * ~110-byte log line never runs in the 100 Hz hot path. */
    g_rf_mode = 0;
    rc_tx_apply_mode(0);

    app_tasks_start();

    /* app_tasks_start() does not return. */
    for (;;) {
    }
}
