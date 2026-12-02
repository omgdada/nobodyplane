#ifndef I2C_SOFT_H
#define I2C_SOFT_H

/* Software-I2C backend for the external GY-521 module (PB4/PB5).
 *
 * The public API is the shared i2c.h interface; i2c.c and i2c_soft.c are
 * two backends of the same functions. This header exists so every module
 * has a matching .c/.h pair and to document which backend is which.
 */
#include "i2c.h"

#endif /* I2C_SOFT_H */
