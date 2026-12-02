#include "led.h"
#include "app_state.h"
#include "board.h"
#include "clock.h"
#include "stick.h"
#include "tlm.h"

#include "FreeRTOS.h"
#include "task.h"

void led_task(void *arg)
{
    (void)arg;

    TickType_t last = xTaskGetTickCount();

    for (;;) {
        uint32_t now = millis();

        /* ---- 手柄端灯语 ----
         *
         * 软件能控制的是 DS2（PB7）和 DS3（PB3）；DS1 是硬件充电指示。
         *
         *   DS2：未解锁 1 Hz 慢闪 / 已解锁 常亮
         *   DS3：故障提示，按优先级只显示最严重的一个
         *        3 短闪/2s = 飞机失控（TLM 的 state==4）
         *        2 短闪/2s = 飞机低电（TLM health bit2）
         *        1 短闪/2s = 手柄低电（<3.5 V）
         *   蜂鸣器：飞机失控时每 2 秒短鸣一次
         *
         * 低电阈值 3.5 V；若读数 <2.0 V（SW1 在 BAT_CHG 档，采到充电节点）不提示。 */
        uint32_t mv = stick_battery_mv();
        if (g_batt_mv_sim) {
            mv = g_batt_mv_sim;
        }

        int h_low  = (mv > 2000u) && (mv < 3500u);
        int d_lost = (g_drone_valid && g_drone_state == 4);
        int d_low  = (g_drone_valid && (g_drone_health & 0x04u));

        int bursts = 0;
        if (d_lost)      bursts = 3;
        else if (d_low)  bursts = 2;
        else if (h_low)  bursts = 1;

        /* 每 2 秒一组：亮 100ms / 灭 100ms，闪 bursts 次 */
        int on3 = 0;
        if (bursts > 0) {
            uint32_t ph = now % 2000u;
            int idx = (int)(ph / 100u);
            if (idx < bursts * 2 && (idx % 2) == 0) {
                on3 = 1;
            }
        }

        /* DS2：解锁常亮，否则 1Hz 慢闪 */
        int on2 = g_armed_latch ? 1 : (int)(((now / 500u) & 1u) == 0u);
        if (on2) {
            DS2_PORT->BRR = (1u << DS2_PIN);
        } else {
            DS2_PORT->BSRR = (1u << DS2_PIN);
        }

        /* DS3：故障提示 */
        if (on3) {
            DS3_PORT->BRR = (1u << DS3_PIN);
        } else {
            DS3_PORT->BSRR = (1u << DS3_PIN);
        }

        /* 蜂鸣器：只在"飞机失控"时响，每 2 秒 100ms */
        int beep = d_lost && ((now % 2000u) < 100u);
        if (beep) {
            BEEP_PORT->BSRR = (1u << BEEP_PIN);   /* 高 = 响 */
        } else {
            BEEP_PORT->BRR = (1u << BEEP_PIN);
        }

        g_hb_led++;
        vTaskDelayUntil(&last, pdMS_TO_TICKS(20));
    }
}
