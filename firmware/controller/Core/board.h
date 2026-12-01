/* 手柄板引脚定义 —— 全部来自原理图 data/Ctrl.pdf 的 MCU 页 */
#ifndef BOARD_H
#define BOARD_H

#include "stm32f1xx.h"

/* ---- 摇杆（ADC1 扫描顺序固定，见 adc.c） */
#define ADC_CH_BAT      0   /* PA0 电池分压（49.9K/49.9K，测到的是一半电压） */
#define ADC_CH_ROLL     1   /* PA1 */
#define ADC_CH_PITCH    2   /* PA2 */
#define ADC_CH_YAW      8   /* PB0 */
#define ADC_CH_THRUST   9   /* PB1 */
#define ADC_CH_COUNT    5

/* ---- 按键（低有效，内部上拉） */
#define KEY_L_PORT      GPIOB
#define KEY_L_PIN       11
#define KEY_R_PORT      GPIOC
#define KEY_R_PIN       15   /* PC15（32k 晶振脚，LSE 不开就可以当 GPIO） */

#define KEY_STICK1_PORT GPIOB
#define KEY_STICK1_PIN  10
#define KEY_STICK2_PORT GPIOA
#define KEY_STICK2_PIN  8

/* ---- 指示灯 */
/* 指示灯（按原理图**灯位号**命名，网络名是 LED0/LED1，别混）：
 *   DS2 = 网络 LED0 → R19 → PB7   ← 固件可控
 *   DS3 = 网络 LED1 → R20 → PB3   ← 固件可控（PB3 默认是 JTDO，要先关 JTAG）
 *   DS1 = 挂在 ADC_BAT 节点上，由 SW1 选择 → 硬件指示（充电/电池），固件管不了
 */
#define DS2_PORT        GPIOB
#define DS2_PIN         7
#define DS3_PORT        GPIOB
#define DS3_PIN         3    /* PB3 默认是 JTDO，需要关掉 JTAG（见 gpio_init） */

/* ---- 蜂鸣器（S8050 三极管驱动） */
#define BEEP_PORT       GPIOC
#define BEEP_PIN        14

/* ---- OLED 0.96" 128x64，4 线 SPI，接在 SPI2 上 */
#define OLED_DC_PORT    GPIOB
#define OLED_DC_PIN     12
#define OLED_RST_PORT   GPIOB
#define OLED_RST_PIN    14
/* SCK = PB13, MOSI = PB15，硬件 SPI2 */

/* ---- nRF24L01（第 2 步才用） */
#define NRF_CE_PORT     GPIOA
#define NRF_CE_PIN      3
#define NRF_CSN_PORT    GPIOA
#define NRF_CSN_PIN     4
/* SCK=PA5 MISO=PA6 MOSI=PA7 IRQ=PC13，SPI1 */

/* ---- 调试串口 USART1: PA9 TX / PA10 RX，115200 */
#define LOG_BAUD        115200u

#endif /* BOARD_H */
