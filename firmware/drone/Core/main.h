#ifndef MAIN_H
#define MAIN_H

#include <stdint.h>

/* Shared state that lives in main.c and is used by the task layer
 * (App/app_tasks.c). Keeping the declarations here gives main.c a
 * proper header without moving the CLI/selftest state out of it. */

extern const uint8_t kConn[5];       /* M1..M4 -> P3..P6 */
extern uint32_t s_stop_at[5];        /* CLI "m x duty sec" stop times */

extern char     s_line[40];          /* CLI line buffer */
extern int      s_len;
extern uint32_t s_last_rx;

extern volatile uint32_t g_uart_rx_bytes;

/* Functions implemented in main.c, called from App/app_tasks.c. */
void handle_line(char *line);
void print_status(void);
void gcs_tick(uint32_t now);
void selftest_tick(uint32_t now);
void led_status_tick(uint32_t now);

#endif /* MAIN_H */
