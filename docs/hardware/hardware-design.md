# 硬件详细设计说明书（HDDD）

> 项目：nobodyplane —— 自制 1S 有刷四轴 + 手柄
> 版本：v1.1　　日期：2026-11-24
>
> **本文档按三个电路域组织**，后文的简称即指这三块：
>
> | 电路域 | 简称 | 位置 | 主器件 |
> |---|---|---|---|
> | 机体主控板 | MCB | `data/Flying.pdf` 第 3 页 `Flyer_MCU` | U6 = STM32F411CE |
> | 机体射频部分 | RFB | `data/Flying.pdf` 第 1 页 `Flyer_2.4GBT` | U1 = nRF51822 |
> | 手柄人机板 | UIB | `data/Ctrl.pdf` 第 2 页 `MCU.SchDoc` | U5 = STM32F103C8T6 |

---

## 0. 文档说明与数据来源

### 0.1 数据来源与可信度分级

本文档的每一条引脚/网络结论都来自下列三个独立来源之一，并在文中标注：

| 标记 | 来源 | 可信度 |
|---|---|---|
| ① | **原理图网表解析**（`tools/netlist.py` 从 PDF 文本层抽出"网络→引脚"） | 高，机器提取无遗漏 |
| ② | **原理图渲染图**（`data/png/*.png`，4~20× 放大后人工读图） | 高，可看到走线 |
| ③ | **固件源码**（`firmware/*/Core/board.h` 等） | 高，反映实际使用 |

三方一致处直接给结论；不一致处单独标注并说明"以实测为准"。

### 0.2 已知的原理图与实物偏差（2026-11-24 实测）

| # | 位置 | 原理图 | 实物 | 处理 |
|---|---|---|---|---|
| B1 | 机体 Y2 晶振 | 8 MHz | **16 MHz**（丝印 16000） | 固件 `PLL_M=16, PLL_N=192` → 真实主频 **96 MHz** |
| B2 | 机体 R22（Q2 栅极下拉） | 10 kΩ | **100 Ω**（装错料） | 已更换为 10 kΩ |
| B3 | 手柄 R1（nRF24L01 IREF） | 22 kΩ | 33 kΩ | 已更换为 22 kΩ |
| B4 | 机体 DS2（`LED_B_L`） | PDF 文字层标在 PB13 | **PB12**（实测） | `board.h` 用 PB12 |
| B5 | 机体 U6 VCAP1（C16） | 104 (100 nF) | 数据手册要求 **2.2 µF** | 见 §5.3 Errata |

> B1 是本项目影响最大的一条：主频差 2 倍会导致 Flash 等待周期、USART BRR、SysTick 全部错。

---

## 1. 简介

### 1.1 目的

本文档描述 nobodyplane 四轴无人机的**硬件详细设计**：各板组成、电源分配、微控制器接口
（引脚定义、最小系统、通讯接口、外设、软件启动约定）、功能电路、接线关系，以及面向
安规/EMC/工艺/可制造性的设计约束。

**用途**：

1. 作为后续改板、重画 PCB、修硬件缺陷的唯一依据；
2. 作为固件开发的接口契约（引脚表就是 `board.h` 的来源）；
3. 作为验收测试的检查表。

### 1.2 范围

**包含**：手柄板（Ctrl）、机体主板（Flying MCU）、机体射频部分（Flying 2.4GBT）、
IMU 接口页、电源页的电路设计。

**不包含**：飞控算法（见 `docs/software/fc-framework.md`）、通信协议字节级定义
（见 `docs/software/protocol.md`）、射频修复方案（见 `docs/links/wireless-plan.md`）、调试日志
（见 `docs/log/debug-log.md`）。

**硬件状态**：两块板均为**既有第三方设计的成品 PCB**（Altium 工程
`PCB_Project_mihai_4zhou`，2024-07-03），本项目**不做改板**，只做修复与文档化。
所有"改进建议"均标注为待实施。

### 1.3 术语和缩写

| 缩写 | 全称 | 含义 |
|---|---|---|
| MCB | Main Control Board | 机体主控板（STM32F411CE） |
| RFB | Radio Frequency Board | 机体射频部分（nRF51822 + RFX2401C） |
| UIB | User Interface Board | 手柄人机板（STM32F103C8T6） |
| AP | Application Processor | 应用处理器：STM32F411（飞控）/ STM32F103（手柄） |
| BP | Bluetooth Processor | 射频处理器：nRF51822（兼做 2.4G 网桥） |
| RC | Radio Control | 遥控通道数据 |
| TLM | Telemetry | 遥测回传数据 |
| 怠速 / idle | 电机最小稳定转速对应的占空比 | 约 8%~15%（3.3 V 台架值）/ 需用 1S 电池重标 |
| NRST | 复位引脚 | STM32F411 的 7 脚；由 nRF51822 的 P0.03 驱动 |
| VCCNRF | 无线专用 3.3V | 单独一路 LDO，只供射频前端 |
| VEN_D | 数字供电使能 | nRF51822 的 P0.29 → LDO 的 EN 脚 |
| VCAP | 内核稳压器输出电容 | STM32F411 需 **2.2 µF**，板上装的是 100 nF |
| X 型混控 | Quad-X mixer | 对角电机同向、相邻反向 |

### 1.4 参考文档

| 文档 | 内容 |
|---|---|
| `data/Ctrl.pdf` | 手柄板原理图（3 页：2.4GPA / MCU / PCB） |
| `data/Flying.pdf` | 机体板原理图（5 页：2.4GBT / IMU / MCU / Power / PCB） |
| `docs/hardware/pdf-notes.md` | 两块板的硬件解读、实测偏差、能力边界 |
| `docs/hardware/schematic-review.md` | 原理图评审：3 个 🔴 硬伤 + 10 分钟实测清单 |
| `docs/log/debug-log.md` | 22 条调试记录，每个坑的"现象→排查→根因→修法" |
| `docs/software/protocol.md` | RC/TLM/UART 三层帧格式 |
| `docs/links/wireless-plan.md` | 手柄射频修复（换 U1 芯片 vs 外挂模块） |
| `docs/software/fc-framework.md` | 飞控框架、1 kHz 循环、PID 参数实测值 |
| `firmware/*/Core/board.h` | 固件实际使用的引脚表（=本文档 §5.4 / §6.4 / §9.4 的落地） |

---

## 2. 设计背景

### 2.1 系统说明

本系统是一个**自制小型 1S 有刷四轴飞行器**，由手柄和机体两部分组成：

```
┌──────────────── 手柄板 (UIB) ────────────────┐
│ 摇杆 ADC ─┐                                   │
│ 按键 GPIO ─┼─► 输入整形 ─► 协议打包 ─► nRF24L01+PA ─┐  2.4 GHz
│ 电池 ADC ─┘   (滤波/死区)   (16B)                │     │
│ OLED 显示 ◄──────────────────────────────┐      │     │
│ 蜂鸣器 / LED                            │      │     │
└─────────────────────────────────────────┼──────┼─────┘
                                          │      │
                                          │   ┌──▼─────────────────────┐
                                          │   │ 机体 (MCB + RFB)       │
                                          │   │  nRF51822 (RFB)        │
                                          │   │   RADIO 收包           │
                                          │   │   ↓ UART2             │
                                          │   │  STM32F411 (MCB)      │
                                          │   │   收帧/CRC → 状态机    │
                                          │   │   → 姿态 PID → X 混控  │
                                          │   │   → 4×PWM → 4 有刷电机 │
                                          │   │  MPU9250 (I2C)        │
                                          │   └────────────────────────┘
```

### 2.2 硬件功能说明

| 板 | 组成 | 功能 |
|---|---|---|
| **手柄 UIB** | STM32F103C8T6 + nRF24L01 + RFX2401C + OLED + 4×ADC + 按键 + 蜂鸣器 | 采集 4 轴摇杆与 4 个按键，打包 16 字节 RC 帧，100 Hz 无线发送；显示本地状态 |
| **机体 MCB** | STM32F411CE + 4×NMOS 电机驱动 + MPU9250 + BMP280 + 5 LED + USB | 1 kHz 飞控控制环：收帧 → 校验 → 姿态解算 → 串级 PID → X 混控 → 4 路 PWM；安全状态机、失控保护、看门狗、LED 状态 |
| **机体 RFB** | nRF51822 + RFX2401C + 巴伦 + 带通 + 天线 | nRF24L01 兼容模式收包；透传给 MCB；测电池电压；控制功放收发切换；**提供 MCB 的复位与电源时序** |

### 2.3 重要电气性能指标

| 项目 | 指标 | 依据 |
|---|---|---|
| 供电 | 1S 锂电，3.7 V 标称，3.0~4.2 V | 1S 802035（500 mAh / 25 C） |
| 电池能力 | 约 12.5 A 峰值 | 500 mAh × 25 C |
| 逻辑电源 | 3.3 V × 2 路：VCC（通用）、VCCNRF（无线专用） | §4.3 |
| MCU 主频 | 96 MHz（APB1 = 48 MHz，APB2 = 96 MHz） | 实测，非原理图的 48 MHz |
| 手柄主频 | 72 MHz | 8 MHz × 9 |
| 电机 PWM | 20 kHz，ARR = 4799 | `firmware/drone/Core/pwm.c` |
| 无线 | 1 Mbps GFSK，信道 76，地址 `NBPL1`，16 B 定长，硬件 CRC16 | `docs/software/protocol.md` |
| 串口 | 115200 8N1（USART1 调试 / USART2 无线桥） | `BRR=0x341`（96 MHz） |
| IMU 总线 | I2C1 **400 kHz**（Fast mode），PB8/PB9，4.7 kΩ 外部上拉 | `firmware/drone/Core/i2c.c` |
| 电机 | 4× 有刷空心杯，低边 NMOS 直驱，**无电调、无 H 桥** | §7.4 |
| 续航 | 未测（取决于电机/桨/电池） | — |

---

## 3. 架构及组成

### 3.1 系统说明

系统按**信号路径**分三层：物理层（传感器/执行器）、链路层（无线/串口）、控制层（状态机/PID）。
硬件上对应三块电路域：

```
[ UIB 手柄 ]  ──RF──▶  [ RFB nRF51822 ]  ──UART2──▶  [ MCB STM32F411 ]  ──PWM──▶  [ 4×电机 ]
   ↑ OLED                                                                              ↑
   └───────────────────────────────────────────────────────────────────────────────────┘
```

### 3.2 系统架构

| 层次 | 手柄（UIB） | 机体 |
|---|---|---|
| 输入/输出层 | ADC 读摇杆、按键、电池；OLED 显示；蜂鸣器 | IMU 读数、PWM 输出、5 颗 LED、USB CDC |
| 协议层 | 打包 RC 帧（16 B） | 解包 RC 帧、CRC16 校验、打包 TLM 帧 |
| 链路层 | nRF24L01 SPI1 驱动 + RFX2401C 功放 | nRF51822 RADIO（nRF24L01 兼容模式）+ RFX2401C |
| 控制层 | 输入整形、模式切换 | 状态机、姿态解算、PID、混控、失效保护 |

### 3.3 部件构成

### 3.3.1 手柄板（Ctrl / UIB）

| 位号 | 型号 | 说明 |
|---|---|---|
| U5 | STM32F103C8T6 (LQFP48) | 主控，72 MHz |
| U1 | nRF24L01 (QFN20) | 2.4G 收发（**当前损坏，见 §8.3**） |
| U2 | 2450BM14A0002 | 巴伦 |
| U3 | RFX2401C | 2.4G 功放 |
| U4 | 2450BP14D0100 | 带通滤波器 |
| U6 | RT9193-3.3 | 3.3 V LDO |
| U7 | TP4059 | 1S 锂电充电 |
| Y1 | 16 MHz | nRF24L01 晶振 |
| Y2 | 8 MHz | STM32F103 晶振 |
| CON1 | OLED 30 pin | 0.96" 128×64 SPI |
| J1 | 6 pin | SWD + USART1 |
| J2 | 2 pin | 电池座 |
| J3/J4 | 6 pin | 摇杆（油门/方向、方向/俯仰），含摇杆按压开关 |
| LS1 | 蜂鸣器 | S8050 驱动 |
| SW1 | 4 位拨动 | BAT / 5V / VCC / BAT_CHG |

### 3.3.2 机体主板（Flying MCU / MCB）

| 位号 | 型号 | 说明 |
|---|---|---|
| U6 | STM32F411CE (LQFP48) | 飞控主控，96 MHz |
| U5 | MPU9250 | 9 轴 IMU（I2C） |
| U4 | BMP280 | 气压计（I2C，地址 0xD2/0x69） |
| Q1~Q4 | NMOS-2（AO3400 级） | 4 路低边电机开关 |
| D3~D6 | 1N4148 | 电机续流二极管 |
| USB_SLAVE1 | USB-B (Mini) | USB 2.0 CDC |
| J1 | 6 pin | SWD：pin3/4 = STM32，**pin5/6 = nRF51822** |
| J2 | 2 pin (XH2.54) | 电池座 |
| P1/P2 | 8 pin ×2 | 扩展口：I2C2 / SPI2 / UART1 / VUSB / +BATT |
| P3~P6 | 2 pin (XH2.54) | 4 个电机插座 |
| Y2 | 8 MHz（**实物 16 MHz**） | STM32F411 晶振 |
| DS1/DS2/D1/D2 | LED | 5 颗状态灯（§7.5） |

### 3.3.3 机体射频部分（Flying 2.4GBT / RFB）

| 位号 | 型号 | 说明 |
|---|---|---|
| U1 | nRF51822 (QFN48) | 射频桥接 SoC（Cortex-M0 + 2.4G RADIO） |
| U2 | 2450BM14A0002 | 巴伦 |
| U3 | RFX2401C | 2.4G 功放（TXEN=pin5 高有效，RXEN=pin6） |
| C2 | 2.2 pF | 射频匹配 |
| FB1/FB2 | 3.9 nH / 1 nH | 天线馈线磁珠 |
| E1 | 天线 | 板载贴片天线 |
| DS1 | LED | nRF51822 心跳灯（P0.08） |
| Y1 | 16 MHz | nRF51822 晶振 |

### 3.3.4 IMU 接口页（Flying IMU）

MPU9250（U5）与 BMP280（U4）共挂在 I2C1 上，供电经磁珠 FB3 从 VCC 隔离出 VCCA，
I2C 上拉 R6/R7 = 4.7 kΩ，MPU9250 的 `nCS` 接 VCCA（进 I2C 模式），`AD0` 决定地址。

### 3.4 硬件架构

```
                     ┌──────────── VCC (3.3V 通用) ────────────┐
                     │                                            │
   USB 5V ─TP405─────┼── +BATT ──┬── RT9193(U9) ── VCC ──┬──── STM32F411 VDD/VDDA
                     │            │                       ├── LED (5×)
                     │            │                       └── FB3 ── VCCA ── MPU9250/BMP280
                     │            │                                        + U4 (I2C1)
                     │            └── RT9193(U8) ── VCCNRF ─┬── nRF51822 VDD/AVDD
                     │                                    └── RFX2401C VDD
                     │                     (P0.19/20 控制 TXEN/RXEN)
                     └── USB_CONNECTED ── nRF51822 P0.07

   +BATT ──┬── P1/P2 pin8, P6~P9 电机 ── 电机 ── NMOS ── GND
           └── (TP4059 BAT)
```

**关键设计约束**：无线（VCCNRF）与通用（VCC）分两路 LDO，
理由是射频发射瞬间电流大（数十 mA 级毛刺），单独一路避免拉低 MCU 供电。

---

## 4. 电源分配及上电

### 4.1 电源拓扑结构

**机体板（Flying）** —— 单一 1S 锂电输入，分四路输出：

```
             J2 (XH2.54-2Y)
              +BATT ──┬── C29 220uF ──┬── GND
                      │                │
        USB 5V ─TP4059─┘                │
         (U7)  BAT→+BATT                │
         PROG R27 1.6K → GND           │
         CHRG → PM_CHG_STATE → nRF51 P0.01
         STDBY 悬空(拉高)               │
         VCC ← VUSB (USB 5V)            │
                                       ▼
                              +BATT (3.0~4.2V)
                                       │
              ┌────────────────────────┼───────────────────────┐
              │                        │                       │
         R25 0R                      C25 10uF             J2/P1-8/+BATT
              │                        │                  (电机 +BATT)
        ┌─────▼─────┐             ┌────▼────┐
        │ U8 RT9193 │             │U9 RT9193│
        │  EN ←VEN_D│             │ EN←VEN_D│
        └─────┬─────┘             └────┬────┘
              │ VOUT                     │ VOUT
         C23 104                     C26 104+C27 10uF
              │                          │
         ▼                             ▼
       VCCNRF  (3.3V 蓝牙专用)      VCC  (3.3V 通用)
              │                          │
     ┌────────┼──────────┐              ├── FB3 磁珠(0R,2A) ── VCCA ── MPU9250/BMP280
     │        │          │              ├── U6 VDD/VDDA (C17~C21 104/10uF)
  nRF51822  RFX2401C   DS1(LED)        ├── 5 颗 LED (D1/D2/DS2)
  VDD/AVDD    VDD
  (C1,C8,C9)
```

**手柄板（Ctrl）**：

```
   USB 5V ─┬── RT9193(U6) ── 3.3V ── U5 / OLED / nRF24L01
            │      │
         R9 10R    └─ 3.3VA (R12 10R) ── U6 VDD_1/2/3 (C16~C19 104)
            │
   SW1 4位拨动 ── BAT / 5V / VCC / BAT_CHG
            │
      BAT (1S 锂电) ── TP4059 (U7) ── BAT_CHG
            │
         R15/R16 49.9K/49.9K ── ADC_BAT (PA0)   ← 测到的是电池电压的一半
```

### 4.2 保护与滤波

| 位置 | 元件 | 参数 | 作用 |
|---|---|---|---|
| 机体 +BATT | C29 | 220 µF | 电池大电容，吸收电机换向尖峰 |
| 机体 U8 输入 | C22 | 10 µF | LDO 输入滤波 |
| 机体 U8 输出 | C23 | 104 | LDO 输出高频去耦 |
| 机体 U9 输入 | C25 | 10 µF | LDO 输入滤波 |
| 机体 U9 输出 | C26 104 + C27 10uF | | LDO 输出去耦 |
| 机体 IMU 供电 | FB3 | 0 Ω 磁珠 2 A | 把 IMU 的 VCCA 与 VCC 隔离，抑制电机干扰 |
| 机体 IMU | C11/C12/C13/C14 | 104/103 | VCCA 去耦 |
| 机体 MCU | C17~C20 104, C21 10uF | | VCC 就近去耦 |
| 机体 I2C 上拉 | R6/R7 | 4.7 kΩ | IMU 总线上拉 |
| 机体 P1 I2C 上拉 | R10/R11 | 4.7 kΩ | 扩展口上拉（外接 GY-521 / MPU6050 用） |
| 机体 NRST | **C15 104** | | **NRST 对地 100 nF 抗干扰**（见 §5.3 E3） |
| 机体 BOOT0 | R8 10K → GND | | BOOT0 下拉，确保不从 bootloader 启动 |
| 手柄 USB | R10/R11 10R | | USB D+/D− 限流 |
| 手柄 3.3VA | R12 10R | | 数字滤波 |
| 手柄 电池采样 | R15/R16 49.9K + C20 104 | | 分压 + RC 滤波 |
| 手柄 NRST | R17 10K + C23 104 | | 复位上拉 + 滤波 |

### 4.3 电源转换与控制

**LDO 选型**：RT9193-3.3（机体 2 颗 / 手柄 1 颗）。

| 器件 | 输入 | 输出 | EN 控制 | 负载 |
|---|---|---|---|---|
| U8（机体） | +BATT 经 R25 0R | **VCCNRF** 3.3 V | **VEN_D**（nRF51822 P0.29） | nRF51822 VDD/AVDD、RFX2401C VDD、DS1 |
| U9（机体） | +BATT | **VCC** 3.3 V | **VEN_D**（nRF51822 P0.29） | STM32F411、IMU（经 FB3）、5 颗 LED |
| U6（手柄） | 5V | 3.3V | 固定使能 | STM32F103、OLED、nRF24L01 |

> **设计要点（重要）**：两个 LDO 的 EN 都由 **nRF51822 的 P0.29（VEN_D）** 控制。
> 也就是说 **nRF51822 是整块机体板的上电总闸**——它不拉高 VEN_D，STM32 就没电。
> 固件上体现为：`firmware/nrf51/Core/main.c` 里 `gpio_out(3, 1)` 之后还必须把 P0.29 置高。
> **当前 nrf51 固件尚未显式配置 P0.29，需补上**（否则从电池冷启动时 STM32 可能上不了电）。

**为什么无线要单独一路 LDO**：2.4G 功放发射瞬间电流毛刺可达数十 mA，
与 MCU 数字电源共用一路 LDO 会把 VCC 拉低，导致 MCU 复位（见 §5.3 E3）。

### 4.4 上电及复位

**时序（从电池冷启动）**：

```
t0   电池接入 +BATT
t0+  TP4059 具备充电能力（USB 未插时 STDBY 悬空）
t0+  nRF51822 VCCNRF 上电 → nRF51822 启动
t0+  nRF51822 配置 P0.29 = 1 (VEN_D)  ──►  U8/U9 EN 拉高
t0+  VCC 建立 → STM32F411 上电
t0+  nRF51822 释放 STM_NRST (P0.03 = 1)  ──►  STM32 复位释放，开始运行
t0+  STM32 初始化 → 1 kHz 飞控循环开始
```

**复位源汇总**：

| 复位源 | 触发者 | 固件识别方式 |
|---|---|---|
| 上电复位 (POR) | 电源上电 | `g_reset_cause = 1` |
| NRST 引脚复位 | nRF51822 P0.03 拉低 / 外部 EMI | `g_reset_cause = 2` |
| 欠压复位 (BOR) | 电池电压跌落 | `g_reset_cause = 3` |
| 看门狗复位 (IWDG) | 任务卡死/心跳停止 > 2 s | `g_reset_cause = 4` |
| 软件复位 | `NVIC_SystemReset()` | `g_reset_cause = 5` |

> 固件启动时会把 `RCC->CSR` 的复位标志清掉（`status_init` 写 RMVF），
> **因此查复位原因必须读 `g_reset_cause`，不能读 `RCC->CSR`**。

**BOOT0**：STM32F411 的 pin44（BOOT0）由 nRF51822 的 P0.09 驱动，
本板上 R8 10K 下拉到 GND 作为默认态。只有 nRF51822 主动拉高才会进 bootloader。

---

## 5. 机体主控 MCU（STM32F411CE）及软件接口

### 5.1 概述

| 项目 | 值 |
|---|---|
| 型号 | STM32F411CEU6（LQFP48，U6） |
| 内核 | ARM Cortex-M4F，96 MHz |
| Flash / RAM | 128 KB / 128 KB（固件占用约 16 KB / 3 KB） |
| 供电 | VCC 3.3 V（U9 LDO），VDDA 接 VCC |
| 晶振 | Y2，**实物 16 MHz**（原理图标 8 MHz） |
| 复位 | NRST 由 nRF51822 P0.03 驱动 + C15 100 nF |
| 调试 | J1 pin3(SWCLK)/pin4(SWDIO) |

### 5.2 参数说明

**时钟树**（`firmware/drone/Core/clock.c`）：

| 参数 | 值 | 推导 |
|---|---|---|
| HSE | 16 MHz（实物） | 丝印 16000 |
| PLLM | 16 | 16 MHz / 16 = 1 MHz |
| PLLN | 192 | 1 MHz × 192 = 192 MHz VCO |
| PLLP | /2 | SYSCLK = **96 MHz** |
| APB1 | **/2 → 48 MHz** | F411 上限 50 MHz（2026-11-27 修正，之前是 /1 = 96 MHz 超规格） |
| APB2 | /1 → 96 MHz | F411 上限 100 MHz；USART1 的 `BRR=0x341` 依赖这个 |
| Flash 等待 | 3 WS + 预取 + 指令 cache | 96 MHz @ 2.7~3.6 V |
| SysTick | 96 MHz / 1000 = 96 kHz | 1 ms tick |

> ⚠️ **本项目最大的一个坑**：原理图写 8 MHz，实物是 16 MHz。
> 代码若按 8 MHz 算，`PLLN` 和 Flash 等待周期全错，表现是"一开 PLL 就 HardFault（IBUSERR）"。
> 同时 `SysTick` 会快一倍（"3 秒"实际 1.5 秒）、USART 的 `BRR` 也要按 96 MHz 算。
> **正确值：`BRR = 0x341`（= 833），配 115200。**（`docs/log/debug-log.md` 第 6、7 条）

### 5.3 MCU Errata 及影响

| # | 问题 | 现象 | 处理 |
|---|---|---|---|
| E1 | **VCAP1 电容值错误** | 数据手册要求 **2.2 µF**，板上装的是 C16 **104 (100 nF)**，差 20 倍。内部 1.2 V 稳压器在电流上来时塌陷 → 随机复位、上电偶尔起不来 | **换 2.2 µF**（0603/0805） |
| E2 | **HSE 实际 16 MHz（原理图 8 MHz）** | 一开 PLL 就 HardFault；SysTick 快一倍；串口 BRR 错 | 固件按 96 MHz 配（已修） |
| E3 | **NRST 受电机 EMI 干扰** | 四电机 ≥40% 同时转 → MCU 复位，`g_reset_cause = 2` | ① nRF51822 主动拉高 P0.03（**已实施**）；② C15 100 nF（板上已有）；③ 备选：NRST 对地再加 100 nF、电机两端并 0.1 µF |
| E4 | **R22 装成 100 Ω（应 10 kΩ）** | Q2 栅极只有 1.65 V → M2 不转 | 已换 10 kΩ |
| E5 | I2C 速度超规格 | 初版 `CCR=40` 且没置 F/S 位 → 实际 600 kHz，超过 MPU9250 规格 | 改 100 kHz（`CCR=240`，`TRISE=49`）；2026-11-27 提到 **400 kHz**（`CCR=0x8028`，`TRISE=15`） |
| E6 | PB3 是 JTAG 脚 | 复位后调试口失效 | `gpio_swj()` 关 JTAG 保留 SWD |

### 5.4 MCU 引脚定义说明

> 来源：① 原理图网表解析 + ② 渲染图 + ③ `firmware/drone/Core/board.h`，三方一致。
>
> **运行灯语**（DS1 / DS2 / D1 / D2 的上锁、解锁、失控、事件 N 闪、复位原因）
> 见 `docs/software/led-status.md`。
>
> **LED 极性**：D1（PA6/PA7）**高电平亮**；D2（PC13/PC14）**低电平亮**；DS2（PB12）高电平亮。
> **颜色**：D1 的 G 网络（PA6）= **蓝**、R 网络（PA7）= **红**；
> D2 的 G 网络（PC13）= **红**、R 网络（PC14）= **蓝**（两对方向相反）。

| 引脚 | 复用 | 网络名 | 本工程用途 | 固件常量 |
|---|---|---|---|---|
| 1 | VBAT | VCCNRF | 备份域供电（接无线 LDO） | — |
| 2 | PC13 | LED_G_R | **D2 红灯（M2）**（网络名 G，实际红） | `LED_GR_PIN 13` |
| 3 | PC14 | LED_R_R | **D2 蓝灯（M2）**（网络名 R，实际蓝） | `LED_RR_PIN 14` |
| 4 | PC15 | E_CS0 | 扩展片选 | — |
| 5/6 | PH0/PH1 | — | HSE 晶振（16 MHz）+ C15 104 | — |
| **7** | **NRST** | **STM_NRST** | **复位（nRF51 P0.03 驱动 + 100 nF）** | — |
| 8 | VSSA | GND | 模拟地 | — |
| 9 | VDDA | VCC | 模拟供电 | — |
| 10 | PA0 | NRF_FLOW_CTRL | 无线流控（当前作输入） | `NRF_FC_PIN 0` |
| 11 | PA1 | — | 未用 | — |
| **12** | **PA2** | **NRF_RX** | **USART2_RX ← nRF51** | `NRF_RX_PIN 3` ※ |
| **13** | **PA3** | **NRF_TX** | **USART2_TX → nRF51** | `NRF_TX_PIN 2` ※ |
| 14 | PA4 | MPU_INT | IMU 中断（当前未用） | `IMU_INT_PIN 4` |
| **15** | **PA5** | **MOTOR4** | **TIM2_CH1，M4（左前）** | `M4_PIN 5` |
| 16 | PA6 | LED_G_L | **D1 蓝灯（M4，心跳）**（网络名 G，实际蓝） | `LED_GL_PIN 6` |
| 17 | PA7 | LED_R_L | **D1 红灯（M4，事件）**（网络名 R，实际红） | `LED_RL_PIN 7` |
| 18/19 | PB0/PB1 | E_CS1/E_CS2 | 扩展片选 | — |
| 20 | PB2/BOOT1 | — | 未用 | — |
| **21** | **PB10** | **MOTOR3** | **TIM2_CH3，M3（左后）** | `M3_PIN 10` |
| **22** | **VCAP1** | — | **内核稳压器输出，板上 C16=100 nF（应为 2.2 µF）** | — |
| 23/47 | VSS | GND | 地 | — |
| 24/36/48 | VDD | VCC | 数字供电 | — |
| **25** | **PB12** | **LED_B_L** | **DS2 状态灯（M3，高电平点亮）** | `LED_B_PIN 12` |
| 26/27/28 | PB13/14/15 | E_SCK/E_MISO/E_MOSI | SPI1 扩展口 | — |
| 29 | PA8 | E_CS3 | 扩展片选 | — |
| 31 | PA9 | USB_ID | USB OTG ID | — |
| **32/33** | **PA11/PA12** | **USB_DM/USB_DP** | **USB CDC 虚拟串口** | `USB_DM_PIN 11`, `USB_DP_PIN 12` |
| 34 | PA13 | STM_SWIO | SWDIO（J1 pin4） | — |
| 37 | PA14 | STM_SWCLK | SWCLK（J1 pin3） | — |
| **38** | **PA15** | **E_TX1** | **USART1_TX，调试日志（P1 pin5）** | `LOG_TX_PIN 15` |
| **39** | **PB3** | **E_RX1** | **USART1_RX，命令行（P1 pin6）** | `LOG_RX_PIN 3` |
| 40/41 | PB4/PB5 | E_SDA/E_SCL | I2C2 扩展口（+4.7 k 上拉） | `SOFT_I2C_SDA_PIN 4`, `SOFT_I2C_SCL_PIN 5` |
| **42** | **PB6** | **MOTOR2** | **TIM4_CH1，M2（右后）** | `M2_PIN 6` |
| **43** | **PB7** | **MOTOR1** | **TIM4_CH2，M1（右前）** | `M1_PIN 7` |
| 44 | BOOT0 | STM_BOOT0 | 启动模式（nRF51 P0.09 驱动 + R8 10K 下拉） | — |
| **45** | **PB8** | **IMU_SCL** | **I2C1_SCL** | `IMU_SCL_PIN 8` |
| **46** | **PB9** | **IMU_SDA** | **I2C1_SDA** | `IMU_SDA_PIN 9` |

> ※ **命名陷阱**：原理图里网络名 `NRF_RX` 挂在 **PA2**、`NRF_TX` 挂在 **PA3**，
> 而 PA2 是 STM32 的 **USART2_TX**、PA3 是 **USART2_RX**。
> 也就是说**原理图的网络名是从 nRF51822 的视角标的**（nRF 的 RX 接 STM 的 TX）。
> `board.h` 的 `NRF_TX_PIN 2 / NRF_RX_PIN 3` 则是从 **STM32 视角**命名。
> 两边约定相反，**写代码一律以 `board.h` 为准**：PA2 = USART2_TX（发），PA3 = USART2_RX（收）。

### 5.5 最小系统

| 必需项 | 本板实现 |
|---|---|
| 供电 | VDD/VDDA → VCC 3.3 V；VSS → GND；VCAP1 → **2.2 µF（待修）** |
| 时钟 | Y2 16 MHz → PH0/PH1 + C15 104 负载电容 |
| 复位 | NRST ← nRF51 P0.03 + 100 nF；BOOT0 ← R8 10K 下拉 |
| 启动 | 需 SWD（无独立复位键，靠调试器复位） |
| 调试 | J1 pin3/4 = SWCLK/SWDIO（4 脚 SWD 线**不含 NRST**） |

**去耦电容**：C17/C18/C19/C20 = 104（就近），C21 = 10 µF（体电容）。

### 5.6 通讯接口

| 接口 | 引脚 | 外设 | 用途 | 参数 |
|---|---|---|---|---|
| USART1 | PA15(TX)/PB3(RX) | AF7 | 调试日志 + 命令行（P1 pin5/6） | 115200 8N1，`BRR=0x341` |
| USART2 | PA2(TX)/PA3(RX) | AF7 | **nRF51822 无线桥**（电池电压帧已接线） | 115200 |
| I2C1 | PB8(SCL)/PB9(SDA) | AF4 | MPU9250 + BMP280 | **400 kHz**，`CCR=0x8028`，`TRISE=15` |
| I2C2 | PB4(SDA)/PB5(SCL) | — | 扩展排针 → **外接 GY-521 / MPU6050**（决定采用） | 软件 I2C（`IMU_SOFT=1`） |
| SPI1 | PB13/14/15 | AF5 | 扩展排针（外挂 nRF24L01 模块的兜底方案） | — |
| USB | PA11/PA12 | AF10 | CDC 虚拟串口 | USB 2.0 FS |
| SWD | PA13/PA14 | AF5 | 调试 | — |

### 5.7 外设

| 外设 | 配置 | 说明 |
|---|---|---|
| **TIM2** | CH1(PA5) + CH3(PB10)，PSC=0，ARR=4799，PWM mode 1 | M3/M4 PWM，**20 kHz**（96 MHz / 4800） |
| **TIM4** | CH1(PB6) + CH2(PB7)，同上 | M1/M2 PWM |
| GPIO | 5 颗 LED、NRST、BOOT0、NRF_FLOW_CTRL、MPU_INT | 以输出为主 |
| IWDG | `PR=4`（LSI/64≈500 Hz），`RLR=1000` → **2 秒超时** | **解锁就强制启动**（2026-11-27 起不再看 `g_wdg_enable`） |
| ADC | 未使用（电池电压在 nRF51 侧测） | — |
| USB CDC | PA11/PA12 | 仅在 `CLK_MHZ>=48` 时初始化 |

### 5.8 软件启动

**启动顺序**（`firmware/drone/Core/main.c`）：

```
g_stage=1  clock_init()        ← 96 MHz PLL，Flash 3 WS
g_stage=2  uart_init()         ← USART1 115200
g_stage=3  led_init()          ← 5 颗 LED 全灭（DS2 高灭，其余低灭）
g_stage=4  （保留；SysTick 由 FreeRTOS 配置）
g_stage=5  motor_init()        ← PWM 初始化 + 4 路全停
           fc_init()           ← 飞控初始化（解锁检查参数、混控表）
           batt_init() / tlm_init()
           cfg_load()          ← 从 Flash 第 3 扇区恢复 trim/idle/PID/保护参数
           status_init()       ← 自检 + 读并保存 g_reset_cause
g_stage=6  i2c 扫描 (PB8/9, PB6/7, PB4/5)
           imu_init() → 成功则 imu_calibrate(300) 零偏校准
           app_tasks_start()   ← 创建 7 个任务并启动调度器，不返回
```

调度器启动后的周期工作（细节见 `docs/software/freertos.md`）：

| 任务 | 周期 | 工作 |
|---|---|---|
| `ctl` | 1 kHz（TIM3 通知） | `fc_step()`、`motor_tick()`、定时停机 |
| `rc` | 1 kHz 轮询 | USART1 字节 → `rc_rx_byte()` + CLI；`rc_rx_tick()` |
| `imu` | 100 Hz | `imu_update(0.01)`（软件 I2C PB4/PB5） |
| `batt` | 1 kHz 轮询 | `batt_tick()`，排空 USART2 电池帧 |
| `tlm` | 20 Hz | `gcs_tick()`（20 Hz）、`tlm_tick()`（限 10 Hz）、5 s 状态打印 |
| `led` | 10 Hz | `led_status_tick()`、`selftest_tick()` |
| `mon` | 1 Hz | 检查 6 个任务心跳；全部推进才 `wdg_kick()` |

> `g_stage` 变量是**排查启动崩溃的关键**：用 ST-Link 读 `g_stage`，
> 卡在几就是死在第几步（历史上有过 `g_stage=5` 说明崩在时钟之后）。

---

## 6. 无线桥 MCU（nRF51822）及软件接口

### 6.1 概述

| 项目 | 值 |
|---|---|
| 型号 | nRF51822（QFN48，U1） |
| 内核 | ARM Cortex-M0，16 MHz（Y1 16 MHz 晶振） |
| 角色 | **2.4G 无线网桥**：把空中的 16 字节 RC 帧原样搬给 STM32F411 |
| 供电 | **VCCNRF**（独立 LDO，U8），VEN_D 由自己控制 |
| 调试 | J1 pin5(SWDIO)/pin6(SWCLK) |
| 状态灯 | DS1（P0.08），固件每收一包翻转一次 |

> **职责边界（最重要的一点）**：
> nRF51822 **不做 PID、不做混控、不碰电机、不解析飞控指令**。
> 它只做三件事：① 2.4G 射频收发 ② UART 透传 ③ 给整机当"电源/复位管家"。
> 详见 §6.7。

### 6.2 参数说明

| 参数 | 值 | 来源 |
|---|---|---|
| 时钟 | 16 MHz 晶振（Y1，C3/C4 22pF 负载） | 原理图 |
| 射频 | 2.4 GHz，1 Mbps GFSK，**nRF24L01 兼容模式** | `firmware/nrf51/Core/main.c` |
| 信道 | 76（`RF_CHANNEL`），运行时可改 `g_ch` | 固件常量 |
| 地址 | 5 字节 `4E 42 50 4C 31`（"NBPL1"） | `s_addr[]` |
| 包长 | 固定 16 字节（`PCNF1.MAXLEN=16`） | 固件 |
| CRC | 硬件 2 字节，poly 0x1021，init 0xFFFF | `CRCCNF/CRCINIT/CRCPOLY` |
| 白化 | 开启，种子 = 信道号 | `WHITE_EN=1` |
| 字节序 | **LSB 先发（`PCNF1.ENDIAN=1`，bit24）** | 修复记录见下 |
| 前缀长度 | `PCNF0.S0LEN = 1`（**只有 1 位**，不能写 5） | 修复记录见下 |

**已修复的两个寄存器错误**（`docs/log/debug-log.md` 第 16 条）：

| 寄存器 | 错误写法 | 正确写法 | 后果 |
|---|---|---|---|
| `PCNF0.S0LEN` | 5 | **1**（bit8，1 位字段） | 写 5 会溢出到相邻位，包头解析全错 |
| `PCNF1.ENDIAN` | 未设（默认 0 = MSB 先发） | **1**（bit24，LSB 先发） | nRF24L01 是 LSB 先发，不设则字节序反 |

> 教训：写 nRF51 的寄存器**必须用 `vendor/nrf51_bitfields.h` 里的 `_Msk` 宏**，不要自己移位。

### 6.3 MCU Errata 及影响

| # | 问题 | 影响 | 处理 |
|---|---|---|---|
| E1 | **P0.03（STM_NRST）从未配置 → 悬空输入** | 悬空脚 = 天线，电机 EMI 一上来就把 STM32 的 NRST 拉低 → MCU 随机复位（40% 油门必现） | 固件第一件事 `gpio_out(3, 1)`，主动拉高（**已实施 2026-11-24**） |
| E2 | **P0.29（VEN_D）未配置** | 两个 LDO 的 EN 悬空 → STM32 可能上不了电 | **待补**：`gpio_out(29, 1)` |
| E3 | 功放收发切换命名与器件有效电平相反 | 网络名 `PA_TX_DIS` 实际是 **TXEN（高有效）** | 按实测波形写，别按名字写 |
| E4 | 手柄侧 PA 的 TXEN/RXEN 硬接在电阻分压上 | 无法分时收发，回传（机体→手柄）收不到 | 需飞线到 GPIO（见 `docs/links/wireless-plan.md` §3） |

### 6.4 MCU 引脚定义说明

> 来源：① 原理图网表 + ② 渲染图（`data/png/crop_nrf_right.png`）+ ③ `firmware/nrf51/Core/main.c`，三方一致。

| 引脚 | GPIO | 网络名 | 用途 | 固件常量 |
|---|---|---|---|---|
| 4 | P0.00/AREF0 | NRF_RX | **USART2 RX ← STM32 PA2 (TX)** | UART（电池帧） |
| 5 | P0.01/AIN2 | PM_CHG_STATE | 充电状态（TP4059 CHRG） | — |
| 6 | P0.02/AIN3 | NRF_FLOW_CTRL | 无线流控 → STM32 PA0 | — |
| **7** | **P0.03/AIN4** | **STM_NRST** | **拉高 = 释放 STM32 复位（抗干扰关键）** | `gpio_out(3, 1)` |
| 8 | P0.04/AIN5 | VBAT | 电池分压中点（**ADC 采样脚**） | `Core/batt.c` |
| 9 | P0.05/AIN6 | VBAT_SINK | 分压下端（**固件输出低**，板上未直接接地） | `Core/batt.c` |
| 11 | P0.07 | USB_CONNECTED | USB 5V 插入检测 | — |
| 14 | P0.08 | LED_B | **DS1（M1）**状态灯：由 STM32 通过 USART2 发状态（上锁 1 Hz / 解锁常亮 / 失控 8 Hz） | `#define LED_PIN 8` |
| 15 | P0.09 | STM_BOOT0 | 控制 STM32 启动模式 | — |
| 25 | P0.17 | SWITCH | 板载按键 S1 | — |
| 26 | P0.18 | — | 未连接（带 NC 标记） | — |
| 27 | P0.19 | PA_RX_EN | 功放 RXEN（经 R1 1K） | `PIN_PA_RX_EN 19` |
| 28 | P0.20 | PA_TX_DIS | 功放 TXEN（经 R4 1K） | `PIN_PA_TX_DIS 20` |
| 41/40/42/43/44 | P0.22/P0.21/P0.23/P0.24/P0.25 | — | 未连接 | — |
| 45/46 | P0.26/AIN0、P0.27/AIN1 | — | 未连接（XL 晶振脚） | — |
| 47 | P0.28 | — | 未连接 | — |
| **48** | **P0.29** | **VEN_D** | **两路 LDO 的 EN（整机上电总闸）** | **待补 `gpio_out(29,1)`** |
| **3** | **P0.30** | **NRF_TX** | **USART2 TX → STM32 PA3 (RX)** | UART（电池帧） |
| 23 | SWDIO/nRESET | NRF_SWIO | J1 pin5 | — |
| 24 | SWCLK | NRF_SWCLK | J1 pin6 | — |
| 30 | VDD_PA | — | nRF51822 内部 1.8V 稳压器输出（**本板未使用**） | — |
| 1/12 | VDD | VCCNRF | 数字供电 | — |
| 35/36 | AVDD | VCCNRF | 模拟供电（经 C8/C9） | — |
| 13/33/34/39 | VSS/DEC1/DEC2/EPAD | GND | 地 | — |
| 2 | DCC | VCCNRF | 数字供电（去耦） | — |

### 6.5 最小系统

| 必需项 | 本板实现 |
|---|---|
| 供电 | VDD/AVDD/DCC → **VCCNRF**（U8 输出）；EPAD → GND |
| 时钟 | Y1 16 MHz → XC1/XC2 + C3/C4 22pF |
| 复位 | 内部 POR（上电复位），无外部复位脚 |
| 调试 | J1 pin5/6（SWD） |
| 射频前端 | 见 §8 |

> ⚠️ **VCCNRF 由 VEN_D（自己）控制，但这颗 LDO 的输入是 +BATT**，
> 所以 nRF51822 自己永远有电——它不依赖 VEN_D。VEN_D 控制的是 U8/U9 的 **EN 脚**，
> 逻辑上无自锁死风险。

### 6.6 通讯接口

| 接口 | 引脚 | 对端 | 状态 |
|---|---|---|---|
| **USART** | P0.30(TX) / P0.00(RX) | STM32F411 PA3(RX) / PA2(TX) | ✅ 电池电压帧（TYPE 0x03） |
| SWD | P0.23/P0.24 | ST-Link（J1 pin5/6） | ✅ 已用 |
| RADIO | ANT1/ANT2 → 巴伦 → 带通 → RFX2401C → 天线 | 手柄 nRF24L01 | ✅ 硬件通，**收不到包**（手柄 U1 损坏） |

**协议**（`docs/software/protocol.md` §4）：

```
偏移  0     1     2     3        4 .. 4+len-1     末尾
    0xAA  0x55  LEN  TYPE      PAYLOAD          CRC8
```

- 波特率 **115200**（起步值，稳定后可升 921600）
- `TYPE`：`0x01` = RC 帧，`0x02` = TLM 帧，`0x7F` = 心跳/日志
- 接收端必须能**丢字节后自动重新同步**（找到 `0xAA 0x55` 就重置状态机）
- 校验失败整帧丢弃并计数，不向上层报

### 6.7 外设

| 外设 | 配置 | 说明 |
|---|---|---|
| **RADIO** | MODE=0（1 Mbps GFSK）、`PCNF0/PCNF1` 见 §6.2 | 收包 + RSSI 采样 + 全信道扫描 |
| UART | 115200，P0.30(TX)/P0.00(RX) | 每 200ms 发一帧电池电压（`Core/uart.c`） |
| GPIO | P0.03/P0.29/P0.19/P0.20/P0.08/P0.17 | 复位、电源使能、功放、LED、按键 |
| ADC | P0.04/AIN5，10 位，1.2V 基准 + 1/3 预分频；P0.05 输出低作 sink | 每 200ms 采 8 次平均（`Core/batt.c`） |

**nRF51822 作为"管家"的三项职责**：

| 职责 | 引脚 | 对应固件 |
|---|---|---|
| 电源总闸 | P0.29 → VEN_D → U8/U9 的 EN | `gpio_out(29, 1)` ← **待补** |
| 复位控制 | P0.03 → STM_NRST | `gpio_out(3, 1)` ← **已实施** |
| 功放开关 | P0.19 → RXEN、P0.20 → TXEN | `PIN_PA_RX_EN / PIN_PA_TX_DIS` ← 已实施 |

### 6.8 软件启动

```
main():
  gpio_out(3, 1)          ← 【第一件事】拉高 STM_NRST，防止电机 EMI 拉低导致 STM32 复位
  （待补）gpio_out(29, 1) ← 拉高 VEN_D，否则 STM32 没电
  NRF_CLOCK: HFCLKSTART，等 16 MHz 晶振起振（g_hfclk_ok 标志）
  gpio_out(LED_PIN=8, 0)          ← DS1 灭
  gpio_out(P0.19, PA_RX_LEVEL=1)  ← 功放切到接收
  gpio_out(P0.20, PA_TX_LEVEL=0)  ← 功放关发射
  radio_init():
     RADIO->POWER=1, MODE=0 (1 Mbps GFSK)
     CRCCNF/CRCINIT/CRCPOLY 设好
     FREQUENCY = 76, DATAWHITEIV = 76
     PACKETPTR = s_pkt (4 字节对齐)
     radio_apply_cfg(0, 0): 配 PCNF0/PCNF1/BASE0/PREFIX0 → RXEN → START
  ───── 主循环 ─────
     g_counter++
     g_radio_state = RADIO->STATE
     if (g_cfg_req)  重新配地址/包格式并清零计数
     if (g_hold)     锁在当前信道高频采 RSSI
     if (g_sweep_req) 扫 0~80 全信道 RSSI 谱
     每 0x40000 次 采一次 RSSI
     if (EVENTS_END): CRCSTATUS==1 → g_rx_count++，DS1 翻转，拷贝到 g_last_payload
                      CRCSTATUS!=1 → g_crc_bad++
                      TASKS_START 继续收下一包
```

**调试锚点**（可用 ST-Link 读）：

| 变量 | 含义 | 正常值 |
|---|---|---|
| `g_rx_count` | CRC 通过的包数 | 收不到时恒为 0 |
| `g_end_count` | RADIO 收到包尾的次数（地址匹配） | 恒为 0 = 连地址都没匹配上 |
| `g_crc_bad` | 地址匹配但 CRC 错 | — |
| `g_rssi_best` | 最强 RSSI（dBm 绝对值，越小越强） | 手柄开着时 ch76 应 ≈ 44（−44 dBm），关掉 ≈ 72 |
| `g_sweep[0..80]` | 全信道频谱 | 找出哪个信道干净 |
| `g_addr_var` / `g_lflen` / `g_endian` | 运行时切地址/长度/字节序 | 组合测试用 |
| `g_last_payload[16]` | 最后收到的包 | — |

---

## 7. 机体主控功能电路（MCB）

本章描述机体板上 MCU 之外的功能电路。

### 7.1 串口电路

机体板上有两路 3.3 V TTL 串口（板上没有 RS232 电平转换芯片）：
- 机体 USART1（PA15/PB3）→ P1 排针 pin5/pin6，用 CH340 转电脑
- 机体 USART2（PA2/PA3）→ nRF51822 无线桥（细节见 §8.1）

手柄侧的两路串口（USART1 调试口、USB CDC）见 §9.6。

### 7.2 USB 接口（两板对照）

| 项目 | 机体（USB_SLAVE1） | 手柄（USB_SLAVE1） |
|---|---|---|
| 连接器 | USB-B (Mini) | USB-B (Mini) |
| D− / D+ | PA11 / PA12 | PA11 / PA12 |
| VBUS | VUSB（同时供 TP4059 充电） | 5V（供 LDO + 充电） |
| 串阻 | 无（板载未串） | R10/R11 10R |
| ID | PA9 → USB_ID（USB_SLAVE1 pin4 标 NC） | — |
| 协议 | USB 2.0 CDC 虚拟串口 | 仅作供电/充电（CDC 未实现） |

> ⚠️ **USB CDC 曾长期不枚举**（`docs/log/debug-log.md` 第 13 条）：
> 原因是 F411 的 USB 需要 **48 MHz 精确时钟**给 USB  PLL，且 PA11/PA12 必须是
> `MODER=AF10`、`OSPEEDR` 设为高速。当前固件仅在 `CLK_MHZ>=48` 时才 `usb_init()`。

### 7.3 电机驱动电路

**拓扑（4 路完全相同）**：

```
+BATT ──┬── 电机 ──┬── NMOS 漏极 (Q1/Q2/Q3/Q4)
        │          │        栅极 ← R17/R18/R19/R20 (100R) ← MOTORx (PWM)
        │          └── NMOS 源极 → GND
        │                 栅极 → R21/R22/R23/R24 (10K) → GND
        └── D3/D4/D5/D6 (1N4148) 反并联在电机两端（续流）
```

| 编号 | 位置 | GPIO / 定时器 | 栅极电阻 | 下拉 | 续流二极管 | 桨 |
|---|---|---|---|---|---|---|
| M1 | 右后 | PB7 / TIM4_CH2 | R17 100R | R21 10K | D3 | A |
| M2 | 左后 | PB6 / TIM4_CH1 | R18 100R | R22 10K | D4 | B |
| M3 | 左前 | PB10 / TIM2_CH3 | R19 100R | R23 10K | D5 | A |
| M4 | 右前 | PA5 / TIM2_CH1 | R20 100R | R24 10K | D6 | B |

> 2026-12-02 用户实测纠正：位置按上表；桨统一用 A/B 标识。
> **A 桨装对角 M1/M3，B 桨装另一对角 M2/M4；相邻必须不同。**
> 如果手头的 A/B 标法相反，整组对调即可。

**关键设计约束**：

1. **无 H 桥** → 电机转向是**纯硬件属性**，软件改不了。
   A 桨装对角 M1/M3、B 桨装另一对角 M2/M4，相邻必须不同；
   换电机或重接线后要重新核对。
2. **上电安全**：栅极 10K 下拉 + PWM 引脚初始化时先拉低 → 上电瞬间电机不动。
3. **PWM 20 kHz**（ARR=4799）：避开人耳可听频段，也降低 MOS 开关损耗。
4. **续流二极管余量不足**：1N4148 峰值 1 A / 连续 200 mA，而空心杯堵转电流 2~3 A。
   **建议换 SS14 / SB120**。
5. **MOS 型号必须确认**：原理图只写 `NMOS-2`（符号名），实物若是 2N7002（0.3 A）必烧。
   应为 AO3400 / AO3402 / SI2302（≥4 A，SOT-23）。
6. **无电流检测** → 堵转/卡桨无保护，只能靠软件 30 s 兜底停机。

### 7.4 IMU 与气压计接口电路

> **2026-11-26 变更：板载 MPU9250（U5）与 BMP280（U4）全部不应答，已决定改用外挂 MPU6050 模块（GY-521），
> 接 P1 排针走软件 I2C（PB4/PB5），固件用 `IMU_SOFT=1` 编译。**
> 完整接线、构建、验证、故障排查见 [`imu.md`](../software/imu.md)。
>
> **2026-11-26 晚更新**：换第 2 颗芯片后定性 —— 芯片是真的（`WHO_AM_I=0x71`）、
> 温度与陀螺正常，**只有加速度计坏**（`AY` 恒 +2 g 饱和、`AX` 在 ±1 g 乱跳）。
> 结论不变：放弃板载，改外挂模块。

#### 7.4.1 板载电路（现状：不使用）

| 项 | 连接 | 说明 |
|---|---|---|
| I2C1 | **PB8 (SCL) / PB9 (SDA)** | `IMU0SCL` / `IMU0SDA` 网络；上拉 **R6/R7 = 4.7 kΩ** |
| 供电 | VCC → **FB3 磁珠（0 Ω / 2 A）** → **VCCA** | 实测 VCCA = **3.1 V**，把 IMU 与电机干扰隔离 |
| 去耦 | C11~C14（104/103） | VCCA 就近去耦 |
| MPU9250（U5） | `nCS` → **VCCA**（进 I2C 模式）；地址实测 **0x69** ⇒ AD0 接高 | 3 轴陀螺 + 3 轴加速度 + 磁力计（AK8963 需直通模式） |
| 中断 | `MPU_INT` → **PA4** | 固件未使用 |
| BMP280（U4） | 同一条 I2C1 | 图注 `0xD2`（7 位 0x69）**不可信**，BMP280 合法地址只有 0x76/0x77（见 §0.2 N3） |
| 气压计地址脚 | SDO 上拉/下拉决定 0x77/0x76 | 从未应答，未实测 |

#### 7.4.2 实测结论与替代方案（2026-11-26）

| 检查 | 实测 | 判断 |
|---|---|---|
| `WHO_AM_I` | **0x71** | 真片（MPU9250 的 ID 就是 0x71），通信正常 |
| 温度 | 27.6 ℃ | 正常 |
| 陀螺（静止） | 1.8 / −5.1 / 0.0 °/s | 正常（零偏在正常范围） |
| **加速度（静止）** | `AY` 恒 **0x7FFF（+2.0 g 满量程饱和）**，`AX` 在 ±1 g 乱跳 | ❌ **加速度计 MEMS 坏** |
| 换第 2 颗芯片 | 现象完全相同 | 排除单颗偶然，属批次/焊接损伤 |
| BMP280 | 全地址无应答 | 另行判断，不影响飞行 |

> 定性用了两条独立路径：① 固件读寄存器；② **绕过固件、6 kHz 慢速软件 I2C 逐字节直读**，
> 两者结果一致 → 不是"我们读错了"。完整排查见 [`imu.md`](../software/imu.md) §1.5。

**决定**：放弃板载 MPU9250，改接 **GY-521（MPU6050）模块**到 P1/P2 扩展排针，
用 **PB4/PB5 软件 I2C**，固件 `IMU_SOFT=1` 编译。

| GY-521 引脚 | 接到 |
|---|---|
| VCC | **P2 pin2（VCC 3.3 V）** |
| GND | **P1 pin1** |
| SDA | **P1 pin3**（`E_SDA` = PB4） |
| SCL | **P1 pin4**（`E_SCL` = PB5） |
| AD0 | GND → 地址 0x68 |

> **PB4/PB5 在 F411 上不是硬件 I2C 复用脚**（它们是 JTAG/SPI1 脚），所以必须软件模拟 ——
> 这就是 `IMU_SOFT=1` 要切到 `Core/i2c_soft.c` 的原因。接线细节与验收步骤见
> [`imu.md`](../software/imu.md) §3 与 §7。

---

## 8. 无线射频电路（RFB）

本章对应 `Flying.pdf` 第 1 页 `2.4GBT.SchDoc`：**nRF51822 + 巴伦 + 带通 + RFX2401C 功放 + 天线**。

### 8.1 与主控的接口（这是全系统的"接缝"）

nRF51822 **不是 SPI 挂件**，它是一颗独立的 Cortex-M0 SoC，通过 UART 和几根控制线与 STM32F411 相连：

| 信号 | nRF51822 | STM32F411 | 方向 | 说明 |
|---|---|---|---|---|
| `NRF_TX` | P0.30 | PA3 (USART2_RX) | nRF → STM | 无线包 / 遥测 转给飞控 |
| `NRF_RX` | P0.00 | PA2 (USART2_TX) | STM → nRF | 飞控下发的 RC 帧 |
| `NRF_FLOW_CTRL` | P0.02 | **PA0** | 双向 | 流控（防止 UART 溢出） |
| `STM_NRST` | **P0.03** | NRST (pin7) | nRF → STM | **拉高 = 释放飞控复位**（抗电机 EMI，见 §5.3 E3） |
| `VEN_D` | **P0.29** | — | — | **两路 LDO 的 EN（整机上电总闸）** |
| `STM_BOOT0` | P0.09 | BOOT0 (pin44) | nRF → STM | 控制飞控启动模式 |
| `PM_CHG_STATE` | P0.01 | — | 输入 | TP4059 充电状态 |
| `USB_CONNECTED` | P0.07 | — | 输入 | USB 5 V 插入检测 |
| `VBAT` / `VBAT_SINK` | P0.04 / P0.05 | — | 输入 / 输出低 | 电池分压中点（ADC）/ 分压下端（固件 sink） |

**协议格式**（`docs/software/protocol.md` §4）：

```
偏移  0     1     2     3        4 .. 4+len-1     末尾
     0xAA  0x55  LEN  TYPE      PAYLOAD          CRC8
```

- 波特率 **115200**（起步值，稳定后可升 921600）
- `TYPE`：`0x01` = RC 帧，`0x02` = TLM 帧，`0x7F` = 心跳/日志
- 接收端必须能**丢字节后自动重新同步**（找到 `0xAA 0x55` 就重置状态机）
- 校验失败整帧丢弃并计数，不向上层报

> ⚠️ **这一段固件还没写**（`fc-debug-plan.md` 的 H2/H3）。目前机体只实现了"从 USART1 收 RC 帧"。

### 8.2 射频前端

```
nRF51822 ANT ──► U2 巴伦 2450BM14A0002 ──► C2 2.2pF 匹配 ──► U3 RFX2401C ──► FB1/FB2 ──► E1 天线
                    │                        (TXEN pin5 / RXEN pin6)      3.9nH/1nH
                    └── pin5 (DC) 接 GND（机体）/ 3.3V（手柄）—— 两板不一致，见 schematic-review 第 6 条
```

| 信号 | 来源 | 有效电平 | 网络名（注意） |
|---|---|---|---|
| `TXEN` | **P0.20** 经 R4 1 kΩ | **高 = 发射** | 网络名叫 `PA_TX_DIS`，**与器件有效电平相反**，别按名字写固件 |
| `RXEN` | **P0.19** 经 R1 1 kΩ | **高 = 接收** | `PA_RX_EN` |

**固件的处理**：上电默认 `RXEN=1 / TXEN=0`（常收），只在发遥测时短暂切发射。
若两个同时高 → PA 输出灌进 LNA，灵敏度崩、芯片发热。

### 8.3 手柄侧 nRF24L01（U1）故障记录

这是 P4 阶段的唯一阻塞点，**已定性为芯片内部损坏**：

| 检查 | 实测 | 应为 | 结论 |
|---|---|---|---|
| `VDD_PA`（pin11） | **0.01 V** | 1.8 V（内部稳压输出） | 内部稳压器/键合断 |
| `TXEN`（经 R3 1 kΩ 取自 VDD_PA） | **0.056 V** | 3.3 V | 发射使能根本没打开 |
| `RXEN` | 3.3 V | 3.3 V | 接收是开的 |
| 机体 RSSI（手柄 30 cm 发射） | **−44 dBm** | 0 ~ +6 dBm | 差约 50 dB |
| 机体 RSSI（手柄断电） | −72 dBm（噪声底） | — | 说明那点能量确实是手柄发的 |
| 外部向 C5 焊盘灌 1.8 V 后 | 只变化 **2 dB** | 应恢复正常 | 电进不到 die 内部 |
| 寄存器回读 / 地址 / 速率 / 信道 / 包长 / CRC 全组合 | 收包数恒 **0** | > 0 | 解不出合法包 |

**结论**：`VDD_PA` 内部键合断裂，芯片报废 → 只能换 QFN20 芯片（热风）。
**替代**：外挂 nRF24L01 模块（你已明确不在手柄上用）。

> 完整排查过程见 [`debug-log.md`](../log/debug-log.md) #15，方案对比见
> [`wireless-plan.md`](../links/wireless-plan.md)。

---

## 9. 手柄板功能电路（UIB）

手柄板 = STM32F103C8T6 + nRF24L01+PA + OLED + 双摇杆。**没有任何姿态传感器**，所以不可能做体感控制。

### 9.1 MCU 引脚定义（以固件 `Core/board.h` 为准，已实测）

| 功能 | 引脚 | 备注 |
|---|---|---|
| 电池电压 | **PA0**（ADC ch0） | 分压 49.9 K / 49.9 K ⇒ 测到的是电池电压**一半** |
| 右摇杆 横滚 | **PA1**（ADC ch1） | |
| 右摇杆 俯仰 | **PA2**（ADC ch2） | |
| 左摇杆 方向 | **PB0**（ADC ch8） | |
| 左摇杆 油门 | **PB1**（ADC ch9） | 油门杆**不回中**，所以要单独定中位 |
| 按键 L / R | **PB11 / PC15** | PC15 是 32 k 晶振脚，不开 LSE 可当 GPIO |
| 摇杆按压 1 / 2 | **PB10 / PA8** | |
| **DS2** / **DS3** | **PB7 / PB3**（网络名 `LED0`/`LED1`） | PB3 默认是 JTDO，需先关 JTAG |
| 蜂鸣器 | **PC14** | 经 S8050 三极管驱动 LS1 |
| OLED DC / RST | **PB12 / PB14** | 软件 SPI |
| OLED CLK / MOSI | **PB13 / PB15** | 见 §9.4 |
| nRF24L01 CE / CSN | **PA3 / PA4** | |
| nRF24L01 SCK/MISO/MOSI | **PA5 / PA6 / PA7** | SPI1 |
| nRF24L01 IRQ | **PC13** | 固件用轮询，未用中断 |
| USB D− / D+ | **PA11 / PA12** | 各串 R10/R11 **10 Ω** |
| SWD | **PA13 (DIO) / PA14 (CLK)** | J1 pin3/4 |
| USART1 TX / RX | **PA9 / PA10** | J1 pin5/6，115200（`BRR=0x271`） |
| 主晶振 | PD0/PD1（8 MHz，Y2） | 实测可正常 72 MHz |

### 9.2 电源与充电

```
USB 5V ─┬── U6 RT9193-3.3 ── 3.3V ── U5 / OLED / nRF24L01 / RFX2401C
        │        │
        │        └── R12 10 Ω ── 3.3VA ── U5 VDD_1/2/3（C16~C19 104）
        │
        └── U7 TP4059 ── BAT（1S 锂电，J2）

SW1（4 位拨动）= BAT / 5V / VCC / BAT_CHG —— 开机与充电切换
电池采样：BAT ── R15/R16 49.9K ── ADC_BAT(PA0)，C20 104 滤波
```

#### 🆕 DS1 = 充电指示灯（2026-11-28 确认，**硬件自动，不需要固件**）

网表核实：`DS1-1 → ADC_BAT 节点`，`DS1-2 → GND`，**没有接任何 GPIO**，
所以它亮不亮完全由 **SW1 拨到哪一档**决定：

| SW1 档位 | DS1 显示 |
|---|---|
| **BAT_CHG** | **TP4059 的 CHRG 脚**：充电中亮、充满灭 ⇒ **这就是充电指示** |
| BAT | 电池电压（满电亮、快没电变暗） |
| 5V / VCC | 对应电源轨有无 |

**用法**：充电时把 SW1 拨到 `BAT_CHG`，充满后拨回 `BAT`。

> ⚠️ 副作用：拨到 `BAT_CHG` 时，PA0 采到的**不是电池电压**，
> 所以 OLED 上的 `BAT x.xxV` 在这一档是**无效读数**，可以忽略（飞行时务必拨回 `BAT`）。

| 项 | 值 | 说明 |
|---|---|---|
| LDO | RT9193-3.3（U6） | 固定使能，无 EN 控制 |
| 充电 | TP4059（U7），PROG 电阻决定电流 | `BAT_CHG` 网络给 SW1 |
| 复位 | R17 10K 上拉 + C23 104 | 无复位按键 |
| 电池 | 1S 500 mAh 25C（实测在用） | 机体 AUW 42.63 g |

### 9.3 摇杆与按键

| 接口 | 连接器 | 信号 |
|---|---|---|
| 左摇杆（油门/方向） | J3（6 pin） | pin2 = `ADC_THRUST`(PB1)、pin5 = `ADC_YAW`(PB0)、pin4 = 按压开关 |
| 右摇杆（方向/俯仰） | J4（6 pin） | pin2 = `ADC_PITCH`(PA2)、pin5 = `ADC_ROLL`(PA1)、pin4 = 按压开关 |
| 按键 | S1 / S2 | `KEY_L`(PB11) / `KEY_R`(PC15)，低有效 |

- 摇杆是**电位器中点出信号**，ADC 12 位，固件里做死区 + 滑动平均。
- **ADC 没有 RC 硬件滤波**（`schematic-review.md` 第 9 条），只有软件平均。
- 油门杆不回中 → 固件把 `thr=1000` 当最低，解锁条件里单独判断。

### 9.4 OLED（0.96" 128×64，SSD1306，软件 SPI）

| 信号 | 引脚 | 说明 |
|---|---|---|
| CLK | PB13 | 软件翻转，无硬件 SPI |
| MOSI | PB15 | |
| DC | PB12 | 命令/数据选择 |
| RST | PB14 | 复位 |
| 电源 | CON1 pin1/2 | 3.3 V / GND |

> 30 pin 排座 `CON1`，实际只用 7 根线。刷新一整屏 ≈ 8 ms（软件 SPI），够用。

### 9.5 蜂鸣器与指示灯

**手柄板上共 3 颗灯（灯位号 DS1 / DS2 / DS3）**，注意 `LED0`/`LED1` 是**网络名**，不是灯位号：

| 灯位号 | 连接 | 谁控制 | 极性 | 用途 |
|---|---|---|---|---|
| **DS1** | 挂 `ADC_BAT` 节点（SW1 选择） | ❌ 硬件自动 | — | 充电/电池指示（见 §9.2） |
| **DS2** | 网络 `LED0` → R19 → **PB7** | ✅ 固件 | 低 = 亮 | 未解锁 1 Hz 慢闪 / 解锁常亮 |
| **DS3** | 网络 `LED1` → R20 → **PB3** | ✅ 固件 | 低 = 亮 | 手柄低电：每 2 秒闪一下 |
| LS1 蜂鸣器 | PC14 → R28 → S8050 | ✅ 固件 | 高 = 响 | 低电/事件提示 |

### 9.6 串口与 USB

| 接口 | 引脚 | 用途 |
|---|---|---|
| USART1 | PA9 (TX) / PA10 (RX) → **J1 pin5/6** | 调试日志 + **有线 RC 帧输出**（100 Hz 16 字节） |
| USB | PA11/PA12（串 10 Ω）→ USB Mini | 仅供电/充电，**CDC 未实现** |

> 有线链路就是把 J1 pin6（TX）接到机体 P1 pin6（RX），见
> [`wired-link.md`](../links/wired-link.md)。

### 9.7 手柄板的两个已知硬件问题

| # | 问题 | 现状 |
|---|---|---|
| 1 | **U1（nRF24L01）`VDD_PA` 内部断路** | 射频发不出去 → 见 §8.3；需换芯片 |
| 2 | **R1（IREF）装成 33 kΩ**（应 22 kΩ） | 功放偏置不足，已换 22 kΩ（`debug-log.md` #16） |

---

## 10. 扩展接口与外接模块

机体板有两排 8 pin 扩展口（`P1` / `P2`），把 **I2C / SPI / UART / 电源** 全引出来了，是"外挂模块"的唯一入口。

### 10.1 已确认的引脚（实测 + 文档一致）

| 排针 | 引脚 | 网络 | 功能 |
|---|---|---|---|
| **P1** | 1 | GND | 地 |
| | 3 | `E_SDA` | **PB4**（软件 I2C 数据） |
| | 4 | `E_SCL` | **PB5**（软件 I2C 时钟） |
| | 5 | `E_TX1` | **PA15** = USART1 **TX**（实测能读日志） |
| | 6 | `E_RX1` | **PB3** = USART1 **RX** ← 手柄 TX 接这里 |
| **P2** | 2 | VCC | **3.3 V**（外接模块取电这里，不是 P1） |
| | 6/7/8 | `E_MOSI` / `E_MISO` / `E_SCK` | PB15 / PB14 / PB13（SPI2） |

> 其余引脚是 `+BATT`、`VUSB` 与 `E_CS0..E_CS3`，完整网表见 `data/net_flying.txt`。
> ⚠️ **P1 上没有 3.3 V**；把模块 VCC 接到 P1 的 2 脚会接到电池电压，直接烧模块。

### 10.2 两条已验证的扩展用途

| 用途 | 接法 | 状态 |
|---|---|---|
| **GY-521（MPU6050）** | 见 §7.4.2 | ⬜ 等模块到货 |
| **外挂 nRF24L01 模块**（绕开 nRF51822 的兜底） | SPI2（PB13/14/15 + 一个 `E_CS`）+ 3.3 V + GND | ⬜ 未做（`schematic-review.md` 第 11 条） |

---

## 11. 接线

### 11.1 机体的两个排针座

| 座 | 引脚 | 信号 | 用途 |
|---|---|---|---|
| **J1**（6 pin，调试） | 1 / 2 | GND / 3.3 V | 给 ST-Link 供电（台架） |
| | **3 / 4** | **SWCLK / SWIO（STM32F411）** | ✅ 烧录飞控用这对 |
| | **5 / 6** | SWIO / SWCLK（**nRF51822**） | 烧无线桥用这对（别和上面混） |
| **J2**（2 pin，XH2.54） | 1 / 2 | +BATT / GND | 1S 电池 |

> ⚠️ **J1 上是两颗 MCU 的 SWD 混在一起**：pin3/4 = F411，pin5/6 = nRF51。
> 插错会连到另一颗芯片，表现为"找不到目标/IDCODE 不对"。

### 11.2 手柄的排针座

| 座 | 引脚 | 信号 |
|---|---|---|
| **J1**（6 pin） | 3 / 4 | SWD（SWCLK / SWIO） |
| | **5 / 6** | USART1：**pin6 = TX（PA9）**、pin5 = RX（PA10） |
| **J2** | 1 / 2 | 电池 BAT / GND |
| **J3 / J4** | 6 pin | 摇杆（左：油门/方向；右：方向/俯仰） |

### 11.3 电机插座

| 插座 | 电机 | GPIO / 定时器 | 位置 |
|---|---|---|---|
| **P3** | M1 | PB7 / TIM4_CH2 | 右后 |
| **P4** | M2 | PB6 / TIM4_CH1 | 左后 |
| **P5** | M3 | PB10 / TIM2_CH3 | 左前 |
| **P6** | M4 | PA5 / TIM2_CH1 | 右前 |

> 映射关系来自固件 `main.c` 的 `kConn[5] = {0,3,4,5,6}`（M1..M4 → P3..P6），已用 `fc.py motor N` 逐个实测确认。

### 11.4 有线链路（当前用来替代无线）

```
手柄 J1 pin6 (USART1 TX, PA9) ──► 机体 P1 pin6 (USART1 RX, PB3)
手柄 J1 pin1 (GND)            ──  机体 P1 pin1 (GND)
```

- 115200 8N1，16 字节帧，100 Hz
- 机体侧读 `g_rc_frames`，每秒涨 ~100 即为通
- 详细协议与排查见 [`wired-link.md`](../links/wired-link.md)

---

## 12. 安规与 EMC

### 12.1 已发生的 EMI 问题（最有价值的一条）

| 现象 | 四电机 ≥40% 同时转 → **STM32 随机复位**，`g_reset_cause = 2`（NRST） |
|---|---|
| 原因 | 有刷电机的换向火花通过空间/共地耦合到 **NRST 网络**，把复位脚拉低 |
| 第一版修法 | NRST 对地加 100 nF（C15，板上本来就有）→ **无效** |
| 有效修法 | **nRF51822 的 P0.03 主动输出高电平驱动 STM_NRST**（相当于一个强上拉/推挽源） |
| 验收 | 四路 50% 连续 30 秒，`g_fc_loops` 不归零、`g_reset_cause` 不变 ✅ |

**结论**：对电机 EMI，"加电容"往往不够，**要有一个低阻抗的强驱动源**。

### 12.2 电源完整性

| 措施 | 现状 |
|---|---|
| 电池入口大电容 | **C29 220 µF**（吸收电机换向尖峰） |
| 无线单独一路 LDO | U8 → VCCNRF，避免发射毛刺拉低 MCU |
| IMU 单独磁珠隔离 | FB3 → VCCA（实测 3.1 V） |
| 每颗 IC 就近 104 | 已布 |
| 电流检测 | ❌ 无 → 堵转/卡桨只能靠软件超时 |

### 12.3 布线与结构

| 项 | 要求 |
|---|---|
| 电机线 | 远离 I2C 与 IMU（模块线 **≤10 cm**），不要与信号线并行长距离 |
| 天线 | 远离电池与电机线，保持净空；不要贴在碳纤/金属上 |
| IMU 固定 | 泡棉双面胶，**必须刚性**贴在重心附近，不能晃 |
| 大电流路径 | 电池 → MOS → 电机走宽线（峰值约 12.5 A） |

### 12.4 1S 锂电安全

| 项 | 规则 |
|---|---|
| 过放 | **单节 < 3.4 V 必须停飞**（低压保护待实现，目前靠人看） |
| 充电 | TP4059，0.5 C 左右；充电时不要飞行 |
| 短路 | 电池座先插再上电；测量时注意表笔不要同时碰 +BATT 与 GND |
| 鼓包 | 一旦鼓包立即停用 |

### 12.5 台架安全规则

1. **通电必绑机**，手指不进桨盘面。
2. **改混控/改符号类改动，一律先拆桨**。
3. 测电机前先 `fc.py idle 0`（解锁也不转），确认逻辑无误再给怠速。
4. 单电机测试用 `fc.py motor N <‰> <秒>`，会自动停。

---

## 13. PCB 及 PCBA 工艺

### 13.1 手工返修的实际教训（都是踩过的坑）

| 事件 | 后果 | 教训 |
|---|---|---|
| 热风更换 MPU9250 **两次** | 两颗芯片**加速度计都坏**（数字部分正常） | MEMS 是微机械结构，**手工热风极易损伤**；宁可买模块 |
| 更换 4 颗电机 MOS | 其中 **Q2 漏源击穿**（一通电就转） | SOT-23 小封装热容量小，**别烤太久**，换完先量 D-S 电阻 |
| R22 装成 100 Ω | 栅极分压只有 1.65 V，M2 不转 | 贴片电阻**换料必须复核阻值**（万用表量，别看丝印位置） |
| R1 装成 33 kΩ | 功放偏置不足 | 同上 |

### 13.2 工艺要求

| 项 | 要求 |
|---|---|
| 焊接 | 无铅焊膏峰值 ≤260 ℃；MEMS/晶振类**不要长时间受热** |
| 清洗 | **MEMS 器件禁止超声波清洗**（会振坏质量块） |
| 静电 | MOS 栅极与 nRF 芯片怕 ESD，操作前放电 |
| 返修 | QFN（nRF24L01、MPU9250）需热风 + 助焊剂，返修后必须重新验证 |
| 丝印 | 原理图与实物不符处见 §0.2；**以实测为准** |

---

## 14. 可测试性、可制造性和可维修性

### 14.1 现有"测试点"

| 位置 | 能测什么 |
|---|---|
| **J1 pin3/4** | STM32 SWD（读所有内部变量，是最强的观测手段） |
| **J1 pin5/6** | nRF51822 SWD |
| **P1 / P2** | I2C / SPI / UART / 电源，可直接挂模块或逻辑分析仪 |
| **P3~P6** | 每路电机的 PWM 与电流 |
| 电池座 J2 | 电池电压、整机电流 |

### 14.2 实测优先顺序（拿到板子先做这 5 条）

| # | 测什么 | 正常值 | 不正常怎么办 |
|---|---|---|---|
| 1 | 两板 3.3 V（带载、无线发射时） | 3.25~3.35 V 稳定 | 查 LDO / 加大电容 |
| 2 | `P0.04/AIN5` 对地（装电池、P0.05 输出低） | ≈2.1 V（P0.05 ≈0V） | 分压接法存疑，见 `schematic-review.md` 第 2 条 |
| 3 | U3 的 TXEN / RXEN 对地 | 一高一低 | 见第 1 条，需改线 |
| 4 | C16 丝印（F411 的 VCAP1） | 2.2 µF | 若是 104，换掉（曾导致 PLL 起来就 HardFault） |
| 5 | Q1~Q4 丝印 | AO3400 级（≥4 A） | 2N7002 必烧 |

### 14.3 可维修性评价

| 部件 | 可修性 | 说明 |
|---|---|---|
| 电机 MOS（SOT-23） | ★★★ | 好换，但换完必须量 D-S |
| LDO / 充电 IC | ★★★ | SOT-23-5，好换 |
| 晶振 | ★★ | 好换，但要注意负载电容 |
| nRF24L01 / MPU9250（QFN） | ★ | 手工热风风险高，**建议直接换模块** |
| nRF51822（QFN48） | ★ | 同上 |

---

## 15. 待办与遗留问题汇总

| # | 问题 | 类型 | 影响 | 处理 |
|---|---|---|---|---|
| 1 | ~~**Q2 漏源击穿**~~ → **实测正常** | 硬件 | 2026-11-27 实测漏-源、栅-源都正常 | ✅ 排除；M2 曾"给 0 还转"待复测（`debug-log.md` #38） |
| 2 | **板载 MPU9250 加速度计坏** | 硬件 | 无法自稳 → **不能飞** | 外接 GY-521，`IMU_SOFT=1` |
| 3 | **手柄 U1 `VDD_PA` 断路** | 硬件 | 无线发射不通（P4 阻塞） | 换芯片 |
| 4 | 有线链路未接 | 接线 | `g_rc_frames = 0`，摇杆无法操控 | J1 pin6 → P1 pin6 + 共地 |
| 5 | **低压保护默认关闭** | 软件 | 电池过放风险 | `batt prot 1` 打开；无高度控制时空中停桨=摔机 |
| 6 | nRF51↔STM32 UART 桥只做了电池帧 | 软件 | 无线/遥测仍用不上 | 电池已通；RC/TLM 转发待做 |
| 7 | 续流二极管余量不足（1N4148） | 设计 | 堵转时可能击穿 | 换 SS14 / SB120 |
| 8 | 巴伦 DC 脚两板接法不一致 | 设计 | 驻波/效率损失 | 对照 datasheet 核对 |
| 9 | 电池分压 R3 下端未接地 | 设计 | P0.05 悬空时 P0.04 可能过压 | 固件已把 P0.05 输出低；建议硬件把 R3 下端接 GND |
| 10 | 无电流检测 | 设计 | 堵转/卡桨无保护 | 只能靠软件 30 s 兜底 |
| 11 | 机体无蜂鸣器 | 设计 | 找机困难 | 用 LED 灯语代替 |
| 12 | 机体无复位按键 | 设计 | 只能靠 SWD 复位 | 可接受 |

---

## 附录 A：本文档的核对方法

本文档所有引脚/网络结论都来自**可复核的来源**，不是凭印象：

| 来源 | 用途 | 工具 |
|---|---|---|
| `data/Ctrl.pdf` / `data/Flying.pdf` | 原理图（Altium 导出，2024-07-03） | PyMuPDF 提文字层：`python -c "import fitz; ..."` |
| `data/net_ctrl.txt` / `data/net_flying.txt` | **网表**（网络名 → 元件-引脚 列表） | `tools/netlist.py` |
| 实物测量 | 电压/电阻/波形/寄存器 | 万用表 + ST-Link（`tools/probe.py`、`fc.py`） |
| 固件源码 | 引脚定义（最可信） | `firmware/*/Core/board.h` |

**核对顺序**：网表（谁连谁）→ 原理图（怎么连、什么器件）→ 实测（到底通不通）。
**冲突时一律以实测为准**，并在 §0.2 记录偏差。

已知的"图与实物不符"清单见 §0.2；实测修正细节见 [`pdf-notes.md`](pdf-notes.md) §5。

---

## 附录 B：关键参数速查

### B.1 电气参数

| 项目 | 值 | 来源 |
|---|---|---|
| 电池 | 1S 锂电 3.0~4.2 V，500 mAh 25C（峰值 ~12.5 A） | 实物 |
| 逻辑电源 | 3.3 V × 2 路（VCC / VCCNRF），均由 **VEN_D** 使能 | 网表 |
| IMU 供电 | VCCA = 3.1 V（经 FB3 磁珠） | 实测 |
| 电机 | 4× 有刷空心杯，低边 NMOS 直驱，**无 H 桥、无电调** | 原理图 |
| PWM | 20 kHz，`ARR=4799`，四路独立通道 | 固件 |
| 整机重量 | **42.63 g**（AUW） | 实测 |

### B.2 数字接口参数

| 项目 | 值 |
|---|---|
| 机体主频 | 96 MHz（HSE **16 MHz** 实测 → PLLM16/PLLN192/PLLP2） |
| 机体总线 | APB1 **48 MHz**、APB2 96 MHz、Flash 3 WS |
| 手柄主频 | 72 MHz（HSE 8 MHz × 9） |
| I2C1（板载 IMU） | **400 kHz** Fast mode（`CCR=0x8028`、`TRISE=15`），上拉 4.7 kΩ |
| I2C（外接模块） | PB4/PB5 **软件模拟**（`IMU_SOFT=1`） |
| USART1（机体） | 115200，`BRR=0x341` |
| USART1（手柄） | 115200，`BRR=0x271` |
| USART2（nRF51 桥） | 115200（**固件未实现**） |
| RC 帧 | 16 B，CRC16，100 Hz，失联 200 ms 停桨 |
| 无线 | 信道 76、1 Mbps、地址 `NBPL1`、16 B、CRC16 |

### B.3 保护的默认值（固件）

| 保护 | 参数 |
|---|---|
| 解锁怠速 | 200‰（四路一致） |
| 混控限幅 | ±400‰ |
| 翻转保护 | 45° / 500 ms |
| 看门狗 | LSI/64，2 s，**解锁即强制启动** |
| I2C 单次等待 | 3000 次循环（≈0.2 ms） |
| 串口命令超时 | 1 个字符间隔后自动执行 |



