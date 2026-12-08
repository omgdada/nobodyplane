#include "stm32f4xx.h"
#include "board.h"
#include "clock.h"
#include "uart.h"
#include "led.h"
#include "imu.h"
#include "motor.h"
#include "rc_rx.h"
#include "fc.h"
#include "batt.h"
#include "tlm.h"
#include "main.h"
#include "app_tasks.h"
#include "status.h"
#include "cli.h"
#include "cfg.h"
#include "bb.h"

#include "FreeRTOS.h"
#include "task.h"

#include <math.h>

#ifndef USE_USB
#define USE_USB 0
#endif

/* ================= FreeRTOS tasks ================= */

static TaskHandle_t s_ctl_task = NULL;

volatile uint32_t g_hb_ctl  = 0;
volatile uint32_t g_hb_rc   = 0;
volatile uint32_t g_hb_imu  = 0;
volatile uint32_t g_hb_batt = 0;
volatile uint32_t g_hb_tlm  = 0;
volatile uint32_t g_hb_led  = 0;
volatile uint32_t g_hb_mon  = 0;

/* TIM3 1 kHz: 96 MHz / 96 = 1 MHz, / 1000 = 1 kHz.
 * (The F411 has no TIM6/TIM7; TIM3 is free — TIM2/TIM4 drive the motors.) */
static void tim3_start(void)
{
    RCC->APB1ENR |= RCC_APB1ENR_TIM3EN;
    TIM3->PSC = (uint16_t)((clock_get_hz() / 1000000u) - 1u);
    TIM3->ARR = 1000u - 1u;
    TIM3->DIER = TIM_DIER_UIE;
    TIM3->EGR = TIM_EGR_UG;
    TIM3->SR = 0;
    NVIC_SetPriority(TIM3_IRQn, configLIBRARY_MAX_SYSCALL_INTERRUPT_PRIORITY);
    NVIC_EnableIRQ(TIM3_IRQn);
    TIM3->CR1 = TIM_CR1_CEN;
}

/* Standby low power (see docs/superpowers/specs/2026-12-04-drone-standby-power-design.md):
 * while disarmed the control loop only has to keep the motors off and watch
 * the arm request, so TIM3 drops to 100 Hz. Arming restores 1 kHz within
 * one 100 Hz tick (<= 10 ms) — fc_arm() has already cleared the PID state,
 * so nothing control-related happens in that window. */
#ifndef USE_STANDBY_LOW_POWER
#define USE_STANDBY_LOW_POWER 1
#endif

volatile uint32_t g_lp_mode = 0;   /* 1 = low-power task rates active (SWD) */

static int low_power_active(void)
{
#if USE_STANDBY_LOW_POWER
    return (int)g_lp_mode;
#else
    return 0;
#endif
}

static void tim3_set_rate(uint32_t hz)
{
    if (hz < 1u) {
        hz = 1u;
    }
    TIM3->CR1 &= ~TIM_CR1_CEN;
    TIM3->ARR = (uint32_t)(1000000u / hz) - 1u;
    TIM3->EGR = TIM_EGR_UG;
    TIM3->SR = 0;
    TIM3->CR1 |= TIM_CR1_CEN;
}

void TIM3_IRQHandler(void)
{
    TIM3->SR = ~TIM_SR_UIF;
    BaseType_t woken = pdFALSE;
    vTaskNotifyGiveFromISR(s_ctl_task, &woken);
    portYIELD_FROM_ISR(woken);
}

/* Priority 7: 1 kHz control. The IMU runs in its own 100 Hz task (prio 5),
 * so this task never blocks on the bit-banged I2C. */
static void control_task(void *arg)
{
    (void)arg;
    tim3_start();

#if USE_STANDBY_LOW_POWER
    uint32_t lp_since = 0;
    int      lp_armed_prev = -1;
#endif
    static uint32_t s_bb_armed = 0;

    for (;;) {
        ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
        uint32_t now = millis();

#if USE_STANDBY_LOW_POWER
        /* State edge: arm -> full rate immediately; disarm -> wait 500 ms
         * so a quick disarm/arm cycle does not thrash the timer. */
        {
            int armed = (g_fc_state != 0);
            if (armed != lp_armed_prev) {
                lp_armed_prev = armed;
                lp_since = now;
                if (armed && g_lp_mode) {
                    g_lp_mode = 0;
                    tim3_set_rate(1000u);
                }
            } else if (!armed && !g_lp_mode
                       && (uint32_t)(now - lp_since) >= 500u) {
                g_lp_mode = 1;
                tim3_set_rate(100u);
            }
        }
#endif

        motor_tick(now);
        for (int i = 1; i <= 4; i++) {
            if (s_stop_at[i] != 0 && (int32_t)(now - s_stop_at[i]) >= 0) {
                s_stop_at[i] = 0;
                motor_set(i, 0);
                log_printf("M%d (P%d) auto stop\r\n", i, kConn[i]);
            }
        }

        fc_step();

        {
            int bb_armed = (g_fc_state != 0);
            if (bb_armed && !s_bb_armed) {
                bb_arm(now);
            }
            if (s_bb_armed) {
                /* 上锁/翻转/失控的那一拍也记一条，带上故障标志 */
                bb_tick(now);
            }
            if (!bb_armed && s_bb_armed) {
                bb_stop(now);
            }
            s_bb_armed = (uint32_t)bb_armed;
        }

        g_hb_ctl++;
    }
}

/* Priority 5: 100 Hz IMU. The software I2C may be stretched by the 1 kHz
 * control task; I2C tolerates that (the MPU6050 has no SCL timeout). */
static void sensor_task(void *arg)
{
    (void)arg;
    TickType_t last = xTaskGetTickCount();

    for (;;) {
        imu_update(0.01f);
        g_hb_imu++;

        if (!imu_present()) {
            /* 拔线/数据全 0：降到 1 Hz，先睡再重试 imu_init()，
             * 插回后自动恢复正常频率（见待机低功耗设计 §3.3）。 */
            vTaskDelayUntil(&last, pdMS_TO_TICKS(1000));
            int r = imu_init();
            g_imu_err = (r < 0) ? (uint32_t)(-r) : 0u;
            continue;
        }

        vTaskDelayUntil(&last, pdMS_TO_TICKS(low_power_active() ? 100 : 10));
    }
}

/* Priority 6: UART1 = RC frames + CLI, 1 kHz poll. */
static void rc_task(void *arg)
{
    (void)arg;
    for (;;) {
        uint32_t now = millis();
        char ch;

        while (uart_try_read(&ch)) {
            if (rc_rx_byte((uint8_t)ch)) {
                continue;
            }
            cli_feed((uint8_t)ch);
        }
        cli_tick(now);

        rc_rx_tick(now);
        g_hb_rc++;
        vTaskDelay(low_power_active() ? 10 : 1);
    }
}

/* Priority 4: USART2 battery frames, 1 kHz drain. */
static void battery_task(void *arg)
{
    (void)arg;
    for (;;) {
        batt_tick(millis());
#if USE_USB
        usb_poll();
#endif
        g_hb_batt++;
        vTaskDelay(low_power_active() ? 10 : 1);
    }
}

/* Priority 3: 20 Hz telemetry + 5 Hz debug prints. */
static void telemetry_task(void *arg)
{
    (void)arg;
    TickType_t last = xTaskGetTickCount();
    uint32_t t_status = 0;
    uint32_t t_imu_print = 0;

    for (;;) {
        uint32_t now = millis();

        if ((now - t_imu_print) >= 200) {
            t_imu_print = now;
            const Imu *im = imu_get();
            if (!im->ok) {
                log_printf("IMU NO_IMU (addr=0x%02X)\r\n", im->addr);
            } else {
                long ax = (long)(im->ax * 1000.0f);
                long ay = (long)(im->ay * 1000.0f);
                long az = (long)(im->az * 1000.0f);
                long mag = (long)(sqrtf(im->ax * im->ax + im->ay * im->ay
                                        + im->az * im->az) * 1000.0f);
                const char *st = (mag > 700 && mag < 1300) ? "OK" : "ACC_BAD";
                log_printf("IMU ROLL=%+5ld PITCH=%+5ld | GX=%+5ld GY=%+5ld GZ=%+5ld"
                           " | AX=%+6ld AY=%+6ld AZ=%+6ld |a|=%5ld T=%4ld ST=%s\r\n",
                           (long)(im->roll * 10.0f), (long)(im->pitch * 10.0f),
                           (long)(im->gx * 10.0f), (long)(im->gy * 10.0f),
                           (long)(im->gz * 10.0f),
                           ax, ay, az, mag,
                           (long)(im->temp * 10.0f), st);
            }
        }

        if ((now - t_status) >= 5000) {
            t_status = now;
            print_status();
            batt_print();
        }

        gcs_tick(now);
        tlm_tick(now);
        g_hb_tlm++;
        vTaskDelayUntil(&last, pdMS_TO_TICKS(low_power_active() ? 500 : 20));
    }
}

/* Priority 2: LEDs / selftest, 10 Hz. */
static void led_task(void *arg)
{
    (void)arg;
    for (;;) {
        uint32_t now = millis();
        status_tick(now);
        g_hb_led++;
        vTaskDelay(10);
    }
}

/* Priority 1: heartbeat monitor. Only kicks the IWDG if every task is alive. */
static void monitor_task(void *arg)
{
    (void)arg;
    uint32_t last[6] = {0, 0, 0, 0, 0, 0};

    for (;;) {
        vTaskDelay(1000);
        uint32_t cur[6] = {g_hb_ctl, g_hb_rc, g_hb_imu,
                           g_hb_batt, g_hb_tlm, g_hb_led};
        int ok = 1;
        for (int i = 0; i < 6; i++) {
            if (cur[i] == last[i]) {
                ok = 0;
            }
            last[i] = cur[i];
        }
        if (ok) {
            wdg_kick();
        }

        /* 1 Hz 刷新飞行前自检（SWD / CLI 读取）。 */
        fc_preflight();

        /* Flash save request: only while disarmed. The sector erase
         * stalls the MCU for ~250 ms, so never do this with motors live. */
        if (g_cfg_save_req) {
            g_cfg_save_req = 0;
            if (g_fc_state == 0) {
                int r = cfg_save();
                log_printf("cfg: save %s (%d)\r\n", r == 0 ? "ok" : "fail", r);
            } else {
                log_printf("cfg: disarm before save\r\n");
            }
        }

        g_hb_mon++;
    }
}

void vApplicationStackOverflowHook(TaskHandle_t xTask, char *pcTaskName)
{
    (void)xTask;
    (void)pcTaskName;
    taskDISABLE_INTERRUPTS();
    for (;;) {
    }
}

void vApplicationMallocFailedHook(void)
{
    taskDISABLE_INTERRUPTS();
    for (;;) {
    }
}

/* Standby power: sleep between ticks/interrupts. SysTick (1 kHz), UART RX and
 * TIM3 still wake the core immediately, so no control latency is added. */
void vApplicationIdleHook(void)
{
    __WFI();
}

void app_tasks_start(void)
{
    xTaskCreate(control_task,   "ctl",  512, NULL, 7, &s_ctl_task);
    xTaskCreate(rc_task,        "rc",   512, NULL, 6, NULL);
    xTaskCreate(sensor_task,    "imu",  384, NULL, 5, NULL);
    xTaskCreate(battery_task,   "batt", 384, NULL, 4, NULL);
    xTaskCreate(telemetry_task, "tlm",  384, NULL, 3, NULL);
    xTaskCreate(led_task,       "led",  256, NULL, 2, NULL);
    xTaskCreate(monitor_task,   "mon",  256, NULL, 1, NULL);

    log_printf("tasks: ctl=1kHz rc=1kHz imu=100Hz batt=1kHz tlm=20Hz led=10Hz mon=1Hz\r\n");
    log_printf("heap free: %lu bytes\r\n", (unsigned long)xPortGetFreeHeapSize());

    vTaskStartScheduler();

    for (;;) {
    }
}
