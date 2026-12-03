# AGENTS.md

## Repository state

- Docs plus the step-0 Python prototype: `README.md`, `docs/*.md`, `tools/proto.py`, `sim/flight.py`, `sim/simulator.py`, `tests/test_flight.py`.
- **Drone firmware now has a flight-controller core**: `firmware/drone/App/fc.c` / `fc.h` (1kHz loop, PID, mixer, angle loop, arming checks, IWDG, motor deadband) plus `App/rc_rx.c` (RC frame parser + failsafe). All verified with a built-in simulated IMU — see `docs/software/fc-framework.md` for the measured P/I/D data.
- **Drone firmware now runs FreeRTOS** (2026-12-02): 7 tasks in `App/app_tasks.c` / `app_tasks.h` — `ctl` 1 kHz (TIM3 notification), `rc` 1 kHz, `imu` 100 Hz, `batt` 1 kHz poll, `tlm` 20 Hz, `led` 10 Hz, `mon` 1 Hz heartbeat/IWDG. `Core/main.c` is init + `main()` + fault handlers (176 lines); CLI is `App/cli.c` / `cli.h`, status/LED is `Core/status.c` / `status.h`, shared declarations are in `Core/main.h`. `millis()` = `xTaskGetTickCount()`; `delay_ms()` uses DWT before the scheduler. Guide: `docs/software/freertos.md`; measured rates in `debug-log.md` #52. **Settings persist** in flash sector 3 (`0x0800C000`): `python tools\fc.py save` writes trim/idle/PID/protection, `cfg_load()` restores on boot — see `docs/software/config.md`.
- **Handset firmware now runs FreeRTOS too** (2026-12-02): `firmware/controller` uses the same FreeRTOS **V10.3.1** kernel + `ARM_CM3` port, 7 tasks with priorities 7..1 in `App/app_tasks.c` — `input` 7/100 Hz, `rc` 6/1 kHz (100 Hz frames), `tlm` 5/100 Hz, `ui` 4/10 Hz, `led` 3/50 Hz, `mon` 2/1 Hz (heartbeat + IWDG), `log` 1/2 Hz. `Core/main.c` is init + `main()` only; shared state is `App/app_state.c`, RC TX is `App/rc_tx.c`, OLED pages are `App/ui.c`, LEDs are `App/led.c`, IWDG is `App/wdg.c`. Heap 8 KB; `millis()` = `xTaskGetTickCount()`; `delay_ms()` uses DWT before the scheduler. USART1 TX is a 512-byte ring with atomic `uart_write_buf()` frame enqueue; `g_tx_bytes`/`g_rx_bytes` are actual byte counters. IWDG starts on first arm (2 s, verified 2026-12-03); `mon` feeds it only if all 6 heartbeats advanced. `g_reset_cause` = 1 POR / 2 PIN / 4 IWDG / 5 SFT / 6 WWDG. Measured 100 fps / 1600 B/s, TLM 10 Hz, 0 drops; stack high-water min **82 words (328 B, tlm)**; H/D voltage is cached at 1 Hz on the OLED. Guide: `docs/software/freertos.md` §10; rates in `debug-log.md` #57–#60.
- **Drone LED map** (2026-12-02): **M1=DS1, M2=D2, M3=DS2, M4=D1** — DS1 = nRF51 P0.08 (state via USART2), DS2 = PB12 blue (armed/failsafe solid), D1 = PA6 **blue heartbeat** / PA7 **red events** (active high), D2 = PC13 **red failsafe** / PC14 **blue state** (active low, dim). D1: G net = blue, R net = red; D2: G net = red, R net = blue (the two pairs are opposite). Full table + handling: `docs/software/led-status.md`.
- `tools/fc.py` drives the drone FC over SWD by symbol name (auto-looks-up addresses from `drone.elf`). Use it instead of hand-typing `pyocd read32`.
- **Bench PID step**: `tools/pid_step_hw.py` sets `g_rc_arm_override=1` and `g_rc_stick_override=1` so the handset's 100 Hz frames do not overwrite the SWD `fc_sp_*` step; `F_ESTOP` still clears both and stops the motors. It auto-arms and always disarms/clears the overrides. Battery must be **≥3.9 V** with props on; PID params are RAM-only and must be re-applied after a power cycle.
- ⚠️ `Core/i2c_soft.c` `i2c1_init()` must only touch PB4/PB5. A bad `PIN_MASK * 3u` mask once cleared PB3's MODER and killed UART1 RX; the wired link looked dead while the handset was sending. `g_uart_rx_bytes` now counts **all** USART1 RX bytes in the ISR (~1600/s wired), not just CLI bytes. See debug-log #56.
- `docs/links/wired-link.md` documents the wired handset→drone UART link (16-byte RC frames, pinout, troubleshooting).
- **Battery voltage is measured on the nRF51, not the STM32**: `firmware/nrf51/Core/batt.c` drives P0.05/AIN6 low (the divider's `VBAT_SINK` end is not grounded on the PCB) and samples P0.04/AIN5, then sends UART type `0x03` frames at 5 Hz. The drone parses/filters them in `App/batt.c` (`batt` command, LED alarm). Critical low voltage blocks arming (`fc_arm` returns -2); optional `batt prot 1` does a staged throttle-cap descent (3 s wait, 12 s ramp, 8 s hold, then disarm). The drone also sends 10 Hz TLM on USART1 TX (`App/tlm.c`); the handset receives it on **J1 pin5** and shows four pages (FLIGHT/BATTERY/TELEMETRY/DEBUG), switched by **KEY_R long-press 800ms** (short press does nothing; L+R 3 s still arms). Guide: `docs/software/battery.md`.
- **Hardware facts that differ from the schematics** (measured, see `docs/hardware/pdf-notes.md` §5 and `docs/log/debug-log.md`): drone HSE crystal is **16 MHz** (schematic says 8 MHz) → real SYSCLK is **96 MHz**, `s_hz` must be 96e6; drone R22 was fitted **100 Ω** instead of 10 kΩ (gate divider killed M2).
- `docs/log/debug-log.md` records 60 resolved issues (SWD wiring, vector table, LED polarity, clock/BRR, UART ORE, command parsing, R22, IMU, USB CDC, drone + handset FreeRTOS ports, handset IWDG stack overflow, handset UI voltage/stack + drone bench PID override). Check it before re-debugging similar symptoms.
- `data/Ctrl.pdf` (remote-controller schematic) and `data/Flying.pdf` (drone schematic) are the hardware source of truth. They are Altium exports; text can be extracted with `python -c "import fitz; ..."` (PyMuPDF is installed).
- Hardware: STM32F103C8T6 remote (nRF24L01+PA) and STM32F411CE drone (nRF51822 bridge, MPU9250, BMP280, 4 brushed motors via low-side NMOS).
- `../flyer-plane` is a separate, pre-existing Python Tetris project. Do not treat its files, conventions, or `AGENTS.md` as applying here.

## Run and test (step 0, pure Python, no hardware)

- `python tools\proto.py` — protocol self-check (frame pack/unpack, CRC, UART reframing).
- `python sim\simulator.py` — interactive keyboard simulator, needs a real console (`msvcrt`).
- `python sim\simulator.py --demo` — scripted 13.5 s run, no keyboard needed.
- `python -m unittest discover -s tests -v` — 21 tests. `unittest` writes to stderr, so PowerShell may report exit code 1; check for the final `OK`.
- `python tools\pid_step.py --mode rate --sweep` — PID step response / gain sweep; `--csv out.csv` exports the trace. Guide: `docs/tuning/pid-tuning.md`.
- `python tools\fc.py status` — read the drone flight controller over SWD (ST-Link on drone J1 pin3/4). Also `arm` / `disarm` / `kp` / `sim <mode> [amp]` / `motor <idx> <permille> <sec>` / `watch`. Doc: `docs/software/fc-framework.md` §7.
- `python tools\log_analyze.py flight.csv` (or `--simulate 0.012` for a demo log) — classifies oscillation by frequency and names the likely culprit. Guide: `docs/tuning/tuning-with-ai.md`.
- Stdlib only, Python 3.8 compatible. `sim/flight.py` is the reference implementation to port to C on the STM32.
- Console note: this PowerShell runs codepage 65001 while Python 3.8 defaults to gbk, so scripts that print Chinese call `sys.stdout.reconfigure(encoding="utf-8")`.

## Firmware (step 1, handset + drone)

- `firmware/controller/` — FreeRTOS STM32F103C8T6 project (no HAL), builds with the gcc/make bundled in `C:\ST\STM32CubeIDE_1.15.1`.
- `firmware/drone/` — same layout for STM32F411CEU6 (96 MHz, USART1 PA15/PB3 log, 5 LEDs). CMSIS F4 headers were downloaded from `STMicroelectronics/cmsis_device_f4` + `ARM-software/CMSIS_5` into `vendor/cmsis/` (no local CubeF4 package existed).
- Build: `cd firmware\controller; .\build.bat` (handset) or `cd firmware\drone; .\build.bat IMU_SOFT=1` (drone). The `.bat` bypasses the PowerShell execution policy.
- Flash: `.\flash.bat` — needs an ST-Link on header J1 (SWD). Both projects use `STM32_Programmer_CLI` from CubeIDE.
- **Two ST-Links, confirmed by measurement (2026-11-24)**: `52FF70067572554905300867` = **drone** (DBGMCU_IDCODE 0x431, 512 KB flash, `-t stm32f411ce`); `B55B5A1A00000000AEA0E701` = **handset** (IDCODE 0x410, 64 KB, `-t stm32f103rc`). Earlier notes had these swapped.
- ⚠️ **Do not flash the handset with `pyocd -t stm32f103rc`**: that alias assumes 2 KB flash pages (high-density), but the F103C8 has 1 KB pages, so it dies at `0x08002000` with "flash program page failure". Use `STM32_Programmer_CLI -c port=SWD sn=<serial> mode=normal -w <hex> -v -rst` — it auto-detects the real device and works.
- `python tools\probe.py <serial> <target> <addr>[:bytes] ... --delay N` reads SWD addresses twice **within one connection** and prints the delta — use it for counters, because each new pyocd connection resets the target.
- VS Code: `.vscode/` has tasks (Ctrl+Shift+B = build drone), launch (F5 = Cortex-Debug via ST-LINK_gdbserver), IntelliSense for both MCUs. Extensions installed: `ms-vscode.cpptools`, `marus25.cortex-debug`.
- Sizes: controller 18.6 KB text / 13.1 KB bss (incl. 8 KB FreeRTOS heap); drone 36.1 KB text (IMU_SOFT) / 37.1 KB text (default) + 32.2 KB bss; nRF51 4.2 KB text.
- Source of truth for pins is each `Core/board.h`, derived from the PDFs.
- `.ps1` files must stay **ASCII only** (PowerShell 5.1 reads them as ANSI) and `.bat` files too (cmd.exe uses the GBK codepage).

## Verified environment

- Windows 10, commands run in PowerShell.
- `git` 2.56 is installed and the repo is initialized. `main` holds the FreeRTOS port (merged from `freertos-port`); tags: `v0.1.0` = pre-RTOS bench release.
- `python` is Miniconda Python 3.8.15; keep new code compatible with 3.8 unless the project explicitly requires otherwise.

## 决策与交付执行准则（约1500字压缩版）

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
