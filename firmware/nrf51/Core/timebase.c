#include "timebase.h"
#include "nrf51.h"
#include "nrf51_bitfields.h"

volatile uint32_t g_time_ok = 0;

/* RTC0 直接跑在 32768 Hz 的 LFCLK 上（PRESCALER=0）。
 * ms = counter * 1000 / 32768 = counter * 125 / 4096
 * 先乘 125 再右移 12：24 位计数器最大 2^24，乘 125 不会溢出 32 位。
 */
void time_init(void)
{
    /* 板上没有 32.768kHz 晶振，使用内部 RC（LFCLKSRC.SRC = 0）。 */
    NRF_CLOCK->LFCLKSRC = CLOCK_LFCLKSRC_SRC_RC;
    NRF_CLOCK->EVENTS_LFCLKSTARTED = 0;
    NRF_CLOCK->TASKS_LFCLKSTART = 1;
    for (volatile int i = 0; i < 100000 && NRF_CLOCK->EVENTS_LFCLKSTARTED == 0; i++) {
    }

    /* RC 起不来时用 HFCLK 合成 32.768kHz，保证时基不会卡在 0 */
    if (NRF_CLOCK->EVENTS_LFCLKSTARTED == 0) {
        NRF_CLOCK->LFCLKSRC = CLOCK_LFCLKSRC_SRC_Synth;
        NRF_CLOCK->EVENTS_LFCLKSTARTED = 0;
        NRF_CLOCK->TASKS_LFCLKSTART = 1;
        for (volatile int i = 0; i < 100000 && NRF_CLOCK->EVENTS_LFCLKSTARTED == 0; i++) {
        }
    }
    g_time_ok = (NRF_CLOCK->EVENTS_LFCLKSTARTED != 0) ? 1u : 0u;

    /* 最后兜底：LFCLK 完全起不来时用 TIMER1（16MHz/16 = 1MHz，32 位）。
     * 正常路径不会走到这里，电池采样不能因为时基失败而静默停掉。 */
    if (g_time_ok == 0) {
        NRF_TIMER1->MODE = 0;
        NRF_TIMER1->BITMODE = TIMER_BITMODE_BITMODE_32Bit;
        NRF_TIMER1->PRESCALER = 4;
        NRF_TIMER1->TASKS_START = 1;
        g_time_ok = 2;
        return;
    }

    NRF_RTC0->PRESCALER = 0;
    NRF_RTC0->TASKS_START = 1;
}

uint32_t time_ms(void)
{
    if (g_time_ok == 2) {
        NRF_TIMER1->TASKS_CAPTURE[0] = 1;     /* nRF51 的 TIMER 没有 COUNTER 寄存器 */
        return NRF_TIMER1->CC[0] / 1000u;     /* 1MHz -> ms */
    }
    uint32_t c = NRF_RTC0->COUNTER & RTC_COUNTER_COUNTER_Msk;
    return (c * 125u) >> 12;
}
