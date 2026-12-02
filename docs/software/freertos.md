# 机体 FreeRTOS 任务结构

> 最后更新：2026-12-02  
> 适用：`firmware/drone`（STM32F411CEU6，96 MHz）  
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
| 手柄 / nRF51 | 未改，仍是裸机 |
