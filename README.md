# nobodyplane

<p align="center">
  <img src="data/media/drone-hero.jpg" width="430" alt="整机实物：绿色四轴底板 + 透明保护罩 + 2 红 2 黑桨 + USB 调参线">
  <br>
  <a href="https://github.com/omgdada/nobodyplane/releases/tag/v0.2.0"><img src="https://img.shields.io/badge/release-v0.2.0%20(prerelease)-orange" alt="release v0.2.0"></a>
  <img src="https://img.shields.io/badge/MCU-STM32F411%20%2B%20F103%20%2B%20nRF51-informational" alt="MCU">
</p>

自制小型四轴无人机（手柄 + 机体两部分），基于已有硬件：

- **手柄板**：STM32F103C8T6 + nRF24L01(+PA) + 双摇杆 + OLED
- **机体板**：STM32F411CE + nRF51822(+PA，作无线网桥) + MPU9250 + BMP280 + 4 路有刷电机

原理图见 `data/Ctrl.pdf`、`data/Flying.pdf`。

## 文档

> **全文导航见 [`docs/README.md`](docs/README.md)**（按"我要做什么"找文件 + 阅读顺序 + 每份文档的状态）。
> 下面是常用入口。

| 文件 | 内容 |
|---|---|
| [`docs/README.md`](docs/README.md) | **文档索引**：21 份文档怎么分工、第一次读的顺序、目录结构 |
| [`docs/plan/roadmap.md`](docs/plan/roadmap.md) | **当前状态与 10 个阶段**：现在在哪、还差什么、验收标准（**从这里开始**） |
| [`docs/plan/fc-debug-plan.md`](docs/plan/fc-debug-plan.md) | **执行清单**：阶段 A~H 的逐条任务与验收 |
| [`docs/software/freertos.md`](docs/software/freertos.md) | **FreeRTOS 移植**：机体/手柄各 7 个任务的优先级、周期、心跳与看门狗 |
| [`docs/software/fc-framework.md`](docs/software/fc-framework.md) | **飞控框架**：1kHz 循环、PID、混控、角度环、安全逻辑 + **全部实测验证数据** |
| [`docs/software/config.md`](docs/software/config.md) | **参数掉电保存**：Flash 第 3 扇区布局、`fc.py save`、上电恢复 |
| [`docs/software/led-status.md`](docs/software/led-status.md) | **LED 灯语表**：M1=DS1 / M2=D2 / M3=DS2 / M4=D1 的含义与处理 |
| [`docs/links/wired-link.md`](docs/links/wired-link.md) | **有线联调**：手柄↔机体的串口链路、帧格式、排针脚位、排查流程 |
| [`docs/links/wireless-plan.md`](docs/links/wireless-plan.md) | **无线修复方案**：换 U1 芯片 vs 外挂模块，含接线、固件改动、采购清单、验证流程 |
| [`docs/log/debug-log.md`](docs/log/debug-log.md) | **调试过程记录**：每个坑的"现象→排查→根因→修法"（**遇到问题先翻这个**） |
| [`docs/hardware/schematic-review.md`](docs/hardware/schematic-review.md) | **原理图评审**：3 个必须先查的硬伤 + 10 分钟实测清单 |
| [`docs/hardware/pdf-notes.md`](docs/hardware/pdf-notes.md) | 两块板的硬件解读、引脚表、能力边界、**实测偏差** |
| [`docs/hardware/hardware-design.md`](docs/hardware/hardware-design.md) | **硬件详细设计说明书**：电源分配、三颗 MCU 的引脚/接口/启动、功能电路、接线、安规与 EMC、工艺与可维修性 |
| [`docs/software/imu.md`](docs/software/imu.md) | **IMU 手册**：板载 MPU9250/BMP280 失效的结论、改用外挂 **MPU6050（GY-521）** 的接线、构建、验证、故障排查 |
| [`docs/software/battery.md`](docs/software/battery.md) | **电池电压采集**：为什么在 nRF51 侧采（`P0.04`）、`0x03` 帧格式、飞控侧滤波/报警/可选低压切断 |
| [`docs/software/architecture.md`](docs/software/architecture.md) | 四层架构、状态机、控制算法、开发顺序 |
| [`docs/tuning/pid-tuning.md`](docs/tuning/pid-tuning.md) | **PID 调参**：两个环、判据、模拟器步骤、真机步骤 |
| [`docs/tuning/tuning-with-ai.md`](docs/tuning/tuning-with-ai.md) | **怎么和 AI 一起调参**：提问模板、日志分析流程、症状对照表 |
| [`docs/software/protocol.md`](docs/software/protocol.md) | 无线包与 UART 帧的逐字节定义 |

## 项目现状（2026-12-03）

> 完整版见 [`docs/plan/roadmap.md`](docs/plan/roadmap.md)。一句话：**软件全部就绪（机体 + 手柄都跑 FreeRTOS），GY-521 已上机、自稳与翻转保护台架通过，只差首次悬停。**

| 阶段 | 内容 | 状态 |
|---|---|---|
| P1 | 两块板"活过来"（烧录/串口/OLED/摇杆/按键/LED） | ✅ |
| P2 | 传感器（IMU） | ✅ **改用外挂 GY-521（MPU6050，软件 I2C PB4/PB5）**：静止 roll −0.17°/pitch −2.13°，30 s 漂移 <0.5°，翻 30°/35° 角度跟随正确；模块芯片朝下装，`g_imu_mount=1` 补偿 |
| P3 | 四路电机 + 转向 + 死区 | ✅ M2 已修（R22）、MOS 换 AO3400；统一怠速 200‰；**电机位置已按实机纠正**（M3 左前 A 桨 / M4 右前 B 桨 / M2 左后 B 桨 / M1 右后 A 桨） |
| P4 | 无线 | ⛔ 手柄 U1 的 VDD_PA 内部断路，需换芯片（暂用有线；诊断见 debug-log #48~#50） |
| **P5** | **地面端整合（双向）** | ✅ **上行 100 fps / 1600 B/s、下行 TLM 10 Hz（CRC 0，0 丢帧）**；组合键锁存解锁 + 急停 + 三级灯语 |
| **P6** | **姿态闭环** | ✅ **真实 IMU + FreeRTOS 1 kHz 控制环**：串级 PID、混控、电压补偿、机械零点，台架自稳/翻转保护全通过；等首飞 |
| P7 | 首次悬停 | ⬜ 差推力曲线标定 + 低空试飞 |
| **P8** | **安全保护** | ✅ 失控/急停/看门狗/翻转/低压禁止解锁+缓降，均已台架验证（真机待飞） |

### 2026-12-02 完成的关键节点

| # | 事项 | 结果 |
|---|---|---|
| 1 | **GY-521 上机** | 地址 0x68、自稳/翻转保护台架通过；温度改用 MPU6050 公式（26.9 ℃，原公式会读成 11.3 ℃） |
| 2 | **机体迁移 FreeRTOS** | 7 个任务，`ctl` 由 TIM3 通知跑 **1 kHz**（原裸机 845 Hz）；`main.c` 只剩 176 行；`mon` 任务统一喂狗 |
| 3 | **手柄迁移 FreeRTOS** | 同样 7 任务、优先级 7..1、100 fps / 1600 B/s、0 丢帧；IWDG 首次解锁启动（2 s）；#59 修掉 `input` 栈溢出（128→192 字）后实测通过 |
| 4 | **参数掉电保存** | trim / 怠速 / PID / 保护参数写 Flash 第 3 扇区，`python tools\fc.py save`，上电自动恢复 |
| 5 | **LED 灯语定稿（按电机位）** | M1=DS1（nRF51 P0.08）、M2=D2（PC13 红 / PC14 蓝，低有效）、M3=DS2（PB12 蓝）、M4=D1（PA6 蓝心跳 / PA7 红事件） |
| 6 | **有线链路"0 字节"根因** | `i2c_soft` 初始化误清 PB3 的 MODER，打死 UART1 RX；修复后 100 fps |

### 2026-11-24 完成的关键节点

| # | 事项 | 结果 |
|---|---|---|
| 1 | **NRST 干扰修复** | nRF51 固件加 `gpio_out(3,1)` 主动拉高 STM_NRST → **四路 50% 连续 30 秒零复位**（此前 40% 必复位） |
| 2 | **死区标定** | 1S 满电实测：M1/M2 = 80‰、M3 = 150‰（换电机后复标）、M4 = 130‰，已写进 `g_motor_min[]` |
| 3 | **电机转向配对** | 四路各 25% 单转 2 秒，风全朝下 → 转向与桨配对正确 |
| 4 | **LED 灯语定稿** | DS2(PB12) 红灯 = 状态；D1(PA6) 蓝灯 = 心跳；D1 红(PA7) = 事件；PC13/PC14 备份域太暗，弃用 |
| 5 | **硬件详细设计文档** | 新增 [`docs/hardware/hardware-design.md`](docs/hardware/hardware-design.md)（三颗 MCU 的引脚/接口/启动 + 电源 + 功能电路 + 接线 + EMC；2026-11-27 重建后 1263 行） |
| 6 | **两个原理图工具** | `tools/netlist.py`（PDF 网表解析）、`tools/pinmap.py`（坐标法引脚复核） |

### 硬件已知问题（都是板子本身的问题，不是代码）

| 板 | 位置 | 问题 | 影响 |
|---|---|---|---|
| 机体 | R22 | 装成 100Ω（应为 10kΩ） | M2 不转 → **已换好** |
| 机体 | C16 (VCAP1) | 装成 104 (100nF)，应为 **2.2µF** | 内核稳压器余量不足 → **已换 2.2 µF** |
| 机体 | 板载 MPU9250 | I2C 全地址无应答（供电/上拉/地址都正常） | IMU 不可用 → **改用外挂 GY-521（MPU6050）**，烧 `IMU_SOFT=1` 固件 |
| 机体 | NRST | 电机 EMI 拉低（C15 100nF 已有但不够） | **已用 nRF51 主动拉高解决** |
| 手柄 | R1 | 装成 33kΩ（应为 22kΩ） | 发射功率不足 → 已换 22kΩ |
| 手柄 | U1 (nRF24L01) | **VDD_PA 内部断路**（焊盘 1.8V 但功放无输出） | **射频完全出不去** |

> 完整排查过程见 [`docs/log/debug-log.md`](docs/log/debug-log.md)；实测偏差见 [`docs/hardware/pdf-notes.md`](docs/hardware/pdf-notes.md) §5。

### 飞控调试工具（新增）

```powershell
python tools\fc.py status          # 打印飞控全部状态
python tools\fc.py arm / disarm    # 解锁 / 上锁
python tools\fc.py kp 2.5          # 调参数
python tools\fc.py sim 2 50        # 模拟 IMU（没有传感器也能验证）
python tools\fc.py motor 3 200 3   # 单电机测试（N 是 M_N，1~4，没有 0 号）
python tools\fc.py ramp 1000 1400 50 4   # 油门爬升（配电子秤做推力曲线）
python tools\fc.py fly 1000 1300 50 3    # 四路同转（一条连接搞定心跳+油门，防抢探针）
python tools\fc.py wdg 0           # 关看门狗开关（注意：解锁时会无条件重新开，见 docs/software/fc-framework.md 4.7）
python tools\fc.py save            # 把 trim/怠速/PID/保护参数写进 Flash 第 3 扇区（docs/software/config.md）
python tools\fc.py imount 1        # IMU 安装方向：0=芯片朝上 1=绕 X 翻 2=绕 Y 翻 3=绕 Z 转 180°
```

需要 ST-Link 接机体 J1 的 pin3/pin4。

**原理图工具**（不需要硬件）：

```powershell
python tools\netlist.py data\Flying.pdf data\net_flying.txt   # PDF 网表 -> 网络/引脚对照
python tools\netlist.py data\Ctrl.pdf   data\net_ctrl.txt
python tools\pinmap.py data\Flying.pdf 3 U6                   # 坐标法复核引脚表
```

## 电脑上可跑的验证（不需要硬件）

```powershell
python tools\proto.py               # 协议自检：打包/解包/CRC/UART 拆帧
python sim\simulator.py             # 键盘当手柄，交互式模拟飞行
python sim\simulator.py --demo      # 脚本化跑一遍，不用按键，直接看全过程
python tools\pid_step.py --mode rate --sweep   # PID 阶跃响应 + 扫参对比
python tools\log_analyze.py --simulate 0.012   # 日志分析器（先用模拟数据试）
python -m unittest discover -s tests -v        # 21 个用例：状态机/混控/失控保护/电池帧
```

**手柄固件（STM32F103）：**

```powershell
cd firmware\controller
.\build.bat          # 编译（用 CubeIDE 自带的 gcc，不用另装）
.\flash.bat          # 烧录（需要 ST-Link 接 J1）
```

**机体固件（STM32F411）：**

```powershell
cd firmware\drone
.\build.bat
.\flash.bat
```

VS Code 已经配好（插件 + 任务 + F5 调试），见 [`firmware/README.md`](firmware/README.md)。

详细说明见 [`firmware/controller/README.md`](firmware/controller/README.md)。

模拟器的按键：`w/s` 俯仰、`a/d` 横滚、`j/l` 偏航、`i/k` 油门、
`空格` 解锁开关、`t` 起飞、`g` 降落、`x` 急停、`m` 模式、`p` 切断链路、`r` 重置、`q` 退出。

> 模拟器里的 `sim/flight.py` 是**飞控固件的 Python 原型**，写 C 代码时基本可以逐函数翻译。

## 环境

- Windows 10 / PowerShell
- Python 3.8.15（`C:\Users\leben.li\miniconda3`）
- 串口库未装，需要时执行：`python -m pip install pyserial`

## 仓库说明

仓库只提交源码与文档（约 6 MB）。下列大体积参考材料保留在本地、未纳入版本库，规则见 [`.gitignore`](.gitignore)：

| 本地路径 | 内容 | 大小 |
|---|---|---|
| `example2/` | 原设计的 Altium 工程 + SolidWorks 模型 | ~138 MB |
| `data/RoboFly开源…/`、`data/四轴飞机/` | 第三方参考资料包 | ~65 MB |
| `data/media/*.mp4` | 推力/电流测试录像 | ~7 MB |

因此 [`docs/plan/reference-analysis.md`](docs/plan/reference-analysis.md) 里对这些材料的引用在线上点不开，分析结论本身仍可阅读。`firmware/*/build/` 为编译产物，同样不入库。
