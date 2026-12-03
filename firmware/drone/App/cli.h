#ifndef CLI_H
#define CLI_H

#include <stdint.h>

/* Feed one non-RC UART byte; flush a partial line after 1 s. */
void cli_feed(uint8_t ch);
void cli_tick(uint32_t now);

/* Telemetry/debug helpers used by the task layer. */
void print_status(void);
void gcs_tick(uint32_t now);

#endif /* CLI_H */
