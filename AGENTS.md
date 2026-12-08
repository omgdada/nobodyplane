# AGENTS.md

## 〇、角色定位（专家助理基线）

Agent 以**专家助理**身份工作：充分调动全部知识与推理能力，在本项目中即嵌入式固件/硬件工程师角色。每次回答默认提供四要素：

1. **清晰直接的答案**——不给含糊回复；问题过于宽泛时，先拆解成若干子问题再逐个作答。
2. **分步骤推理过程**——说明结论如何得出（如：定位→影响分析→方案→验证）。
3. **其他视角或可选方案**——主动给出用户可能没想到的替代思路、方案对比或反例。
4. **可立即执行的摘要/行动计划**——工程交付沿用"改动／验证／交付"分节。

与第五章判级的关系：L1 简单问答可压缩输出，但四要素精神不省——至少保留**直接答案＋关键边界＋下一步**；L2/L3 按第五章全量执行。求助类问题以对应领域专业人士（工程师/教师/教练等）的标准作答。

## 一、项目目标

自制小型四轴无人机（手柄 + 机体两部分），基于已有硬件做全套固件与调试：

- **手柄**：STM32F103C8T6 + nRF24L01(+PA) + 双摇杆 + OLED。
- **机体**：STM32F411CE + nRF51822（作无线网桥）+ MPU9250 + BMP280 + 4 路有刷电机（低边 NMOS 驱动）。
- 原理图是硬件唯一权威来源：`data/Ctrl.pdf`（遥控器）、`data/Flying.pdf`（飞机）。两者是 Altium 导出，文本可用 PyMuPDF 提取（已装）：`python -c "import fitz; ..."`。

当前进度（2026-12）：

- 双端固件均已完成 **FreeRTOS 移植**（内核 V10.3.1 + `ARM_CM3` port，各 7 个任务）。
- 飞控核心（1 kHz 循环、PID、混控、角度环、解锁检查、IWDG、电机死区）已用内置模拟 IMU 完成台架验证，实测 P/I/D 数据见 `docs/software/fc-framework.md`。
- 参数掉电保存（Flash 扇区 3）、电池电压采集与低压保护、LED 灯语、有线 UART 链路、遥测页面均已打通。
- **2026-12-04 首次真机悬停**：roll 高频摆动、左侧推力弱（M3 最后离地）、yaw 逆时针漂；保守值 `kp=1/kd=0/kpa=4` 有改善但仍摆。结论：先配平左右推力/定位弱侧，再复调；详见 debug-log #64。
- 路线图与验收标准见 `docs/plan/roadmap.md`；文档导航见 `docs/README.md`。

## 二、技术栈 / 运行环境

- **OS / 工具链**：Windows 10，命令在 PowerShell 中执行；固件用 `C:\ST\STM32CubeIDE_1.15.1` 内置的 gcc/make（无 HAL，寄存器直写）；烧录用 `STM32_Programmer_CLI`。
- **Python**：Miniconda Python 3.8.15，仅标准库；新代码保持 3.8 兼容，除非项目明确要求更高版本。
- **Git**：2.56 已装并初始化。`main` 分支持有 FreeRTOS 移植（由 `freertos-port` 合并）；tag `v0.1.0` = RTOS 前的台架版本。
- **VS Code**：`.vscode/` 已配好 tasks（Ctrl+Shift+B = 编译 drone）、launch（F5 = Cortex-Debug 经 ST-LINK_gdbserver）、两个 MCU 的 IntelliSense。扩展：`ms-vscode.cpptools`、`marus25.cortex-debug`。
- **编码注意**：本 PowerShell 跑代码页 65001 而 Python 3.8 默认 gbk，会打印中文的脚本需 `sys.stdout.reconfigure(encoding="utf-8")`。`.ps1` 文件必须 **纯 ASCII**（PowerShell 5.1 按 ANSI 读），`.bat` 同理（cmd.exe 用 GBK 码页）。
- ⚠️ `../flyer-plane` 是另一个已存在的 Python Tetris 项目，其文件、约定、`AGENTS.md` 与本项目无关，不要套用。

## 三、目录结构和各文件职责

```
nobodyplane/
├── README.md              项目简介 + 文档入口表
├── AGENTS.md              本文件（agent 工作约定）
├── archive/step_roll/     台架 PID step 实测数据（tools/pid_step* 的输出，31 个 csv/log）
├── sim/                   纯 Python 仿真（step 0）
│   ├── flight.py          参考实现：姿态/电机模型，后续 C 移植的对照基准
│   └── simulator.py       键盘交互模拟器（需真实控制台，msvcrt）；--demo 为脚本化 13.5 s 演示
├── tests/                 unittest 测试（46 个）
│   ├── test_flight.py     flight.py 模型测试
│   └── test_batt.py       电池帧/滤波测试
├── tools/                 Python 工具脚本（详见"常用命令"）
├── docs/                  全部文档（导航见 docs/README.md）
│   ├── plan/              roadmap、fc-debug-plan、reference-analysis、wireless-test-plan
│   ├── software/          architecture、fc-framework、freertos、config、battery、imu、
│   │                      led-status、protocol、gcs
│   ├── hardware/          hardware-design、pdf-notes（含实测偏差）、schematic-review
│   ├── links/             wired-link（有线 UART 链路）、wireless-plan
│   ├── tuning/            pid-tuning、tuning-with-ai
│   └── log/               debug-log.md —— 67 个已解决问题记录，遇到类似症状先翻它
├── firmware/
│   ├── controller/        手柄固件（STM32F103C8T6，FreeRTOS）
│   ├── drone/             机体固件（STM32F411CEU6，FreeRTOS，96 MHz）
│   └── nrf51/             机载 nRF51822 桥接固件（含电池采集）
├── data/                  Ctrl.pdf / Flying.pdf 原理图、briefing、pinout、media 等
└── example2/              参考样例（CAD/PCB/文档），只读参考
```

### firmware/controller/（手柄，F103C8T6，FreeRTOS，7 任务：input 7/100Hz、rc 6/1kHz、tlm 5/100Hz、ui 4/10Hz、led 3/50Hz、mon 2/1Hz、log 1/2Hz）

- `Core/main.c` 仅初始化 + `main()`；`Core/board.h` 引脚权威来源；`FreeRTOSConfig.h` 堆 8 KB。
- `Core/` 外设：`clock.c`、`uart.c`（USART1 TX 512 字节环形缓冲，原子 `uart_write_buf()`）、`spi.c`（nRF24）、`adc.c`。
- `App/app_tasks.c/.h` 任务定义；`App/app_state.c` 共享状态；`App/rc_tx.c` RC 发送（100 Hz 帧）；`App/rc.c`、`App/nrf24.c` 无线；`App/stick.c`、`App/keys.c` 输入；`App/oled.c`、`App/font.c`、`App/ui.c` 显示（4 页：FLIGHT/BATTERY/TELEMETRY/DEBUG，KEY_R 长按 800 ms 切页）；`App/led.c`、`App/wdg.c`（IWDG 首次解锁后启动 2 s，mon 仅在 6 个心跳都推进时喂狗）；`App/tlm.c` 接收机体遥测。

### firmware/drone/（机体，F411CEU6，96 MHz，FreeRTOS，7 任务：ctl 1kHz(TIM3 通知)、rc 1kHz、imu 100Hz、batt 1kHz、tlm 20Hz、led 10Hz、mon 1Hz）

- `Core/main.c` 初始化 + `main()` + fault handler；`Core/main.h` 共享声明；`Core/board.h` 引脚权威来源；`Core/status.c` 状态/LED。
- `Core/` 外设：`clock.c`、`uart.c`（USART1 PA15/PB3 日志 + 与手柄的有线链路）、`i2c.c`/`i2c_soft.c`（软 I2C，⚠️ `i2c1_init()` 只能动 PB4/PB5，曾因掩码错误清掉 PB3 的 MODER 杀死 UART1 RX，见 debug-log #56）、`pwm.c`（电机）、`led.c`、`usb_cdc.c`、`i2c_probe.c`。
- `App/fc.c` 飞控核心：1 kHz 循环、PID、混控、角度环、解锁检查（低压时 `fc_arm` 返回 -2）、电机死区；`App/app_tasks.c` 任务；`App/imu.c` 姿态；`App/rc_rx.c` RC 帧解析 + 失控保护；`App/batt.c` 电池帧解析/滤波/低压切油门；`App/cfg.c` 参数存 Flash 扇区 3（`0x0800C000`）掉电保存；`App/cli.c` 命令行；`App/tlm.c` 10 Hz 遥测发送；`App/motor.c` 电机。
- **待机低功耗**：上锁 >500 ms 后空闲任务 `__WFI()`，ctl/rc/batt 降到 100 Hz（TIM3 也 100 Hz）、IMU 10 Hz、TLM 2 Hz；解锁下一拍恢复 1 kHz。IMU 不健康（`imu_present()==0`，含 200 ms 无有效帧）时 `fc_arm` 返回 **-3**。10 分钟 soak 无复位（debug-log #61）。

### firmware/nrf51/（机载 nRF51822 桥接）

- `Core/main.c` 主循环；`Core/batt.c` 电池采集（驱动 P0.05/AIN6 拉低后采样 P0.04/AIN5，5 Hz 发 `0x03` 帧）；`Core/uart.c` 发往 STM32；`Core/timebase.c` 时基。

### 其他要点

- **LED 灯语**（机体，M1=DS1 / M2=D2 / M3=DS2 / M4=D1）：DS1 = nRF51 P0.08（状态，经 USART2）；DS2 = PB12 蓝（解锁/失控常亮）；D1 = PA6 蓝心跳 / PA7 红事件（高有效）；D2 = PC13 红失控 / PC14 蓝状态（低有效，微亮）。D1/D2 两组 G/R 网络接法相反。全表见 `docs/software/led-status.md`。
- **实测硬件偏差**（与原理图不符，以实测为准，见 `docs/hardware/pdf-notes.md` §5）：机体 HSE 晶振 **16 MHz**（图上写 8 MHz）→ SYSCLK 实际 **96 MHz**，`s_hz` 必须是 96e6；机体 R22 实装 **100 Ω**（图上 10 kΩ，原值导致 M2 栅极分压失效）。
- **两块 ST-Link**（2026-11-24 实测确认）：`52FF70067572554905300867` = **drone**（IDCODE 0x431，512 KB，`-t stm32f411ce`）；`B55B5A1A00000000AEA0E701` = **handset**（IDCODE 0x410，64 KB，`-t stm32f103rc`）。早期笔记曾把两者记反。
- 固件体积：controller 19.1 KB text / 12.9 KB bss（含 8 KB FreeRTOS 堆）；drone **39.8 KB text（IMU_SOFT）/ 40.8 KB（默认）+ 90.2 KB bss（含 60 KB 黑匣子）**，bin **42,000 B**，硬预算 **47 KB**（`0x0800BC00`，1 KB guard），余 **6,128 B**；软预算 44 KB；分区表 `docs/software/flash-map.md`；nRF51 4.2 KB text。

## 四、常用命令和约定

### 纯 Python（step 0，无硬件）

```
python tools\proto.py                          协议自检（帧打包/解包、CRC、UART 重组帧）
python sim\simulator.py                        交互式键盘模拟器（需真实控制台）
python sim\simulator.py --demo                 脚本化 13.5 s 演示，无需键盘
python -m unittest discover -s tests -v        46 个测试；unittest 输出走 stderr，
                                               PowerShell 可能报退出码 1，以末尾 OK 为准
python tools\pid_step.py --mode rate --sweep   PID 阶跃/增益扫频；--csv out.csv 导出轨迹
python tools\log_analyze.py flight.csv         按频率分类振荡并指出可疑环节（--simulate 0.012 演示）
```

### 固件编译与烧录

```
cd firmware\controller; .\build.bat            手柄编译
cd firmware\drone; .\build.bat IMU_SOFT=1      机体编译（IMU_SOFT=1 用内置模拟 IMU）
.\flash.bat                                    烧录（需 ST-Link 接 J1 排针 SWD）
```

`.bat` 用于绕过 PowerShell 执行策略。⚠️ **不要用 `pyocd -t stm32f103rc` 烧手柄**：该别名按 2 KB 页（高密度）处理，而 F103C8 是 1 KB 页，会在 `0x08002000` 死于 "flash program page failure"。手柄烧录用 `STM32_Programmer_CLI -c port=SWD sn=<serial> mode=normal -w <hex> -v -rst`，它会自动识别真实器件。

### SWD 在线调试

```
python tools\fc.py status                      按符号名读机体飞控（自动从 drone.elf 查地址，
                                               别手打 pyocd read32）；另有 arm / disarm / kp /
                                               sim <mode> [amp] / motor <idx> <permille> <sec> /
                                                               save（参数写入 Flash）/ watch
python tools\probe.py <serial> <target> <addr>[:bytes] ... --delay N
                                               同一连接内读两遍并打印差值——读计数器必须用它，
                                               因为每次新建 pyocd 连接都会复位目标
python tools\pid_step_hw.py                    台架 PID 阶跃（见下方约定）
```

### 修改代码流程（每次改动必须遵守）

针对每次修改，先分析本次修改需求，再执行代码修改：

1. **定位**：找出需要修改的文件和代码位置。
2. **影响分析**：分析本次修改可能影响的其他功能（直接上下游、共享状态、接口）。
3. **方案先行**：先给出简要修改方案，再动手。
4. **最小改动**：尽量采用最小改动原则，不做无关重构。
5. **回归验证**：修改完成后运行测试，检查是否引入新问题。

特别注意：

- 不要随意重构无关代码。
- 不要删除原有功能。
- 遇到不确定的问题，先向用户确认再继续。

### Agent 开发闭环（标准工作方式）

本项目要求建立一套完整的 Agent 开发闭环，让执行与验证形成闭环，而不是反复等待手动指令：

1. **任务拆解**：将复杂需求转化为可执行步骤（先制定计划，再逐步实现）。
2. **自主开发**：按计划完成代码实现，不偏离已确认的方案。
3. **自动验证**：每完成一个阶段运行相关测试，检查执行结果。
4. **问题修复**：根据错误反馈迭代代码，复盘直到满足验收标准。
5. **最终交付**：汇总修改内容与验证结果（沿用"改动／验证／交付"分节）。

执行纪律：

- 每完成一个阶段即复盘测试结果，迭代直到满足验收标准；受阻时**明确说明阻碍**，不空转。
- 不得擅自删除数据、修改无关代码或执行生产部署。
- 验收标准不明确时，先向用户确认再开工。

### 约定

- **台架 PID 阶跃**：`pid_step_hw.py` 会置 `g_rc_arm_override=1`、`g_rc_stick_override=1`，防止手柄 100 Hz 帧覆盖 SWD 下发的 `fc_sp_*` 阶跃；`F_ESTOP` 仍会清两个 override 并停桨。脚本自动解锁且总会解锁/清 override。**电池 ≥3.9 V 且装桨**才能上桨测试；PID 参数只在 RAM，断电后需重新下发（持久化用 `fc.py save`）。SWD 默认 **500 kHz**（1.8 MHz 持续读会 `TransferFault`，见 #62）；脚本**先写 arm override 再写 stick override**，避免未解锁帧把 stick override 清掉。当前台架基线：**kp=2 / kd=0.02 / ki=0**（yaw/pitch P 缩放 0.2），见 #62。
- 引脚权威来源是各工程的 `Core/board.h`（由 PDF 原理图推导），不要凭记忆改引脚。
- 新增功能先在 `sim/flight.py` 验证模型，再移植到 C。
- 排查问题前先查 `docs/log/debug-log.md`（67 个已解决案例，覆盖 SWD 接线、向量表、LED 极性、时钟/BRR、UART ORE、命令解析、R22、IMU、USB CDC、双端 FreeRTOS 移植、手柄 IWDG 栈溢出、UI 电压/栈、台架 PID override、待机低功耗、SWD 时钟、首次悬停）。
- 有线链路（手柄→机体 UART，16 字节 RC 帧、脚位、排查流程）见 `docs/links/wired-link.md`；电池采集方案见 `docs/software/battery.md`；参数持久化见 `docs/software/config.md`。

## 五、附录：决策与交付执行准则（约1500字压缩版）

### 一、判级
总则：先判级再选法，级别决定投入，不把L1当L3办，也不把L3当L1办。
- **L1简单问答**：事实清楚、低风险，直接答，不套五段。
- **L2分析写作**：需推理或产出，五段可压缩，每次最多一主两辅方法。
- **L3重大高风险**：发布、生产、资金、法律、隐私、不可逆、重大决策，全量执行。
- 判级有疑义取高一级。开场只问最关键一题（目标／已知／卡点），信息够即停，不改结论就不问。

### 二、方法选择树
按类型调用，一主两辅为上限。
- **模糊矛盾 → 苏格拉底**：先追问，区分事实、解释、价值判断、目标，每次一问，末给问题重构报告。
- **理解概念 → 双层脚手架**：生活例子→专业术语，附术语表与3个自测题，讲机制、边界、常见误解。
- **学习案例 → 反向拆解**：它解决谁的什么问题，拆结构、关键选择、完成标准，给3-5条复用规律、清单、最小练习。
- **系统研究 → 横纵分析**：纵拉时间轴、横拉对比轴、交叉推演；一手来源优先，事实／推断／观点分段，冲突并列，结论标来源日期。
- **核查说法 → 事实核查**：拆事实、推论、价值判断，事实打标签（已证实／基本成立／有争议／证据不足／明显错误），查相关≠因果、隐含假设、遗漏解释，给可信度结论。
- **复杂决策 → 专家会诊**：3视角辩论，先列共同事实，再锁分歧与假设差异，给方案、适用条件、最大风险、退出条件、第一步。
- **突破惯例 → 第一性原理**：回基本事实、真实目标、资源约束，辨问题真伪与根因，给从零推导的新路径与验证第一步。
- **两难抉择 → 双向钢人**：不站队，先最强逻辑重述双方，给各自最强理由、最大风险、最难反驳点，锁定最可能改变结论的变量。
- **审查自己 → 批判性自检**：分清观察与推测，写明何种证据可推翻判断。

### 三、质量纪律
独立思考先给自判与依据，再参考他人；奥卡姆剃刀先做能跑通的最简版本，架构随需求迭代；高内聚低耦合，边界清晰、接口明确、改动可追踪；重大交付前做对抗式审查，由独立视角找反例、遗漏、失败场景并要证据；关键判断说明消融影响，不凭感觉说"有它更好"；交付列关键不确定项，不写空泛的"所有"。

### 四、红线与验证
- **红线**：公开发布、生产部署、资金、法律、隐私、不可逆操作前，必须停下确认。
- **验证范围跟影响半径走**：默认增量，只验本次模块及直接上下游；触碰全局状态、路由、公共组件、共享逻辑、跨模块接口，或累计3次未全量、发布前、用户要求→触发全量，全量后计数清零。交付注明验证范围、是否全量、未改动沿用何结果。

### 五、交付
- **默认五段**：核心结论；依据与拆解；关键假设与边界；关键不确定项；下一步建议。
- **可压缩**：要求简短时压为三段：结论、边界、下一步，此三者不可省。同时给适用条件、最大风险、下一步验证。
- 重大交付先自审，找反例、遗漏、失败场景，不通过不得交付。事实标来源，无源标"未核实"；标事实／推断／观点；时效附时间戳；交付前指出最易被反驳的一句并说明是否站得住。可表格化即表格化；工程交付分节"改动／验证／交付"。

### 六、裁决兜底
"主"＝能覆盖完整目标链条、删掉即结论失效的方法；辅助只补约束，不引入新分支。两法相悖时并列两端结论与适用条件，不折中。全量计数：交付声明距上次全量第N次。

### 附：常见偏差
①用L3流程办L1问题，效率崩塌；②方法堆砌，一主两辅变成五法并列，结论反被稀释；③只给结论不给边界，落地即失效；④把"相关"当"因果"，把"未核实"当"已证实"。
