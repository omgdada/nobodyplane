#ifndef APP_TASKS_H
#define APP_TASKS_H

#include <stdint.h>

/* Task heartbeats (incremented once per task loop). */
extern volatile uint32_t g_hb_ctl;
extern volatile uint32_t g_hb_rc;
extern volatile uint32_t g_hb_imu;
extern volatile uint32_t g_hb_batt;
extern volatile uint32_t g_hb_tlm;
extern volatile uint32_t g_hb_led;
extern volatile uint32_t g_hb_mon;

/* 1 = standby low-power task rates active (disarmed > 500 ms). */
extern volatile uint32_t g_lp_mode;

/* Creates all tasks and starts the scheduler. Does not return. */
void app_tasks_start(void);

#endif /* APP_TASKS_H */
