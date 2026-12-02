#ifndef MAIN_H
#define MAIN_H

#include <stdint.h>

/* State that stays in Core/main.c and is shared with App/cli.c,
 * App/app_tasks.c and Core/status.c. */

extern const uint8_t kConn[5];       /* M1..M4 -> P3..P6 */
extern uint32_t s_stop_at[5];        /* CLI "m x duty sec" stop times */

extern volatile uint32_t g_led_red_en;   /* event-red LED master switch */

/* Diagnostics filled by main() during init and printed by the CLI. */
extern volatile uint32_t g_imu_err;
extern volatile uint32_t g_i2c_count;
extern volatile uint8_t  g_i2c_found[8];
extern volatile uint32_t g_i2c_c89, g_i2c_c67, g_i2c_c45;
extern volatile uint8_t  g_i2c_f89[4], g_i2c_f67[4], g_i2c_f45[4];

#endif /* MAIN_H */
