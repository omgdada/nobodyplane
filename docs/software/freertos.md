# FreeRTOS 任务结构（机体 + 手柄）

> 最后更新：2026-12-03  
> 适用：`firmware/drone`（STM32F411CEU6，96 MHz）、`firmware/controller`（STM32F103C8T6，72 MHz）  
> 相关：`Core/FreeRTOSConfig.h`、`Core/main.c`、`vendor/freertos/`

---

## 1. 为什么改

原来是**单主循环**：1 kHz 控制、100 Hz IMU、20 Hz 地面站、10 Hz 遥测、串口/CLI
全部挤在一个 `for(;;)` 里。任何一块变慢（日志、I2C、命令解析）都会直接拖慢控制环。

改成 FreeRTOS 后：

| 收益 | 说明 |
|---|---|
| 控制环独立 | 1 kHz 控制任务优先级最高，不被日志/遥测阻塞 |
| 多速率解耦 | IMU 100 Hz、遥测 20 Hz、LED 10 Hz 各自按周期跑 |
| 故障隔离 | 某个任务卡死 → 心跳停 → 看门狗复位整机 |
| 可扩展 | 以后加日志、SD 卡、GCS 参数面板不用再改主循环 |

> **没有改**：`fc.c`、`imu.c`、`batt.c`、`tlm.c`、`rc_rx.c`、`uart.c` 的控制逻辑；
> 它们仍然是被任务调用的普通函数。RTOS 只负责“什么时候调用”。

### 1.1 文件结构（2026-12-02 拆分）

| 文件 | 内容 |
|---|---|
| `Core/main.c` | 时钟/外设初始化 + `main()` + fault handlers（176 行） |
| `Core/main.h` | `kConn` / `s_stop_at` / `g_led_red_en` / I2C/IMU 诊断全局 |
| `App/cli.c` / `cli.h` | 命令行解析、`print_status()`、`gcs_tick()`、`cli_feed/cli_tick` |
| `App/cfg.c` / `cfg.h` | Flash 参数保存（trim/idle/PID/保护），见 `config.md` |
| `Core/status.c` / `status.h` | 状态灯、自检、复位原因、`status_init/tick/selftest` |
| `App/app_tasks.c` | 7 个任务 + TIM3 ISR + FreeRTOS hooks |
| `App/app_tasks.h` | `app_tasks_start()` 与 7 个心跳计数器的 `extern` |
| `Core/FreeRTOSConfig.h` | 内核配置（优先级、tick、堆、中断优先级） |
| `vendor/freertos/` | FreeRTOS 内核 + `ARM_CM4F` 端口 + `heap_4` |

> 三块板（drone / controller / nrf51）里，除 `main.c` 外的每个 `.c` 都有同名 `.h`。
> `i2c.c` 和 `i2c_soft.c` 是同一个 `i2c.h` 接口的两个后端；`i2c_soft.h` 只用于
> 1:1 配对并说明当前用的是软件 I2C。

---

## 2. 任务表

| 任务 | 优先级 | 周期 | 栈（字） | 工作 |
|---|---|---|---|---|
| `ctl` | **7**（最高） | **1 kHz**（TIM3 通知） | 512 | `fc_step()`、`motor_tick()`、定时停桨 |
| `rc` | 6 | 1 kHz（`vTaskDelay(1)`） | 512 | USART1 收字节、RC 帧解析、CLI、`rc_rx_tick()` |
| `imu` | 5 | **100 Hz**（`vTaskDelayUntil 10ms`） | 384 | `imu_update(0.01)`（软件 I2C PB4/PB5） |
| `batt` | 4 | 1 kHz 轮询（实测 ~716 Hz） | 384 | `batt_tick()`，排空 USART2 电池帧 |
| `tlm` | 3 | 20 Hz | 384 | `gcs_tick()`、`tlm_tick()`、5 Hz 调试打印 |
| `led` | 2 | 10 Hz | 256 | `led_status_tick()`、`selftest_tick()` |
| `mon` | 1 | 1 Hz | 256 | 检查 6 个任务心跳；全部存活才 `wdg_kick()` |
| idle | 0 | — | 128 | FreeRTOS 空闲任务 |

优先级数值越大越高；`configMAX_PRIORITIES = 8`。

---

## 3. 时基

| 时基 | 谁用 | 说明 |
|---|---|---|
| **SysTick 1 kHz** | FreeRTOS 调度 | `configTICK_RATE_HZ=1000`；`millis()` 直接返回 `xTaskGetTickCount()` |
| **TIM3 1 kHz** | 控制任务通知 | 96 MHz / 96 = 1 MHz，ARR=999；ISR 里 `vTaskNotifyGiveFromISR()` |
| **DWT 周期计数器** | 初始化阶段的 `delay_ms()` | 调度器启动前 SysTick 还没跑，不能用 `millis()` |

> F411 **没有 TIM6/TIM7**（`stm32f411xe.h` 里也没有定义），所以用空闲的 **TIM3**。
> TIM2/TIM4 仍然是电机 PWM。

---

## 4. 中断优先级

| 中断 | 优先级 | 能否调 FreeRTOS API |
|---|---|---|
| USART1 / USART2 | 1 | ❌ 只填环形缓冲 |
| TIM3（1 kHz） | **5**（= `configLIBRARY_MAX_SYSCALL_INTERRUPT_PRIORITY`） | ✅ `vTaskNotifyGiveFromISR` |
| SysTick | 15 | ✅ 内核使用 |

规则：只有数值 **≥ 5** 的 ISR 才能调 `...FromISR()`；USART 的 1 比 5 高，不能调。

---

## 5. 共享数据

目前没有用互斥量，沿用原来的 `volatile` 全局变量：

| 数据 | 写者 | 读者 | 说明 |
|---|---|---|---|
| `fc_sp_*` | `rc`（CLI）/ `fc` | `ctl` | 32 位对齐写，单周期原子 |
| RC 帧 | `rc` | `ctl` | `rc_rx_tick()` 更新 |
| 电池 | `batt` | `ctl` / `tlm` | 32 位/结构体，读多写少 |
| `g_hb_*` | 各任务 | `mon` | 心跳计数 |

> 如果以后加 64 位/结构体共享，再引入 `xSemaphore` 或双缓冲。

---

## 6. 看门狗

- IWDG 仍然只在**解锁后**启动（`wdg_kick()` 里判断）。
- `mon` 任务每秒检查一次：`ctl/rc/imu/batt/tlm/led` 六个心跳都必须变化；
  有一个没变就**不喂狗**，约 1 秒后 IWDG 复位整机。
- 控制任务卡死、IMU 任务卡死、RC 任务卡死都会触发复位，避免“电机一直转”。

### 6.1 待机低功耗（2026-12-04）

上锁超过 500 ms 后自动进入低功耗：

| 任务 | 解锁 | 上锁 |
|---|---|---|
| `ctl` / `rc` / `batt` | 1 kHz | **100 Hz**（TIM3 也降到 100 Hz） |
| `imu` | 100 Hz | **10 Hz**；IMU 拔线/全 0 时 **1 Hz** 重试 `imu_init()` |
| `tlm` | 20 Hz | **2 Hz** |
| `led` / `mon` | 不变 | 不变 |

- 空闲任务 `vApplicationIdleHook()` 执行 `__WFI()`，CPU 在 tick/中断之间睡眠。
- 解锁时 `ctl` 任务检测到 `g_fc_state=1`，下一拍恢复 1 kHz（≤10 ms）。
- `g_lp_mode=1` 表示低功耗生效，SWD 可读。
- IMU 不健康（`imu_present()==0`，含 **200 ms 无有效帧**）时 `fc_arm` 返回 **-3**，禁止解锁；插回后自动恢复。
- 回滚：把 `App/app_tasks.c` 里的 `USE_STANDBY_LOW_POWER` 改为 0（或在 `C_DEFS` 加 `-DUSE_STANDBY_LOW_POWER=0`）后重新编译即可恢复原频率。
- 上锁时 `fc.py status` 的“1kHz 循环”显示 ~100/s，属正常。
- 设计/计划：`docs/superpowers/specs/2026-12-04-drone-standby-power-design.md`、`docs/superpowers/plans/2026-12-04-drone-standby-power.md`。

---

## 7. 构建与烧录

```powershell
cd firmware\drone
.\build.bat clean
.\build.bat IMU_SOFT=1
```

或直接：

```powershell
make clean
make IMU_SOFT=1
```

烧录（指定探针，避免两个 ST-Link 选错）：

```powershell
STM32_Programmer_CLI -c port=SWD sn=52FF70067572554905300867 mode=normal freq=1000 `
  -w firmware\drone\build\drone.hex -v -rst
```

FreeRTOS 源码在 `vendor/freertos/`，来自本机 STM32Cube F1 包的 `Source/`
（内核 + `portable/GCC/ARM_CM4F` + `heap_4.c`），不依赖网络。

---

## 8. 实测（2026-12-02，`IMU_SOFT=1`）

| 计数器 | 增量 / 秒 | 期望 | 判断 |
|---|---|---|---|
| `g_fc_loops` | **1021** | 1000 | ✅ 控制环 1 kHz |
| `g_hb_ctl` | **1023** | 1000 | ✅ |
| `g_hb_rc` | **1023** | 1000 | ✅ |
| `g_hb_imu` | **102** | 100 | ✅ |
| `g_hb_batt` | **716** | 1000 | ⚠️ 被高优先级任务挤压，但足够排空 USART2（电池帧 5 Hz） |
| `g_hb_tlm` | **52** | 50 | ✅ |
| `g_hb_led` | **103** | 100 | ✅ |

> 第一次把 `imu_update()` 放在控制任务里，控制环只有 **845 Hz**：
> 软件 I2C 每次约 1.5 ms，把 1 kHz 通知吃掉了一部分。
> 把 IMU 拆成独立 100 Hz 任务后回到 **1 kHz**。这是本次移植最关键的一条。

---

## 9. 已知限制 / 下一步

| 项 | 状态 |
|---|---|
| 栈高水位 | 未测；`configCHECK_FOR_STACK_OVERFLOW=2` 已开，溢出会进 hook |
| 堆 | `configTOTAL_HEAP_SIZE=24 KB`；任务创建成功，余量未打印 |
| 看门狗实测 | 未做“故意卡任务”验证 |
| 电池 | 当前 2.6 V，BOR 复位过；**充电后才能做电机测试** |
| 控制 dt | 现在精确 1 kHz（原来 ~954 Hz），PID 增益可能需要微调 |
| 手柄 | ✅ 已改，见 §10 |
| nRF51 | 未改，仍是裸机 |

---

## 10. 手柄（2026-12-02 迁移）

> 适用：`firmware/controller`（STM32F103C8T6，72 MHz）  
> 内核：FreeRTOS **V10.3.1** + `portable/GCC/ARM_CM3`（和机体同一版本）  
> 配置：`Core/FreeRTOSConfig.h`；堆 **8 KB**；`configMAX_PRIORITIES = 8`

### 10.1 文件结构

| 文件 | 内容 |
|---|---|
| `Core/main.c` | 时钟 / GPIO / 外设初始化 + `main()`；不再有主循环 |
| `Core/FreeRTOSConfig.h` | 72 MHz、1 kHz tick、8 KB 堆、CM3 中断优先级 |
| `Core/clock.c` | `millis()` = `xTaskGetTickCount()`；调度前 `delay_ms()` 用 DWT |
| `Core/uart.c` | USART1 RX/TX 环形缓冲；TX 中断发送；`uart_write_buf()` 原子入队 16 字节帧 |
| `App/app_tasks.c` | `input` / `tlm` / `log` / `mon` + 任务创建 + FreeRTOS hooks |
| `App/app_state.c` | `g_armed_latch` / `g_page` / `g_rf_mode` / `g_estop` / 心跳 |
| `App/rc_tx.c` | 1 kHz 任务；每 10 ms 发一帧（先 UART，后 nRF）；M1/M2/M3 诊断 |
| `App/ui.c` | 4 个 OLED 页面 + 10 Hz 刷新 |
| `App/led.c` | DS2/DS3/蜂鸣器 50 Hz |
| `App/wdg.c` | 首次解锁启动 IWDG（2 s），`mon` 喂狗 |
| `vendor/freertos/` | V10.3.1 内核 + `ARM_CM3` 端口 + `heap_4` |

### 10.2 任务表

| 任务 | 优先级 | 周期 | 栈（字） | 工作 |
|---|---|---|---|---|
| `input` | **7** | 100 Hz | 192 | `stick_update()` / `keys_update()` / 解锁组合键 / 切页 / 急停 |
| `rc` | 6 | 1 kHz | 192 | 每 10 ms 组帧：先 `uart_write_buf()`，再 `nrf_send()`；RF 诊断 |
| `tlm` | 5 | 100 Hz | 128 | `tlm_tick()` 排空 USART1 RX，解析机体 TLM |
| `ui` | 4 | 10 Hz | 256 | `draw()` + `oled_flush()`（SPI2）；H/D 电压 1 Hz 缓存 |
| `led` | 3 | 50 Hz | 128 | DS2 上锁 1 Hz / 解锁常亮；DS3 故障 N 闪；蜂鸣器 |
| `mon` | 2 | 1 Hz | 256 | 检查 6 个任务心跳；全部存活才 `wdg_kick()` |
| `log` | 1 | 2 Hz | 256 | `g_log_tx=1` 时打印一行摇杆/电池 |
| idle | 0 | — | 64 | FreeRTOS 空闲任务 |

优先级数值越大越高。`configUSE_TIME_SLICING = 0`，任务优先级互不相同。

### 10.3 时基与中断

| 项 | 说明 |
|---|---|
| SysTick | FreeRTOS 1 kHz；`millis()` = `xTaskGetTickCount()` |
| 初始化延时 | `delay_ms()` 在调度前用 DWT CYCCNT；调度后用 `vTaskDelay()` |
| USART1 | 优先级 **1**，ISR 只填/取环形缓冲，不调用 FreeRTOS API |
| 串口 TX | 512 B 环形缓冲；`uart_write_buf()` 关中断一次性入队 16 B，防止日志插进 RC 帧 |
| nRF24 | `nrf_send()` 超时从 10 ms 降到 **2 ms**（`NRF_TX_WAIT_ITERS=100`），避免卡住 TLM/UI |
| IWDG | 首次解锁启动，**2 s**；`mon` 每秒仅在 6 个心跳都变化时 `wdg_kick()`，否则停喂直到复位 |

### 10.4 共享数据

| 数据 | 写者 | 读者 | 说明 |
|---|---|---|---|
| `g_armed_latch` | `input`（组合键）/ `rc`（急停清零） | `rc` / `ui` / `led` | 32 位原子 |
| `g_page` | `input`（KEY_R 长按） | `ui` | 0..3 |
| `g_rf_mode` | SWD / `rc` | `rc` / `ui` | 0 正常，1 CE 1Hz，2 连续，3 RX |
| `g_estop` | `input`（左摇杆按下） | `rc` | 置 F_ESTOP 并清 `g_armed_latch` |
| `g_nrf_config` | `rc` | `ui` | 缓存 CONFIG，避免 UI 在 SPI1 传输中间抢总线 |
| `g_drone_*` | `tlm` | `ui` / `led` | TLM 解析结果 |
| `g_hb_*` | 各任务 | `mon` | 心跳 |
| `g_reset_cause` | `main` 启动 | 调试 | 1=POR, 2=PIN, 4=IWDG, 5=SFT, 6=WWDG |

### 10.5 构建与烧录

```powershell
cd firmware\controller
.\build.bat
```

烧录（第二个 ST-Link，手柄）：

```powershell
STM32_Programmer_CLI -c port=SWD sn=B55B5A1A00000000AEA0E701 mode=normal freq=1000 `
  -w firmware\controller\build\controller.hex -v -rst
```

> ⚠️ 不要用 `pyocd -t stm32f103rc` 烧手柄：F103C8 是 1 KB 页，pyocd 的 `stm32f103rc` 别名按 2 KB 页处理，会在 `0x08002000` 失败。

### 10.6 实测（2026-12-02，5 秒窗口）

| 计数器 | 增量 / 秒 | 期望 | 判断 |
|---|---|---|---|
| `g_hb_input` | **100.4** | 100 | ✅ |
| `g_hb_rc` | **1004** | 1000 | ✅ |
| `g_hb_tlm` | **100.6** | 100 | ✅ |
| `g_hb_ui` | **10** | 10 | ✅ |
| `g_hb_led` | **50.2** | 50 | ✅ |
| `g_hb_log` | **2** | 2 | ✅ |
| `g_hb_mon` | **1** | 1 | ✅ |
| `g_tx_bytes` | **1606 B/s** | 1600 | ✅ 100 帧 × 16 B |
| `g_rx_bytes` | **1201 B/s** | TLM + 机体日志 | ✅ |
| `g_tx_drop` / `g_rx_err` | **0 / 1** | 0 | ✅ 1 次为启动瞬间，之后不涨 |
| 机体 `g_rc_frames` | **99.5 帧/s** | 100 | ✅ |
| 机体 `g_rc_crc_err` | **0** | 0 | ✅ |

尺寸：text **18,624 B**，data 104 B，bss **13,120 B**（含 8 KB heap）。

### 10.7 已知限制

| 项 | 状态 |
|---|---|
| 手柄 IWDG | 首次解锁启动，**2 s**（2026-12-03 实测通过）；`mon` 仅在 6 个心跳都变化时喂狗；`g_wdg_enable=0` 可在解锁前关闭（台架调试） |
| 复位原因 | `g_reset_cause`：1=POR, 2=PIN, 4=IWDG, 5=SFT, 6=WWDG；启动日志打印 |
| 栈高水位 | 2026-12-03 实测（最小剩余，字）：in 156 / rc 148 / tlm **82** / ui 114 / led 102 / mon 114 / log 94；最小 **328 B**（tlm） |
| OLED 画面/按键 | 任务在跑（`g_hb_ui=10/s`），画面和 4 个按键需人工确认 |
| nRF24 | 硬件 `VDD_PA` 仍断，RF 只作诊断；控制走有线 UART |
| 解锁/急停 | 逻辑沿用裸机版；电机测试前必须确认台架和桨 |
