# 手柄固件 v0.2（STM32F103C8T6）

摇杆 + 按键 + OLED + 电池图标 + 机体 TLM 回传。无线（nRF24L01）仍是独立链路。

不是 HAL 工程，是寄存器直写的裸机工程，好处是编译快、体积小（约 11.3KB），没有 CubeMX 配置文件的坑。

---

## 1. 编译

```powershell
cd firmware\controller
.\build.ps1
```

不需要额外装编译器：脚本会自动去找 STM32CubeIDE 自带的 `arm-none-eabi-gcc` 和 `make`。
产物在 `build\`：`controller.elf` / `controller.hex` / `controller.bin`。

当前占用：**flash 约 11.3KB / 64KB，RAM 约 4KB / 20KB**。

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
| OLED 亮，第一行 `NBPL CTRL v0.1` | SPI2 + SSD1306 通了 |
| 4 条 `ROL PIT YAW THR` 的条形图跟着摇杆动 | ADC + DMA 通了 |
| 松手时条形图停在**正中间**，不动 | 中点校准 + 死区生效 |
| `H4.0xV` + 电池图标跟着手柄电量变 | PA0 分压采样对了；低电时图标闪烁 |
| `D4.0xV` + 电池图标显示机体电量 | 机体 USART1 TX → 手柄 J1 pin5，TLM 10Hz |
| `D--.-V` | 回传线没接 / 机体没发 TLM |
| `L0 R0 S0 S0`，按下对应按键变 1 | 按键（PB11 / PC15 / PB10 / PA8） |

> 显示约定：**H = 手柄（Handle），D = 机体（Drone）**。
> 电压按 3.2–4.2V 映射到图标填充；低于 3.5V 时填充闪烁。
> 手柄电量低于 2.0V（没接电池 / SW1 不在 BAT 档）显示 `H--.-V`。

### 4.1 四个界面（KEY_R 短按切换）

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
| 左下 PB7 的 LED 每 500ms 闪一次 | 主循环在跑（心跳） |
| 串口 PA9（115200）每 500ms 一行数据 | USART1 通 |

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
├─ Core/          clock / uart / adc / spi / main + board.h(引脚表)
├─ App/           stick(摇杆) / keys(按键) / oled + font(显示)
├─ vendor/cmsis/  ST 官方 CMSIS 头文件、启动文件、system_stm32f1xx.c
├─ Makefile
├─ build.ps1      编译
└─ flash.ps1      烧录
```
