# 机体待机低功耗实现计划（方案 B）

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** 机体上锁时显著降低平均电流（WFI + 降任务率 + IMU 缺失停轮询），解锁瞬间恢复 1 kHz 控制。

**Architecture:** 单一低功耗开关 `USE_STANDBY_LOW_POWER`（默认 1）。上锁 500 ms 后各任务切换到低频并停 TIM3 高频；`fc_arm(1)` 前检查 IMU 健康并拒绝 -3；解锁后 `ctl` 任务自动把 TIM3 和各任务拉回全速。

**Tech Stack:** STM32F411 寄存器直写 + FreeRTOS V10.3.1（已有），Python 工具 `fc.py` / `probe.py`（已有）。

**Spec:** `docs/superpowers/specs/2026-12-04-drone-standby-power-design.md`

## Global Constraints

- 主频保持 96 MHz；`s_hz` / `clock_get_hz()` 不改。
- PID / 混控 / 电机控制算法不改；`fc_step()` 逻辑不改。
- nRF51 固件、手柄固件、`firmware/controller` 全部不动。
- 工作区现有未提交改动：`AGENTS.md`、`cli.c`、`Makefile`、`baro.*`、`tests/host`、`github-better.md` —— **一律不碰**。
- 每个任务完成后必须 `make IMU_SOFT=1` 通过并提交。
- IMU 缺失禁止解锁：`fc_arm(1)` 返回 `-3`，`g_fc_reject++`。
- 解锁后 20 ms 内必须恢复 1 kHz 控制。

## Review Focus

1. **解锁瞬间延迟**：上锁 100 Hz 期间按解锁，`fc_arm` 在 10 ms 内处理，`ctl` 任务下一拍切回 1 kHz → 验证 `g_hb_ctl` 恢复 ~1000/s。
2. **IMU 插回自动恢复**：拔线后插回，1 Hz 重试成功后 `imu_present()` 恢复 1，允许解锁 → 验证 `g_imu_fail` 清零。
3. **IWDG 误复位**：降频后 `mon` 心跳判定仍能全部推进 → 验证上锁 10 min 无复位。
4. **RC 帧不丢**：`rc` 100 Hz 轮询 + UART RX 中断 → 验证 `g_rc_frames` 仍 ~100/s，`g_rc_crc_err` 不涨。
5. **手柄 LINK 不掉**：`tlm` 2 Hz，手柄 `g_drone_age_ms` < 1000 → 验证 `LINK OK`。

---

### Task 1: 空闲 WFI

**Files:**
- Modify: `firmware/drone/Core/FreeRTOSConfig.h`
- Modify: `firmware/drone/App/app_tasks.c`

**Interfaces:**
- Produces: `void vApplicationIdleHook(void)`（FreeRTOS 自动调用，无参数无返回）

- [ ] **Step 1: `FreeRTOSConfig.h` 改 `configUSE_IDLE_HOOK` 为 1**
- [ ] **Step 2: `app_tasks.c` 末尾加 `vApplicationIdleHook`，内容一行 `__WFI()`**

```c
void vApplicationIdleHook(void)
{
    __WFI();
}
```

- [ ] **Step 3: 编译** `make IMU_SOFT=1` 通过
- [ ] **Step 4: 烧录后读 `g_fc_loops` 两次**，确认仍 ~1000/s（WFI 不影响 1 kHz 唤醒）
- [ ] **Step 5: Commit** `feat(drone): idle WFI`

---

### Task 2: 低功耗开关 + TIM3 变频

**Files:**
- Modify: `firmware/drone/App/app_tasks.c`（`tim3_start` / `control_task` / 各任务循环）
- Modify: `firmware/drone/App/app_tasks.h`

**Interfaces:**
- Produces: `void tim3_set_rate(uint32_t hz)`（修改 ARR，立即生效）
- Produces: `volatile uint32_t g_lp_mode`（1 = 低功耗生效，SWD 可读）
- Produces: `static int low_power_active(void)`（内部函数：`g_lp_mode && !armed && 上锁超 500ms`）

**要点：**
- `USE_STANDBY_LOW_POWER` 宏，默认 1；置 0 时所有降频代码编译为原行为。
- `control_task`：每拍检查 `g_fc_state`；armed → `tim3_set_rate(1000)` + `g_lp_mode=0`；disarmed 超过 500 ms → `tim3_set_rate(100)` + `g_lp_mode=1`。
- `rc_task` / `battery_task`：`vTaskDelay(low_power_active() ? 10 : 1)`。
- `sensor_task`：`vTaskDelayUntil(&last, pdMS_TO_TICKS(low_power_active() ? 100 : 10))`。
- `telemetry_task`：`vTaskDelayUntil(&last, pdMS_TO_TICKS(low_power_active() ? 500 : 20))`。
- `led_task` / `monitor_task` 不改频率。
- `s_last_armed_ms` / `g_lp_mode` 是新状态，全部收在 `app_tasks.c` 内，不污染 `fc.c`。

- [ ] **Step 1: 加宏 + `tim3_set_rate` + `control_task` 状态切换**
- [ ] **Step 2: 加 `g_lp_mode` / `low_power_active()` 并改 4 个任务的 delay**
- [ ] **Step 3: `app_tasks.h` 导出 `g_lp_mode`**
- [ ] **Step 4: 编译** `make IMU_SOFT=1` 通过
- [ ] **Step 5: 烧录后验证**：上锁 1 s 后 `g_lp_mode=1`，`g_fc_loops` ~100/s，`g_hb_rc/batt` ~100/s，`g_hb_imu` ~10/s，`g_hb_tlm` ~2/s；`g_hb_led` ~10/s，`g_hb_mon` ~1/s
- [ ] **Step 6: Commit** `feat(drone): disarmed low-power task rates + TIM3 100Hz`

---

### Task 3: IMU 缺失检测 + 禁止解锁

**Files:**
- Modify: `firmware/drone/App/imu.c`
- Modify: `firmware/drone/App/imu.h`
- Modify: `firmware/drone/App/fc.c`
- Modify: `firmware/drone/App/fc.h`

**Interfaces:**
- Produces: `int imu_present(void)`（1 = healthy；`s_imu.ok && g_imu_fail < 50`、**200 ms 内有过成功读取**，且 `g_imu_raw` 14 字节不全为 0）
- Consumes: `fc_arm(1)` 里调 `imu_present()`

**要点：**
- `imu.c` 加 `imu_present()`：三个条件缺一不可——只看 `s_imu.ok`/`g_imu_fail` 会漏掉"线拔了但 I2C 不报错、数据全 0"的情况（实测 `imu_fail=0`、`imu_raw` 全 0）。
- `imu.h` 导出。
- `fc_arm(1)` 在电池/摇杆检查**之前**加：

```c
if (!imu_present()) {
    g_fc_reject++;
    return -3;
}
```

- `fc.h` 注释 `-3 = IMU missing`。
- `sensor_task` 缺失时 1 Hz 调 `imu_init()` 重试（复用 `low_power_active()` 判断）。

- [ ] **Step 1: 加 `imu_present()` + 导出**
- [ ] **Step 2: `fc_arm` 加 IMU 检查 + 注释**
- [ ] **Step 3: `sensor_task` 缺失时 1 Hz 重试 `imu_init()`**
- [ ] **Step 4: 编译** `make IMU_SOFT=1` 通过
- [ ] **Step 5: 验证**：IMU 线拔着，`fc.py arm` 后 `g_fc_reject` 增长、`g_fc_state` 仍 0、`g_fc_arm_req` 清零；插回后 1 s 内 `g_imu_fail=0`、解锁成功
- [ ] **Step 6: Commit** `feat(drone): block arming without IMU; 1Hz re-init retry`

---

### Task 4: 解锁恢复验证 + 文档

**Files:**
- Modify: `firmware/drone/App/app_tasks.c`（如 Task 2/3 有遗漏在此收尾）
- Modify: `docs/software/freertos.md`
- Modify: `AGENTS.md`（低功耗模式一句话）

**要点：**
- `fc.py status` 在上锁时 `1kHz 循环` 数会变慢（~100/s），这是预期，文档里写清楚。
- `docs/software/freertos.md` § 任务表加一行低功耗说明。

- [ ] **Step 1: 完整回归**：上锁 1 min 后各心跳符合低功耗频率；按手柄组合键解锁，10 s 内 `g_hb_ctl` ~1000/s、`g_hb_rc` ~1000/s、`g_hb_imu` ~100/s、`g_hb_tlm` ~20/s；上锁后 1 s 又回低功耗
- [ ] **Step 2: RC 链路回归**：`g_rc_frames` ~100/s、`g_rc_crc_err` 不涨
- [ ] **Step 3: TLM 回归**：手柄 FLIGHT 页 `LINK OK`
- [ ] **Step 4: IWDG 回归**：上锁 10 min 无复位（`g_reset_cause` 不变 4）
- [ ] **Step 5: 更新 `freertos.md` + `AGENTS.md`**
- [ ] **Step 6: Commit** `docs: standby low-power mode`

---

## 执行方式

按 Agent 开发闭环：每个 Task 完成即验证（编译 + SWD 实测心跳），失败就修，直到验收通过再进下一个 Task。所有改动只在 `firmware/drone`，不碰工作区里已有的气压计相关文件。
