#ifndef WDG_H
#define WDG_H

#include <stdint.h>

/* IWDG is started on the first arm (same idea as the drone's fc_arm).
 * Set g_wdg_enable = 0 via SWD *before* arming to disable it for bench work. */
extern volatile uint32_t g_wdg_enable;   /* 1 = allow start (default) */
extern volatile uint32_t g_wdg_on;       /* 1 = IWDG is running */
extern volatile uint32_t g_wdg_kicks;    /* successful feeds */

void wdg_start(void);                    /* idempotent; no-op if disabled */
void wdg_kick(void);                     /* feed only if running */

#endif /* WDG_H */
