/* 机体固件 v0.3 —— 纯手动电机调试
 *
 * 上电后四路全停，不会自动转。
 * 通过串口（P1-5=TX, P1-6=RX, 115200）手动控制。
 *
 *   m 3 50        M3 转 50%（一直转）
 *   m 3 50 5      M3 转 50%，5 秒后自动停
 *   m all 20 3    四路一起 20%，3 秒
 *   m 0           立即全停
 *   s             立即打印各路状态
 *   t             自检：1→2→3→4 各转 2 秒（20%）
 *   d             I2C 总线扫描
 *   ?             帮助
 *
 * 兜底：30 秒没有新命令自动全停（防止忘记）。
 * 注意：M2 通道硬件有问题（Q2/接插件），测的时候小心。
 */

#include "stm32f4xx.h"
#include "board.h"
#include "clock.h"
#include "uart.h"
#include "led.h"
#include "usb_cdc.h"
#include "imu.h"
#include "i2c.h"
#include "motor.h"
#include "rc_rx.h"
#include "fc.h"
#include "batt.h"
#include "tlm.h"

#include "main.h"
#include "app_tasks.h"
#include "status.h"
#include "cfg.h"
#include "bb.h"

#include <string.h>
#include <stdlib.h>
#include <math.h>

#ifndef USE_USB
#define USE_USB 0
#endif

/* ---------------- 调试锚点（SWD 可读） ---------------- */
volatile uint32_t g_stage = 0;
volatile uint32_t g_fault_pc = 0;

/* 事件红灯（D1 的红色灯珠，PA7）总开关：0 = 关掉，方便单独观察蓝灯心跳。
 * 串口命令 "red 0" / "red 1"；也可直接 SWD 写这个符号。 */
volatile uint32_t g_led_red_en = 1;

volatile uint32_t g_fault_lr = 0;
volatile uint32_t g_imu_err = 0;
volatile uint32_t g_i2c_count = 0;       /* 软件 I2C 扫描找到的器件数 */
volatile uint8_t  g_i2c_found[8];        /* 找到的器件地址 */
volatile uint32_t g_i2c_c89 = 0, g_i2c_c67 = 0, g_i2c_c45 = 0;
volatile uint8_t  g_i2c_f89[4], g_i2c_f67[4], g_i2c_f45[4];

void hard_fault_report(uint32_t *frame)
{
    g_fault_pc = frame[6];
    g_fault_lr = frame[5];
    g_stage = 0xDEADBEEF;

    /* 立刻把四路电机关掉。
     *
     * 为什么必须在这里做：PWM 是定时器硬件产生的，CPU 卡死时 TIM2/TIM4 会
     * 一直输出最后的占空比 —— 电机就会一直转（2026-11-27 M2 常通那次就是这个
     * 特性放大的，虽然是硬件短路，但软件也没兜底）。
     * 直接写寄存器，不调用 motor_stop_all()：fault 上下文里不能依赖任何软件状态。
     *
     * 0% 占空比 = CCR 0（PWM 是 PWM_HIGH 高有效，见 pwm.c）。 */
    TIM2->CCR1 = 0; TIM2->CCR2 = 0; TIM2->CCR3 = 0; TIM2->CCR4 = 0;
    TIM4->CCR1 = 0; TIM4->CCR2 = 0; TIM4->CCR3 = 0; TIM4->CCR4 = 0;

    /* 故意不喂狗：如果 IWDG 已经开着，2 秒后会复位整机，把所有外设恢复干净。 */
    for (;;) {
    }
}

void HardFault_Handler(void)
{
    __asm volatile(
        "tst lr, #4            \n"
        "ite eq                \n"
        "mrseq r0, msp         \n"
        "mrsne r0, psp         \n"
        "b hard_fault_report   \n");
}

/* ---------------- 常量 ---------------- */
const uint8_t kConn[5] = { 0, 3, 4, 5, 6 };   /* M1..M4 -> P3..P6 */

/* ---------------- 定时停止 ---------------- */
uint32_t s_stop_at[5] = { 0, 0, 0, 0, 0 };

/* ---------------- 输入缓冲 ---------------- */

/* ---------------- 工具 ---------------- */

int main(void)
{
    g_stage = 1;
    clock_init();
    /* 黑匣子导出时 pyocd 会暂停 CPU；冻结 IWDG，避免 2 s 复位丢数据。 */
    DBGMCU->APB1FZ |= DBGMCU_APB1_FZ_DBG_IWDG_STOP;
    g_stage = 2;
    uart_init();
    g_stage = 3;
    led_init();
    g_stage = 4;
    g_stage = 5;
    motor_init();
    fc_init();
    batt_init();
    tlm_init();
    cfg_load();          /* restore trim / idle / PID from flash, if valid */
    bb_init();           /* black box: header constants, count=0 */

#if CLK_MHZ >= 48
    /* USB CDC 默认关闭：飞行/台架都不需要它，而它一旦初始化，
     * 没插主机时可能产生中断风暴，把 1 kHz 主循环拖到几十 Hz
     * （2026-11-26 实测：开着 USB 时 g_fc_loops 只有 36/s，心跳灯都看不出闪）。
     * 需要 USB 虚拟串口时用 -DUSE_USB=1 编译。 */
#  if USE_USB
    usb_init();
#  endif
#endif

    log_printf("\r\n\r\n=== nobodyplane DRONE v0.3 (manual motor debug) ===\r\n");
    log_printf("core clock : %lu Hz\r\n", (unsigned long)clock_get_hz());
    log_printf("device id  : 0x%03lX\r\n", (unsigned long)(DBGMCU->IDCODE & 0xFFFu));
    log_printf("uart       : P1-5(TX) P1-6(RX) @115200\r\n");
    log_printf("batt       : nRF51 P0.04/AIN5 -> USART2 PA3 @115200 (type 0x03)\r\n\r\n");
    log_printf("ALL MOTORS OFF. commands:\r\n");
    log_printf("  m 3 50      M3 50%% hold\r\n");
    log_printf("  m 3 50 5    M3 50%% for 5 s\r\n");
    log_printf("  m all 20 3  all 20%% for 3 s\r\n");
    log_printf("  m 0 / s / t / d / ?\r\n\r\n");
    log_printf("NO PROPS!\r\n\r\n");

    /* 串口助手里看 IMU 的列说明（纯 ASCII，任何终端都能显示） */
    log_printf("IMU line format (5 Hz):\r\n");
    log_printf("  IMU ROLL=xx.x PITCH=xx.x | GX=xx.x GY=xx.x GZ=xx.x"
               " | AX=xxxx AY=xxxx AZ=xxxx |a|=xxxx T=xx.x ST=OK\r\n");
    log_printf("  ROLL/PITCH = deg x10,  G* = deg/s x10,  A* = g x1000,"
               "  |a| = g x1000 (rest ~1000)\r\n");
    log_printf("  ST=OK      -> accel trusted, angle corrected by gravity\r\n");
    log_printf("  ST=ACC_BAD -> |a| out of 0.7~1.3 g, angle is gyro-only and will drift\r\n");
    log_printf("  ST=NO_IMU  -> chip not detected\r\n\r\n");

    /* LED 状态灯：自检 + 用红灯闪 N 次报告上次复位原因 */
    status_init();

    g_stage = 6;

    /* 先用 GPIO 软件模拟 I2C 扫三组可能的引脚，绕开硬件 I2C：
     *   PB8/PB9（板载 IMU，代码默认）
     *   PB6/PB7（I2C1 的另一组复用脚）
     *   PB4/PB5（P1 外接模块）
     */
    {
        int n;

        n = i2c_bb_scan2(8, 9, (uint8_t *)g_i2c_f89, 4);
        g_i2c_c89 = (uint32_t)(n < 0 ? 0 : n);

        n = i2c_bb_scan2(6, 7, (uint8_t *)g_i2c_f67, 4);
        g_i2c_c67 = (uint32_t)(n < 0 ? 0 : n);

        n = i2c_bb_scan2(4, 5, (uint8_t *)g_i2c_f45, 4);
        g_i2c_c45 = (uint32_t)(n < 0 ? 0 : n);

        log_printf("i2c scan PB8/9=%lu PB6/7=%lu PB4/5=%lu\r\n",
                   (unsigned long)g_i2c_c89, (unsigned long)g_i2c_c67,
                   (unsigned long)g_i2c_c45);
        g_i2c_count = g_i2c_c89 + g_i2c_c67 + g_i2c_c45;
        for (int i = 0; i < (int)g_i2c_c89 && i < 4; i++) log_printf("  PB8/9: 0x%02X\r\n", g_i2c_f89[i]);
        for (int i = 0; i < (int)g_i2c_c67 && i < 4; i++) log_printf("  PB6/7: 0x%02X\r\n", g_i2c_f67[i]);
        for (int i = 0; i < (int)g_i2c_c45 && i < 4; i++) log_printf("  PB4/5: 0x%02X\r\n", g_i2c_f45[i]);
    }

    int imu_ret = imu_init();
    g_imu_err = (uint32_t)(imu_ret < 0 ? -imu_ret : 0);
    if (imu_ret == 0) {
        log_printf("imu: ok at 0x%02X\r\n", imu_get()->addr);
        /* 零偏校准：采样 300 次（约 0.6 秒），期间机体必须静止 */
        log_printf("imu: calibrating, keep the board still...\r\n");
        imu_calibrate(300);
        log_printf("imu: calibrated\r\n\r\n");
    } else {
        log_printf("imu: not found (err=%d)\r\n\r\n", imu_ret);
    }

    app_tasks_start();

    /* app_tasks_start() does not return. */
    for (;;) {
    }
}
