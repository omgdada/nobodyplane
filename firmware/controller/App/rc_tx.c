#include "rc_tx.h"
#include "app_state.h"
#include "board.h"
#include "clock.h"
#include "nrf24.h"
#include "rc.h"
#include "stick.h"
#include "uart.h"

#include "FreeRTOS.h"
#include "task.h"

/* 10 ms = 100 Hz. 999 keeps the arithmetic in the uint32_t timebase. */
#define RC_PERIOD_MS 10u

void rc_tx_apply_mode(int mode)
{
    nrf_standby();
    if (mode != 2) {
        nrf_flush_tx();          /* clear frames piled up by M2 */
    }
    g_nrf_config = nrf_read_reg(0x00);

    log_printf("\r\n[RF MODE %d] %s\r\n", mode,
               (mode == 0) ? "normal 100Hz TX" :
               (mode == 1) ? "CE 1Hz square (find pin 1)" :
               (mode == 2) ? "continuous max TX (measure VDD_PA)" :
                             "RX test (count received packets)");
    log_printf("             CONFIG=0x%02X RF_SETUP=0x%02X STATUS=0x%02X OBSERVE=0x%02X\r\n",
               nrf_read_reg(0x00), nrf_read_reg(0x06),
               nrf_read_reg(0x07), nrf_read_reg(0x08));
}

void rc_tx_task(void *arg)
{
    (void)arg;

    TickType_t last = xTaskGetTickCount();
    uint32_t last_tx = 0;
    uint8_t  seq = 0;
    int      applied = g_rf_mode;
    int      rx_inited = 0;

    for (;;) {
        uint32_t now = millis();

        /* A debugger (or test code) can change g_rf_mode directly. Apply it
         * here, in the only task that touches the nRF24 SPI bus. */
        if (g_rf_mode != applied) {
            applied = g_rf_mode;
            rx_inited = 0;
            rc_tx_apply_mode(applied);
        }

        switch (g_rf_mode) {
        case 1:
            /* CE = 1 Hz square: 500 ms high / 500 ms low */
            nrf_ce(((now / 500u) & 1u) == 0u);
            break;

        case 2: {
            /* Continuous max TX: one fixed frame per 1 ms tick. */
            uint8_t frame[RC_LEN];
            rc_build(frame, seq++, 1500, 0, 0, 0, 0, 0);
            uart_write_buf(frame, RC_LEN);
            nrf_send(frame, RC_LEN);
            break;
        }

        case 3:
            if (!rx_inited) {
                nrf_rx_mode();
                g_nrf_config = nrf_read_reg(0x00);
                rx_inited = 1;
            }
            nrf_rx_poll();
            break;

        default:
            if ((uint32_t)(now - last_tx) >= RC_PERIOD_MS) {
                uint8_t frame[RC_LEN];
                uint8_t flags = 0;

                last_tx = now;

                if (g_armed_latch) {
                    flags |= F_ARM;
                }
                if (g_estop) {
                    flags |= F_ESTOP;
                    g_armed_latch = 0;   /* E-stop also latches the handset off */
                }

                /* Throttle uses the absolute stick travel: 0..1000 -> 1000..2000. */
                uint16_t thr = (uint16_t)(1000 + stick_throttle_permille());
                if (thr < 1000u) thr = 1000u;
                if (thr > 2000u) thr = 2000u;

                rc_build(frame, seq++, thr,
                         stick_get(ST_YAW)->value,
                         stick_get(ST_PITCH)->value,
                         stick_get(ST_ROLL)->value,
                         flags,
                         (uint8_t)(stick_battery_mv() / 100u));

                /* Wired link first: it is the control path. The nRF24 can
                 * block up to ~2 ms waiting for TX_DS and must not delay it. */
                uart_write_buf(frame, RC_LEN);
                nrf_send(frame, RC_LEN);
            }
            break;
        }

        g_hb_rc++;
        vTaskDelayUntil(&last, 1);
    }
}
