/* 机体板引脚定义 —— 来自 data/Flying.pdf 的 Flyer_MCU 页
 *
 * 注意：PB3 / PB4 默认是 JTAG 脚，本工程只用 SWD（PA13/PA14），
 *       PB3 被 UART1_RX 占用，所以启动时要关掉 JTAG（见 main.c 的 gpio_swj()）。
 */
#ifndef BOARD_H
#define BOARD_H

#include "stm32f4xx.h"

/* ---------------- 电机（有刷，低边 MOS 开关，20kHz PWM） */
#define M1_PORT     GPIOB
#define M1_PIN      7    /* TIM4_CH2 */
#define M1_AF       2

#define M2_PORT     GPIOB
#define M2_PIN      6    /* TIM4_CH1 */
#define M2_AF       2

#define M3_PORT     GPIOB
#define M3_PIN      10   /* TIM2_CH3 */
#define M3_AF       1

#define M4_PORT     GPIOA
#define M4_PIN      5    /* TIM2_CH1 */
#define M4_AF       1

/* ---------------- 与 nRF51822 的桥接串口（USART2） */
#define NRF_TX_PORT GPIOA      /* STM32 -> nRF（nRF 侧叫 NRF_RX） */
#define NRF_TX_PIN  2
#define NRF_RX_PORT GPIOA
#define NRF_RX_PIN  3
#define NRF_FC_PORT GPIOA      /* 流控，先当输入用 */
#define NRF_FC_PIN  0

/* ---------------- 调试串口（USART1，从 P1 排针引出） */
#define LOG_TX_PORT GPIOA      /* PA15 = U1_TX，P1 第 5 脚 */
#define LOG_TX_PIN  15
#define LOG_RX_PORT GPIOB      /* PB3  = U1_RX，P1 第 6 脚 */
#define LOG_RX_PIN  3
#define LOG_BAUD    115200u

/* ---------------- 传感器（I2C1） */
#define IMU_SCL_PORT GPIOB
#define IMU_SCL_PIN  8
#define IMU_SDA_PORT GPIOB
#define IMU_SDA_PIN  9
#define IMU_INT_PORT GPIOA
#define IMU_INT_PIN  4     /* MPU9250 INT */

/* 外接 GY-9250 模块时用 PB4/PB5（P1 第 3、4 脚），见 Makefile 的 IMU_SOFT=1 */
#define SOFT_I2C_SCL_PIN 5
#define SOFT_I2C_SDA_PIN 4

/* ---------------- 指示灯（5 颗） */
#define LED_B_PORT  GPIOB      /* 状态灯 DS2（红），实测 PB12 正确（原理图文字层有歧义） */
#define LED_B_PIN   12
#define LED_GL_PORT GPIOA      /* 左绿 */
#define LED_GL_PIN  6
#define LED_RL_PORT GPIOA      /* 左红 */
#define LED_RL_PIN  7
#define LED_GR_PORT GPIOC      /* 右绿（PC13 在 VBAT 域，只适合点灯） */
#define LED_GR_PIN  13
#define LED_RR_PORT GPIOC      /* 右红 */
#define LED_RR_PIN  14

/* ---------------- USB（后续做虚拟串口/调试用） */
#define USB_DM_PIN  11
#define USB_DP_PIN  12

#endif /* BOARD_H */
