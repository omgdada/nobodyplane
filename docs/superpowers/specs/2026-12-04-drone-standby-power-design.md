# 机体待机低功耗设计（方案 B）

日期：2026-12-04  
状态：待用户确认  
范围：`firmware/drone`（STM32F411，FreeRTOS）

## 1. 目标 / 非目标

**目标**

- 上锁（`g_fc_state == 0`）时明显降低机体平均电流，减少充电频率。
- 保持手柄 100 Hz 链路、解锁响应、遥测/灯语和 IWDG 行为不变。
- IMU 线被拔掉时，停止无意义轮询，并禁止解锁（安全）。

**非目标**

- 不改主频（96 MHz）、不改 PID/混控/电机控制算法。
- 不改 nRF51 固件、不改硬件。
- 不改手柄固件。

**反目标**

- 不允许漏收 RC 帧、解锁延迟超过 20 ms、看门狗误复位。
- 不允许 IMU 缺失时仍能解锁。
- 不允许降低解锁后的控制频率（必须恢复 1 kHz）。

## 2. 现状

- 上锁时 `ctl`/`rc`/`batt` 仍 1 kHz，`imu` 100 Hz，`tlm` 20 Hz，`led` 10 Hz，`mon` 1 Hz。
- FreeRTOS 空闲任务没有 `WFI`，CPU 在 96 MHz 空转。
- IMU 拔线后 `imu_raw` 全 0，但 `sensor_task` 仍 100 Hz 轮询；`fc_arm` 不检查 IMU。
- 实测/推断：待机主要耗电来自 MCU 空转、1 kHz 任务和 IMU 轮询；nRF51/LED 是次要项。

## 3. 方案

### 3.1 空闲任务睡眠

- `configUSE_IDLE_HOOK = 1`。
- 新增 `vApplicationIdleHook()`，内容 `__WFI()`。
- 只在空闲任务里睡眠；任何中断（SysTick、UART、TIM3）都会唤醒。

### 3.2 上锁时降任务率

用 `g_fc_state` 判断，上锁后 500 ms 再降，避免解锁/上锁抖动。

| 任务 | 解锁 | 上锁 | 说明 |
|---|---|---|---|
| `ctl` | 1 kHz（TIM3） | **100 Hz（TIM3 降频）** | 上锁时 `fc_step` 本来就只停桨，不做 PID |
| `rc` | 1 kHz | **100 Hz** | 手柄 100 Hz 发帧；10 ms 轮询足够，200 ms 失控门限不变 |
| `batt` | 1 kHz | **100 Hz** | nRF51 电池帧 5 Hz |
| `imu` | 100 Hz | **10 Hz** | 已拔线时进一步降到 1 Hz 重试 |
| `tlm` | 20 Hz | **2 Hz** | 手柄 TLM 超时 1 s，2 Hz 足够 |
| `led` | 10 Hz | 10 Hz | 灯语需要 100 ms 事件脉冲，保持 |
| `mon` | 1 Hz | 1 Hz | 心跳/IWDG 不变 |

TIM3 增加 `tim3_set_rate(hz)`：解锁 1000，上锁 100。`ctl` 任务在每次唤醒时检查 `g_fc_state`，状态变化时改 TIM3 ARR；上锁→解锁时先恢复 1 kHz，再让 `fc_arm` 生效（最坏 10 ms 延迟）。

### 3.3 IMU 缺失处理

- `imu.c` 暴露 `imu_present()`：`s_imu.ok && (g_imu_fail < 50)`、**200 ms 内有过成功读取**，并且 `g_imu_raw` 最近不是全 0。
- `sensor_task`：
  - 正常：10/100 Hz。
  - 缺失：1 Hz 调 `imu_init()` 重试；成功后恢复。
- `fc_arm(1)` 增加检查：IMU 不 healthy → `g_fc_reject++`，返回 `-3`，禁止解锁。
- `g_imu_err`/`g_imu_fail` 继续用于 SWD 诊断。

### 3.4 解锁恢复

- `fc_arm(1)` 成功后，`ctl` 任务下一次唤醒检测到 armed，立即：
  - `tim3_set_rate(1000)`
  - `rc`/`batt` 1 kHz、`imu` 100 Hz、`tlm` 20 Hz
- 首个 1 kHz 控制拍前，`fc_arm` 已清 PID 积分；电机保持停桨直到第一拍，不存在“降频期间带积分起飞”。

## 4. 影响分析

| 影响 | 处理 |
|---|---|
| `g_fc_loops`/`g_hb_ctl` 上锁时 100 Hz | `fc.py` 状态里的 1 kHz 循环数在上锁时会变慢，属预期；解锁恢复 |
| `g_fc_kick_en` 3 秒超时按 3000 loops | 只在 armed 时启用；armed 必为 1 kHz，逻辑不变 |
| RC 失控 200 ms | `rc` 100 Hz 轮询，200 ms 门限不变；UART 中断仍即时收字节 |
| TLM 2 Hz | 手柄 `g_drone_age_ms` 最大 500 ms，仍小于 1 s 超时 |
| IWDG | `mon` 1 Hz 喂狗，心跳检查不变；上锁时 IWDG 若已启动仍会被喂 |
| 解锁延迟 | 最坏 10 ms（ctl 100 Hz 唤醒）+ 下一拍 1 ms，仍 <20 ms |
| IMU 拔线 | 禁止解锁；插回后 1 Hz 重试，成功即恢复 |

## 5. 验证

1. **编译**：`make IMU_SOFT=1` 通过。
2. **上锁待机**：`fc.py status` 确认 DISARM；读 `g_hb_ctl/rc/batt/imu/tlm` 约为 100/100/100/10/2 Hz；`g_fc_loops` 约 100/s。
3. **电流**：用可调电源/万用表测 3.8 V 待机电流，对比改前；目标至少下降 30%（以实测为准）。
4. **链路**：手柄 100 fps 帧仍收，`g_rc_frames` 增长；TLM 2 Hz 仍能让手柄 `LINK OK`。
5. **解锁**：按住组合键，确认 <20 ms 恢复 1 kHz；`g_hb_ctl` 恢复 ~1000/s；电机怠速正常。
6. **IMU 拔线**：`fc_arm` 返回 -3、`g_fc_reject` 增长、无法解锁；插回后重试成功。
7. **IWDG**：解锁后人为卡任务/停心跳，2 s 内复位；正常待机 10 min 不复位。
8. **回归**：PID 台架阶跃、LED 灯语、电池低压保护不变。

## 6. 回滚

- 改动集中在 `FreeRTOSConfig.h`、`app_tasks.c`、`fc.c/h`、`imu.c/h`。
- 加 `#define USE_STANDBY_LOW_POWER 1`；置 0 可恢复原频率/不睡眠（IMU 检查保留）。
- 出问题直接 revert 本次提交，不影响已保存的 Flash 参数。

## 7. 待确认

- 是否接受“上锁 100 Hz / 解锁 1 kHz”的频率表？
- 是否接受 IMU 缺失时**禁止解锁**（而不是仅警告）？
- 是否保留 LED 10 Hz（不额外关灯）？
