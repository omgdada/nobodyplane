# nobodyplane

<p align="center">
  <img src="data/media/drone-hero.jpg" width="430" alt="整机实物：绿色四轴底板 + 透明保护罩 + 2 红 2 黑桨 + USB 调参线">
  <br>
  <a href="https://github.com/omgdada/nobodyplane/releases/tag/v0.1.0"><img src="https://img.shields.io/badge/release-v0.1.0%20(prerelease)-orange" alt="release v0.1.0"></a>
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
| [`docs/README.md`](docs/README.md) | **文档索引**：14 份文档怎么分工、第一次读的顺序、目录结构 |
| [`docs/plan/roadmap.md`](docs/plan/roadmap.md) | **当前状态与 10 个阶段**：现在在哪、还差什么、验收标准（**从这里开始**） |
| [`docs/plan/fc-debug-plan.md`](docs/plan/fc-debug-plan.md) | **执行清单**：阶段 A~H 的逐条任务与验收 |
| [`docs/software/fc-framework.md`](docs/software/fc-framework.md) | **飞控框架**：1kHz 循环、PID、混控、角度环、安全逻辑 + **全部实测验证数据** |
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

## 项目现状（2026-11-30）

> 完整版见 [`docs/plan/roadmap.md`](docs/plan/roadmap.md)。一句话：**软件全部就绪、链路双向打通，只剩 IMU 模块这一件硬件。**

| 阶段 | 内容 | 状态 |
|---|---|---|
| P1 | 两块板"活过来"（烧录/串口/OLED/摇杆/按键/LED） | ✅ |
| P2 | 传感器（MPU9250） | ⛔ **加速度计坏了**（`AY` 恒 +2 g 饱和、`AX` 乱跳，换过 2 颗）→ 等 GY-521 模块，烧 `prebuilt/drone-imu-soft.hex` |
| P3 | 四路电机 + 转向 + 死区 | ✅ M2 已修（R22）、MOS 换 AO3400；统一怠速 200‰；混控符号实测正确；Q2 实测正常 |
| P4 | 无线 | ⛔ 手柄 U1 的 VDD_PA 内部断路，需换芯片（暂用有线） |
| **P5** | **地面端整合（双向）** | ✅ **上行 100.1 帧/秒、下行 TLM 10 Hz（CRC 0）**；组合键锁存解锁 + 急停 + DS3 三级灯语 |
| **P6** | **姿态闭环** | 🟡 软件完成：串级 PID、混控、电压补偿、机械零点、983 Hz 主循环；等真实 IMU |
| P7 | 首次悬停 | ⬜ 依赖 P2 + 推力曲线 |
| **P8** | **安全保护** | ✅ 失控/急停/看门狗/翻转/低压禁止解锁+缓降，均已台架验证（真机待飞） |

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
| 机体 | C16 (VCAP1) | 装成 104 (100nF)，应为 **2.2µF** | 内核稳压器余量不足，**待换** |
| 机体 | 板载 MPU9250 | I2C 全地址无应答（供电/上拉/地址都正常） | IMU 不可用，疑似虚焊 |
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
python -m unittest discover -s tests -v        # 15 个用例：状态机/混控/失控保护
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
