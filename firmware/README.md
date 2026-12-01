# 固件工程（两块板）

```
firmware/
├─ controller/   STM32F103C8T6  手柄板（摇杆+按键+OLED）
└─ drone/        STM32F411CEU6  机体板（IMU+电机+无线桥）
```

两个工程结构、编译方式、烧录方式完全一致，只是芯片和引脚不同。
都用**寄存器直写**（不依赖 HAL/CubeMX 生成文件），编译器用的是 STM32CubeIDE 自带的那套，
不需要额外安装。

---

## 一、三条命令

```powershell
cd firmware\drone
.\build.bat          # 编译
.\flash.bat          # 烧录（需要 ST-Link 接 SWD）
.\build.bat clean    # 清理
```

`controller` 同理，把目录换掉即可。

> 用 `.bat` 而不是 `.ps1`：你这台机器默认禁止运行 PowerShell 脚本，
> `build.bat` 内部用 `-ExecutionPolicy Bypass` 绕过。

## 二、VS Code（已配好）

### 2.1 已经装好的插件

| 插件 | 作用 |
|---|---|
| `ms-vscode.cpptools` | C/C++ 智能提示、跳转定义 |
| `marus25.cortex-debug` | **打断点、单步、看变量、看外设寄存器** |

没装的话：打开 VS Code → `Ctrl+Shift+X` → 搜名字安装；或者直接
`code --install-extension marus25.cortex-debug`。

### 2.2 仓库里已经配好的文件

```
.vscode/
├─ tasks.json            编译/烧录任务（Ctrl+Shift+B 直接跑）
├─ launch.json           调试配置（F5 单步调试）
├─ c_cpp_properties.json 头文件路径（两个工程各一套）
├─ extensions.json       打开工程时提示安装插件
└─ settings.json         编码/工具链路径
```

### 2.3 怎么用

| 操作 | 快捷键 | 说明 |
|---|---|---|
| 编译 | `Ctrl+Shift+B` | 默认任务是 **build: drone** |
| 换任务 | `Ctrl+Shift+P` → `Tasks: Run Task` | 里面有 build/flash/clean × 两个板 |
| 烧录 | `Ctrl+Shift+P` → `Tasks: Run Task` → `flash: drone` | 会先编译再烧 |
| 调试 | `F5` | 选 `Debug drone (ST-Link)`，自动编译 + 烧 + 停在 main |

调试面板里可以做新手最有用的四件事：

1. **打断点**（行号左边点一下）——程序跑到这里停下
2. **看变量**（左侧 VARIABLES）——IMU 原始值、PID 中间量，比串口打印清楚
3. **单步**（F10 步过 / F11 步入）
4. **看外设寄存器**（左侧 XPERIPHERALS，cortex-debug 提供）——直接看 USART/GPIO 配置对不对

> 第一次按 F5 如果报 "找不到 ST-LINK"，检查 SWD 四根线（3.3V/GND/DIO/CLK）和
> 目标板是否上电。CubeIDE 的 GDB server 只允许一个程序占用，**先关掉 CubeIDE**。

### 2.4 调试配置里的路径说明

`launch.json` 里写死了 CubeIDE 的安装路径（`C:/ST/STM32CubeIDE_1.15.1/...`）。
如果你换电脑或升级 CubeIDE，只需要改这三行：

- `armToolchainPath` —— gcc 所在目录
- `gdbPath` —— `arm-none-eabi-gdb.exe`
- `serverpath` —— `ST-LINK_gdbserver.exe`

---

## 三、机体工程（`drone/`）现在做了什么

对应路线图的 **P1：让板子活过来**。

| 功能 | 实现 |
|---|---|
| 主频 96MHz（HSE 8MHz → PLL） | `Core/clock.c` |
| 调试串口 USART1 @115200 | `Core/uart.c`（PA15=TX, PB3=RX） |
| 5 颗 LED 自检 + 心跳 | `Core/led.c` |
| 开机打印芯片 ID / 主频 | `Core/main.c` |
| 引脚表 | `Core/board.h`（全部对照原理图） |

体积：**4.4KB flash / 128KB，2.9KB RAM / 128KB**。

### 硬件接线

| 用途 | 引脚 | 接到哪 |
|---|---|---|
| SWD | **J1 第 3 脚 = STM_SWCLK，第 4 脚 = STM_SWIO** | 板上 J1 六脚座 |
| 供电 | J1 第 1 脚 = VCC，第 2 脚 = GND | |
| 串口日志 | **PA15 = TX**，PB3 = RX，115200 | P1 排针第 5、6 脚 + GND |
| USB | PA11/PA12 | 板载 Mini-USB（后续做虚拟串口） |

**机体板 J1 完整定义**（来自原理图网络表）：

| J1 | 信号 | 说明 |
|---|---|---|
| 1 | VCC | 3.3V |
| 2 | GND | |
| 3 | **STM_SWCLK** | ← ST-Link 的 CLK |
| 4 | **STM_SWIO** | ← ST-Link 的 DIO |
| 5 | NRF_SWIO | ⚠️ 这是 nRF51822 的调试脚，**不是 STM32** |
| 6 | NRF_SWCLK | ⚠️ 同上 |

> 接到第 5、6 脚会报 `No STM32 target found`，因为 ST-Link 在跟那颗 nRF51822 说话。

> 注意：机体板的调试串口不是常见的 PA9/PA10，而是 **PA15/PB3**——因为
> PA9/PA10 在板上没有引出，`E_TX1/E_RX1` 走的是 USART1 的备用引脚。

### 上电应该看到

1. 5 颗 LED 依次亮一遍，然后全亮 300ms，再全灭
2. 蓝灯 + 右绿灯每 500ms 一起闪
3. 串口每 1 秒打印一行：

> **LED 极性不一样，别搞反**（原理图 D1/D2 是共阳极）：
>
> | LED | 引脚 | 点亮电平 |
> |---|---|---|
> | 蓝 | PB12 | **高电平**（LED → 1K → GND） |
> | 左绿 / 左红 | PA6 / PA7 | **低电平**（VCC → LED → 1K → 引脚） |
> | 右绿 / 右红 | PC13 / PC14 | **低电平**（同上） |

> ⚠️ **调试器会把核心停住**：CubeProgrammer 每次 `-c` 连上都会 halt 核心，
> 如果只是想看程序跑没跑，读寄存器之后必须再执行一次 `-rst`（复位并运行），
> 否则灯会一直不亮、串口也没输出——那不是程序的问题。

```
=== nobodyplane DRONE v0.1 ===
core clock : 96000000 Hz
device id  : 0x431 (0x431 = STM32F411)
log uart   : USART1 PA15(TX) PB3(RX) @115200
if you see this line, the board is alive.

alive  t=1000 ms
alive  t=2000 ms
```

**只要打印出 `device id : 0x431`，就说明芯片、时钟、串口全通了。**

---

## 四、时钟配置（2026-11-17 实测修正）

**板上 HSE 晶振实际是 16MHz**（丝印 `16000`），原理图标的 8MHz 是错的。
所以：

```
16MHz / 16 × 192 ÷ 2 = 96MHz   ← 真实主频（不是 48MHz）
FLASH 等待周期 = 3
BRR = 0x341 (833) → 96MHz / 833 = 115200  ✓
串口终端用 115200
```

| 项目 | 值 |
|---|---|
| SYSCLK | **96 MHz** |
| APB1 / APB2 | 96 / 96 MHz |
| Flash 等待 | 3 WS |
| SysTick | 96e6/1000 = 96000 → 1 ms ✓（实测墙钟比值 1.01） |

> 曾经踩过的坑：`s_hz` 写成 48e6 时，SysTick 快一倍，
> 所有"3 秒"实际只有 1.5 秒；`BRR` 按 48MHz 算成 417 则会全乱码。

## 六、USB CDC（虚拟串口）

板载 Mini-USB 口（PA11/PA12）可以直接当串口用，不用另买 USB-TTL。

```powershell
make CLK_MHZ=48      # USB 必须 48MHz
```

插上 USB 线后，设备管理器里会出现一个 **COM 口**（VID 0483 / PID 5740），
波特率随便设（CDC 实际不限速），就能看到和 UART 一样的内容。

**当前限制**：48MHz 还跑不起来（见上面「已知问题」），所以 USB 暂时不会枚举。
代码在 `Core/usb_cdc.c`，编译通过、中断向量已验证，等硬件修好即可测试。

> 如果 48MHz 在换电容之后仍然崩，可以先试把 `Core/clock.c` 里
> `CLK_MHZ=48` 对应的 `FLASH_WS` 从 1 改成 2 或 3（这是零成本的软件排查）。

## 六点五、看串口（CH340）

没有 USB-TTL 或公司电脑限制 USB 设备时，用 CH340 转 TTL 接机体的 **P1 排针**：

```
CH340 TXD  →  P1 pin5 (PA15，板子的 TX)
CH340 GND  →  P1 pin1 (GND)
```

一键看日志（自动找 COM 口）：

```powershell
cd tools
.\serial.bat
```

或者指定端口：`.\serial.bat COM6`。也可以用 PuTTY（115200、8N1）或 VS Code 的 Serial Monitor 插件。

## 七、下一步

| 步骤 | 内容 |
|---|---|
| P2 | `Core/i2c.c` + `App/imu.c`：读 MPU9250，串口打印姿态角 |
| P3 | `Core/pwm.c` + `App/motor.c`：4 路 20kHz PWM，串口命令单独测每个电机 |
| P4 | `App/nrf_bridge.c`：USART2 和 nRF51822 通信 |
