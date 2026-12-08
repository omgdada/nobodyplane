#ifndef CFG_H
#define CFG_H

#include <stdint.h>

/* Persistent flight-controller settings (trim / idle / PID / protection).
 *
 * Stored in flash sector 3 (0x0800C000, 16 KB). The firmware must stay
 * below 0x0800C000 (currently ~34 KB, so there is ~14 KB headroom).
 *
 * g_cfg_save_req is polled by the 1 Hz monitor task; the flash erase
 * blocks the whole MCU for ~250 ms, so save only while disarmed.
 */

extern volatile uint32_t g_cfg_save_req;
extern volatile uint32_t g_cfg_save_ok;
extern volatile uint32_t g_cfg_save_err;
extern volatile int32_t  g_cfg_last_err;  /* 0=ok, -1=unlock, -2=erase, -3=program, -4=verify, -5=overlap cfg */
extern volatile uint32_t g_cfg_loaded;   /* 1 = boot restored a saved config */

int cfg_load(void);
int cfg_save(void);

#endif /* CFG_H */
