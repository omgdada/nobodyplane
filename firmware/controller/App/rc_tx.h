#ifndef RC_TX_H
#define RC_TX_H

/* Apply a new RF diagnostic mode. Safe to call before the scheduler or from
 * rc_tx_task (it performs nRF SPI accesses). */
void rc_tx_apply_mode(int mode);

/* 1 kHz task: every 10 ms sends one RC frame (UART first, then nRF).
 * Also handles the M1/M2/M3 RF diagnostic modes. */
void rc_tx_task(void *arg);

#endif /* RC_TX_H */
