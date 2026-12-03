#ifndef STATUS_H
#define STATUS_H

#include <stdint.h>

/* Reset cause reported by led_status_init(): 1=POR, 2=NRST, 3=BOR, 4=IWDG, 5=SFT. */
extern volatile uint32_t g_reset_cause;
extern volatile uint32_t g_led_test;

void status_init(void);
void status_tick(uint32_t now);
void status_selftest_start(void);
void status_selftest_stop(void);

#endif /* STATUS_H */
