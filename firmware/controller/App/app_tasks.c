#include "app_tasks.h"
#include "app_state.h"
#include "board.h"
#include "clock.h"
#include "keys.h"
#include "led.h"
#include "rc_tx.h"
#include "stick.h"
#include "tlm.h"
#include "ui.h"
#include "uart.h"
#include "wdg.h"

#include "FreeRTOS.h"
#include "task.h"

/* Task handles are kept for the 1 Hz stack high-water report. */
static TaskHandle_t s_task_input;
static TaskHandle_t s_task_rc;
static TaskHandle_t s_task_tlm;
static TaskHandle_t s_task_ui;
static TaskHandle_t s_task_led;
static TaskHandle_t s_task_mon;
static TaskHandle_t s_task_log;

/* ---------------------------------------------------------------- input */

/* 100 Hz: sticks + keys + arm/page logic. Highest priority so the control
 * inputs stay fresh even if the nRF24 send blocks for a couple of ms. */
static void input_task(void *arg)
{
    (void)arg;

    TickType_t last = xTaskGetTickCount();

    int      r_prev = 0;
    int      r_long_fired = 0;
    int      r_l_seen = 0;
    uint32_t r_press_ms = 0;
    uint32_t page_last_ms = 0;

    int      combo_active = 0;
    int      combo_latched = 0;
    uint32_t combo_start_ms = 0;

    for (;;) {
        uint32_t now = millis();

        stick_update();
        keys_update();

        /* KEY_R long-press 800 ms = next OLED page.
         * Short press does nothing; if L was pressed during R, treat it as
         * the arm combo and do not switch pages. */
        {
            int r_down = keys_down(KEY_R);

            if (r_down && !r_prev) {
                r_press_ms = now;
                r_long_fired = 0;
                r_l_seen = keys_down(KEY_L);
                g_key_r_clicks++;
            }

            if (r_down) {
                if (keys_down(KEY_L)) {
                    r_l_seen = 1;
                }
                if (!r_long_fired && !r_l_seen
                    && (uint32_t)(now - r_press_ms) >= 800u
                    && (page_last_ms == 0
                        || (uint32_t)(now - page_last_ms) >= 500u)) {
                    g_key_r_longs++;
                    g_page_switches++;
                    page_last_ms = now;
                    r_long_fired = 1;
                    g_page++;
                    if (g_page >= UI_PAGE_COUNT) {
                        g_page = 0;
                    }
                }
            }

            r_prev = r_down;
        }

        /* KEY_L + KEY_R held 3 s: toggle the arm latch. */
        {
            int combo = keys_down(KEY_L) && keys_down(KEY_R);

            if (combo) {
                if (!combo_active) {
                    combo_active = 1;
                    combo_latched = 0;
                    combo_start_ms = now;
                } else if (!combo_latched
                           && (uint32_t)(now - combo_start_ms) >= 3000u) {
                    g_armed_latch = !g_armed_latch;
                    if (g_armed_latch) {
                        wdg_start();   /* same idea as drone fc_arm() */
                    }
                    combo_latched = 1;
                }
            } else {
                combo_active = 0;
                combo_latched = 0;
            }
        }

        /* Left-stick press = E-stop: rc_tx_task adds F_ESTOP and clears arm. */
        g_estop = keys_down(KEY_STICK1);

        g_hb_input++;
        vTaskDelayUntil(&last, pdMS_TO_TICKS(10));
    }
}

/* ---------------------------------------------------------------- TLM */

/* 100 Hz: drain USART1 RX and parse drone telemetry. */
static void tlm_task(void *arg)
{
    (void)arg;

    TickType_t last = xTaskGetTickCount();

    for (;;) {
        tlm_tick(millis());
        g_hb_tlm++;
        vTaskDelayUntil(&last, pdMS_TO_TICKS(10));
    }
}

/* ---------------------------------------------------------------- log */

/* 2 Hz optional text log. Disabled by default (g_log_tx = 0) because text
 * and binary RC frames share USART1; the drone parser can resync, but there
 * is no reason to spend bandwidth during normal flight. */
static void log_task(void *arg)
{
    (void)arg;

    TickType_t last = xTaskGetTickCount();

    for (;;) {
        if (g_log_tx) {
            log_printf("R%+4d P%+4d Y%+4d T%+4d bat=%lumV key L%dR%dS%dS%d\r\n",
                       stick_get(ST_ROLL)->value, stick_get(ST_PITCH)->value,
                       stick_get(ST_YAW)->value, stick_get(ST_THR)->value,
                       (unsigned long)stick_battery_mv(),
                       keys_down(KEY_L), keys_down(KEY_R),
                       keys_down(KEY_STICK1), keys_down(KEY_STICK2));
        }
        g_hb_log++;
        vTaskDelayUntil(&last, pdMS_TO_TICKS(500));
    }
}

/* ---------------------------------------------------------------- mon */

/* 1 Hz: heartbeat monitor. It does not reset the MCU; it only logs a task
 * that stopped incrementing, which is enough to catch a deadlock/starvation
 * during bench debugging. */
static void mon_task(void *arg)
{
    (void)arg;

    TickType_t last = xTaskGetTickCount();

    uint32_t prev_input = g_hb_input;
    uint32_t prev_rc    = g_hb_rc;
    uint32_t prev_tlm   = g_hb_tlm;
    uint32_t prev_ui    = g_hb_ui;
    uint32_t prev_led   = g_hb_led;
    uint32_t prev_log   = g_hb_log;

    for (;;) {
        g_hb_mon++;

        /* Minimum free stack (words) since each task started. */
        g_stack_min[0] = uxTaskGetStackHighWaterMark(s_task_input);
        g_stack_min[1] = uxTaskGetStackHighWaterMark(s_task_rc);
        g_stack_min[2] = uxTaskGetStackHighWaterMark(s_task_tlm);
        g_stack_min[3] = uxTaskGetStackHighWaterMark(s_task_ui);
        g_stack_min[4] = uxTaskGetStackHighWaterMark(s_task_led);
        g_stack_min[5] = uxTaskGetStackHighWaterMark(s_task_mon);
        g_stack_min[6] = uxTaskGetStackHighWaterMark(s_task_log);

        int ok = 1;
        if (g_hb_input == prev_input) { ok = 0; log_printf("[MON] input stalled\r\n"); }
        if (g_hb_rc    == prev_rc)    { ok = 0; log_printf("[MON] rc stalled\r\n"); }
        if (g_hb_tlm   == prev_tlm)   { ok = 0; log_printf("[MON] tlm stalled\r\n"); }
        if (g_hb_ui    == prev_ui)    { ok = 0; log_printf("[MON] ui stalled\r\n"); }
        if (g_hb_led   == prev_led)   { ok = 0; log_printf("[MON] led stalled\r\n"); }
        if (g_hb_log   == prev_log)   { ok = 0; log_printf("[MON] log stalled\r\n"); }

        if (ok) {
            wdg_kick();
        }

        prev_input = g_hb_input;
        prev_rc    = g_hb_rc;
        prev_tlm   = g_hb_tlm;
        prev_ui    = g_hb_ui;
        prev_led   = g_hb_led;
        prev_log   = g_hb_log;

        vTaskDelayUntil(&last, pdMS_TO_TICKS(1000));
    }
}

/* ---------------------------------------------------------------- start */

static void fault_loop(void)
{
    /* DS3 is active low. Leave it on so the failure is visible without a
     * console. */
    DS3_PORT->BRR = (1u << DS3_PIN);
    taskDISABLE_INTERRUPTS();
    for (;;) {
    }
}

void app_tasks_start(void)
{
    BaseType_t ok = pdTRUE;

    if (xTaskCreate(input_task, "in",  192, NULL, 7, &s_task_input) != pdPASS) ok = pdFALSE;
    if (xTaskCreate(rc_tx_task, "rc",  192, NULL, 6, &s_task_rc) != pdPASS) ok = pdFALSE;
    if (xTaskCreate(tlm_task,   "tlm", 128, NULL, 5, &s_task_tlm) != pdPASS) ok = pdFALSE;
    if (xTaskCreate(ui_task,    "ui",  256, NULL, 4, &s_task_ui) != pdPASS) ok = pdFALSE;
    if (xTaskCreate(led_task,   "led", 128, NULL, 3, &s_task_led) != pdPASS) ok = pdFALSE;
    if (xTaskCreate(mon_task,   "mon", 256, NULL, 2, &s_task_mon) != pdPASS) ok = pdFALSE;
    if (xTaskCreate(log_task,   "log", 256, NULL, 1, &s_task_log) != pdPASS) ok = pdFALSE;

    if (ok != pdTRUE) {
        fault_loop();
    }

    log_printf("tasks: in=100Hz rc=1kHz tlm=100Hz ui=10Hz led=50Hz mon=1Hz log=2Hz\r\n");
    log_printf("heap free: %lu bytes\r\n", (unsigned long)xPortGetFreeHeapSize());

    vTaskStartScheduler();

    /* Only reached if the heap is too small for the idle task. */
    fault_loop();
}

/* ---------------------------------------------------------------- hooks */

void vApplicationStackOverflowHook(TaskHandle_t xTask, char *pcTaskName)
{
    (void)xTask;
    (void)pcTaskName;
    fault_loop();
}

void vApplicationMallocFailedHook(void)
{
    fault_loop();
}
