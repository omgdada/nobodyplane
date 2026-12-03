#include "wdg.h"
#include "stm32f1xx.h"
#include "uart.h"

volatile uint32_t g_wdg_enable = 1;
volatile uint32_t g_wdg_on = 0;
volatile uint32_t g_wdg_kicks = 0;

/* LSI ~40 kHz, PR=4 -> /64 = 625 Hz, RLR=1250 -> 2.0 s.
 * Same 2 s timeout as the drone's IWDG. */
void wdg_start(void)
{
    if (!g_wdg_enable || g_wdg_on) {
        return;
    }

    IWDG->KR = 0xCCCC;          /* start */
    IWDG->KR = 0x5555;          /* allow PR/RLR writes */
    IWDG->PR = 4;
    IWDG->RLR = 1250;
    while (IWDG->SR != 0) {
    }
    IWDG->KR = 0xAAAA;          /* reload */

    g_wdg_on = 1;
    /* Do NOT use log_printf() here: this runs in the 100 Hz input task,
     * whose stack is only 192 words. log_printf() has a 128-byte buffer
     * plus vsnprintf() internals and used to overflow that stack, which
     * tripped the overflow hook and let the IWDG reset the handset. */
    uart_write("[WDG] on, 2s timeout\r\n");
}

void wdg_kick(void)
{
    if (g_wdg_on) {
        IWDG->KR = 0xAAAA;
        g_wdg_kicks++;
    }
}
