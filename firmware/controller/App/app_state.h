#ifndef APP_STATE_H
#define APP_STATE_H

#include <stdint.h>

/* Shared state between FreeRTOS tasks.
 *
 * All values are 32-bit aligned and written as whole words, so Cortex-M3
 * reads/writes are atomic. We deliberately avoid mutexes for these simple
 * flags; if a multi-field snapshot is ever needed, use a critical section. */

extern volatile int g_armed_latch;   /* 1 = arm latched by KEY_L+KEY_R */
extern volatile int g_page;          /* OLED page 0..3 */
extern volatile int g_rf_mode;       /* 0 normal, 1 CE 1Hz, 2 continuous, 3 RX */
extern volatile int g_estop;         /* KEY_STICK1 held: send F_ESTOP */

/* SWD/debug knobs. */
extern volatile uint32_t g_log_tx;      /* 1 = print the 2 Hz debug line */
extern volatile uint32_t g_batt_mv_sim; /* nonzero = simulated handset mV */

/* 1 Hz monitor counters. */
extern volatile uint32_t g_hb_input;
extern volatile uint32_t g_hb_rc;
extern volatile uint32_t g_hb_tlm;
extern volatile uint32_t g_hb_ui;
extern volatile uint32_t g_hb_led;
extern volatile uint32_t g_hb_log;
extern volatile uint32_t g_hb_mon;

/* Key/page debug counters. */
extern volatile uint32_t g_key_r_clicks;
extern volatile uint32_t g_key_r_longs;
extern volatile uint32_t g_page_switches;

/* Cached nRF CONFIG register, so ui_task never touches SPI1 while rc_task
 * may be in the middle of a transfer. */
extern volatile uint32_t g_nrf_config;

/* Last reset cause: 1=POR, 2=PIN, 4=IWDG, 5=SFT, 6=WWDG. */
extern volatile uint32_t g_reset_cause;

/* Minimum free stack in words: 0=input, 1=rc, 2=tlm, 3=ui,
 * 4=led, 5=mon, 6=log. Updated by mon_task once per second. */
extern volatile uint32_t g_stack_min[7];

#endif /* APP_STATE_H */
