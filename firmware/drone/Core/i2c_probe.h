#ifndef I2C_PROBE_H
#define I2C_PROBE_H

#include <stdint.h>

/* Standalone GPIO bit-bang probe used to check whether SCL/SDA are swapped.
 * It does not use the hardware I2C peripheral.
 *
 * Results (read over SWD):
 *   g_probe[0]  idle level with internal pull-ups: (SCL << 8) | SDA
 *   g_probe[1]  idle level with pull-ups off
 *   g_probe[2..5]   NACK bits, orientation 0 (scl, sda as given)
 *   g_probe[6..9]   NACK bits, orientation 1 (scl/sda swapped)
 *   0 = ACK (device present), 1 = NACK
 */
extern volatile uint32_t g_probe[16];
extern volatile uint32_t g_probe_done;

/* scl_pin / sda_pin are PB numbers (e.g. 8 and 9). */
void i2c_probe_matrix(int scl_pin, int sda_pin);

#endif /* I2C_PROBE_H */
