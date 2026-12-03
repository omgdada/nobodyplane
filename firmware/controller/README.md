# 手柄固件 v0.2（STM32F103C8T6，FreeRTOS）

摇杆 + 按键 + OLED + 电池图标 + 机体 TLM 回传。无线（nRF24L01）仍是独立链路。

不是 HAL 工程，是寄存器直写 + FreeRTOS 的工程。内核 **V10.3.1**（`ARM_CM3`），7 个任务，heap 8 KB；编译快，没有 CubeMX 配置文件的坑。

---

## 1. 编译

```powershell
cd firmware\controller
.\build.ps1
```

不需要额外装编译器：脚本会自动去找 STM32CubeIDE 自带的 `arm-none-eabi-gcc` 和 `make`。
产物在 `build\`：`controller.elf` / `controller.hex` / `controller.bin`。

当前占用：**flash 约 18.6KB / 64KB，RAM 约 13.2KB / 20KB**（含 8KB FreeRTOS heap）。

### 1.1 FreeRTOS 任务

| 任务 | 优先级 | 周期 | 栈（字） | 工作 |
|---|---|---|---|---|
| `input` | **7** | 100 Hz | 192 | 摇杆 + 按键 + 解锁组合键 + 切页 + 急停 |
| `rc` | 6 | 1 kHz | 192 | 每 10 ms 发一帧：先 UART，再 nRF；RF 诊断模式 |
| `tlm` | 5 | 100 Hz | 128 | 收机体 TLM |
| `ui` | 4 | 10 Hz | 256 | OLED 绘制 + 刷新 |
| `led` | 3 | 50 Hz | 128 | DS2/DS3/蜂鸣器 |
| `mon` | 2 | 1 Hz | 256 | 6 个任务心跳；全部存活才喂 IWDG |
| `log` | 1 | 2 Hz | 256 | `g_log_tx=1` 时打印调试行 |

`millis()` = `xTaskGetTickCount()`；调度器启动前 `delay_ms()` 用 DWT。  
H/D 电压在 OLED 上每秒刷新一次（摇杆/按键仍 10 Hz）。  
**IWDG** 在首次解锁时启动（2 s），`mon` 每秒仅在 6 个心跳都变化时喂狗；
台架调试可在解锁前用 SWD 把 `g_wdg_enable` 写 0。复位原因在 `g_reset_cause`
（1=POR, 2=PIN, 4=IWDG, 5=SFT, 6=WWDG），启动日志也会打印。  
栈余量实测（最小剩余，字）：in 156 / rc 148 / tlm **82** / ui 114 / led 102 / mon 114 / log 94；最小 328 B（tlm）。详细说明见
`docs/software/freertos.md` §10。

## 2. 烧录

需要 **ST-Link V2**（十来块钱那种就行）接板上 J1 六脚座：

| J1 | 信号 |
|---|---|
| 1 | 3.3V |
| 2 | GND |
| 3 | **SWD_CLK** |
| 4 | **SWD_DIO** |
| 5 | USART_RX |
| 6 | USART_TX |

> 双电池显示需要第二根回传线：**手柄 J1 pin5 (RX) ← 机体 P1 pin5 (TX)**，
> 外加共地。只接手柄 TX → 机体 RX 时，`D` 会显示 `--.-V`。

> ⚠️ 引脚号是按原理图的网络表来的（J1.3 = SWD_CLK，J1.4 = SWD_DIO）。
> **别和第 5、6 脚搞混**——那两个是串口。接错了会报 `No STM32 target found`。

```powershell
.\flash.ps1
```

脚本调用 CubeIDE 自带的 `STM32_Programmer_CLI`。烧完自动复位。

> 没有 ST-Link 的话烧不了。板子没引出 BOOT0，所以用 USB 做 DFU / 串口 ISP 都不方便，**建议直接买 ST-Link**。

## 3. 在 CubeIDE 里打开（可选）

如果你更喜欢图形界面：

1. `File > Import > C/C++ > Existing Code as Makefile Project`
2. 目录选 `firmware/controller`，Toolchain 选 `Cross GCC`
3. 构建配置里把 **Build command** 改成 `make`，**Build directory** 留空
4. 调试时新建 `STM32 Cortex-M C/C++ Application` 配置，选 `build/controller.elf`

> CubeIDE 弹“编译器找不到”时，去 `Window > Preferences > MCU > Toolchains` 选 Bundled GNU toolchain。

## 4. 上电后应该看到什么（验收清单）

| 现象 | 说明 |
|---|---|
| OLED 亮，第一页标题 `FLIGHT` | SPI2 + SSD1306 通了 |
| 4 条 `ROL PIT YAW THR` 的条形图跟着摇杆动 | ADC + DMA 通了 |
| 松手时条形图停在**正中间**，不动 | 中点校准 + 死区生效 |
| `H4.0xV` + 电池图标跟着手柄电量变 | PA0 分压采样对了；低电时图标闪烁 |
| `D4.0xV` + 电池图标显示机体电量 | 机体 USART1 TX → 手柄 J1 pin5，TLM 10Hz |
| `D--.-V` | 回传线没接 / 机体没发 TLM |
| `L0 R0 S0 S0`，按下对应按键变 1 | 按键（PB11 / PC15 / PB10 / PA8） |

> 显示约定：**H = 手柄（Handle），D = 机体（Drone）**。
> 电压按 3.2–4.2V 映射到图标填充；低于 3.5V 时填充闪烁。
> 手柄电量低于 2.0V（没接电池 / SW1 不在 BAT 档）显示 `H--.-V`。

### 4.1 四个界面（KEY_R 长按 800ms 切换）

| 页 | 标题 | 内容 |
|---|---|---|
| 1 | `FLIGHT` | 四轴摇杆条、油门百分比、H/D 电量、链路状态 |
| 2 | `BATTERY` | H/D 电压+图标+OK/LOW/CRIT 状态、门限说明 |
| 3 | `TELEMETRY` | 机体 ROLL/PITCH/YAW、STATE、HEALTH/AGE、TLM/CRC/LOST |
| 4 | `DEBUG` | RF 模式/信道、TX/FAIL、CONFIG、按键、油门百分比 |

- 顶部统一标题栏：左边页面名，右边 4 个页码点（当前页实心），下方一条分隔线。
- **KEY_R 长按 800ms**：切到下一页；第 4 页再按回第 1 页。短按不动作。
- **KEY_L + KEY_R 按住 3 秒**：仍然是解锁/上锁；按住 L 时 R 不会切页。
- 射频诊断模式 M1/M2 下优先显示诊断界面，不参与页面切换。
> 上锁/解锁看 **DS2（PB7）**：1 Hz 慢闪 = 上锁，常亮 = 解锁。  
> 默认不打印文本日志；需要时用 SWD 把 `g_log_tx` 写 1，2 Hz 一行。

**排错顺序**：先看 LED 闪不闪（不闪 = 程序没跑起来，检查烧录/晶振）→ 再看串口有没有字（没字 = USART 或波特率）
→ 再看 OLED（黑屏先查 PB12/PB14/PB13/PB15 四个脚和 `oled_init` 的复位时序）。

## 5. 引脚表（全部来自原理图）

| 功能 | 引脚 | 说明 |
|---|---|---|
| 摇杆 ROL / PIT / YAW / THR | PA1 / PA2 / PB0 / PB1 | ADC1 扫描，DMA 循环 |
| 电池电压 | PA0 | 49.9K/49.9K 分压，软件 ×2 |
| 按键 L / R / 左摇杆 / 右摇杆 | PB11 / PC15 / PB10 / PA8 | 低有效，内部上拉，20ms 消抖 |
| OLED SCK / MOSI / DC / RST | PB13 / PB15 / PB12 / PB14 | SPI2 + 2 根 GPIO |
| LED0 / LED1 | PB7 / PB3 | 推挽输出（PB3 要先关 JTAG，已处理） |
| 蜂鸣器 | PC14 | 高电平响 |
| 串口 TX / RX | PA9 / PA10 | 115200 8N1；TX 发 RC/日志，RX 收机体 TLM |
| 无线 CE / CSN / SCK / MISO / MOSI / IRQ | PA3 / PA4 / PA5 / PA6 / PA7 / PC13 | 第 2 步用，SPI1 |
| SWD | PA13 / PA14 | J1-3 / J1-4 |

## 6. 需要你实测确认的两件事

1. **油门杆松手会自己回中吗？**
   - 回中：说明是自动回中油门，中位当“悬停”，协议里就用 -500..+500。
   - 不回中：说明是保持型油门，那 `ST_THR` 要改成 0..1000 绝对量，改法在 `App/stick.c` 里
     （把 `stick_update()` 里 THR 那一路单独处理）。
2. **摇杆中点校准是否稳定**：上电时手不要碰摇杆。如果发现某个轴总是偏一边，
   说明电位器中点漂了，把 `STICK_SPAN` 或死区调一下。

## 7. 目录

```
firmware/controller/
├─ Core/          clock / uart / adc / spi / main + FreeRTOSConfig.h + board.h(引脚表)
├─ App/           app_tasks / app_state / rc_tx / ui / led
│                 + stick(摇杆) / keys(按键) / oled + font(显示) / nrf24 / rc / tlm
├─ vendor/cmsis/  ST 官方 CMSIS 头文件、启动文件、system_stm32f1xx.c
├─ vendor/freertos/  FreeRTOS V10.3.1 内核 + ARM_CM3 端口 + heap_4
├─ Makefile
├─ build.ps1      编译
└─ flash.ps1      烧录
```
