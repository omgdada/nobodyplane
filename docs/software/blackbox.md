# 机体黑匣子（G3）

> 2026-12-07：RAM 版本已实现，**待硬件验证**（halt 不复位、250 Hz、真实悬停）。
> 设计：[`../superpowers/specs/2026-12-04-drone-blackbox-design.md`](../superpowers/specs/2026-12-04-drone-blackbox-design.md)
> 代码：`firmware/drone/App/bb.c` / `bb.h`；工具：`tools/blackbox.py`

## 1. 记录什么

| 项目 | 值 |
|---|---|
| 采样率 | **250 Hz**（`ctl` 1 kHz 每 4 拍一条） |
| 容量 | **2500 条 = 10 s** |
| 记录大小 | 24 B |
| 存储 | 60 KB 静态 RAM（`.bss`） |
| 触发 | 解锁后油门 >1050 持续 200 ms |
| 停止 | 油门 <=1020 持续 1 s / 上锁 / 写满 |

每条记录：

| 字段 | 类型 | 单位/说明 |
|---|---|---|
| `t_ms` | u16 | 第一条样本起算，ms |
| `gyro[3]` | i16 | deg/s（来自 100 Hz IMU 任务） |
| `angle[2]` | i16 | roll/pitch，deg（100 Hz） |
| `pid[3]` | i16 | roll/pitch/yaw，‰ |
| `motor[4]` | u8 | 0..250 = 0..1000‰ |
| `flags` | u8 | armed/failsafe/flip/lowbat/thrcap；`FULL` 只在头部 |

头部自带 `kp/ki/kd/kpa/maxout/idle`、`kp_scale/ki_scale`、`stab/pid_mask/
batt_comp/sp_scale/trim`，回放时不需要另查参数。

## 2. 怎么导出

```powershell
# 必须已上锁（armed 会被拒绝）且拆桨
python tools\blackbox.py
python tools\log_analyze.py bb_20261207_153000.csv
```

- 固定 **500 kHz** SWD；60 KB 约几秒。
- 工具先读 `g_fc_state`，非 0 直接拒绝。
- **导出用 attach（不 halt）**：pyocd 连接时核心继续运行、`mon` 继续喂狗，
  读 60 KB 不会触发 IWDG。实测 `DBG_IWDG_STOP` 在本板 halt 5 s 仍会复位（#65），
  所以**不要用 halt 模式导出**。
- 默认 CSV 名 `bb_YYYYmmdd_HHMMSS.csv`，列名兼容 `log_analyze.py`。

## 3. 已知限制

- **陀螺/角度只有 100 Hz**（`imu` 任务），250 Hz 记录里它们会重复；
  PID/电机是 250 Hz 的新值。怀疑 >50 Hz 振荡要先做 G2（IMU 提频）。
- 只保留最近一次飞行；再次解锁会覆盖。
- 断电即丢；不做 Flash 持久化。
- 60 KB 缓冲后 RAM 余约 38 KB（128 KB 总量）。

## 4. 硬件到手后的验证

1. 上锁接 SWD，`halt` 5 s，读 `g_reset_cause`/`g_bb_hdr.magic`，确认没复位。
2. 连续读 60 KB 缓冲，确认无 `TransferFault`。
3. `IMU_SOFT=1` 解锁、油门 >1050，读 `count` 与 `t_ms`：约 2500 条、间隔 4±1 ms。
4. 实际悬停一次，导出 CSV，`log_analyze.py` 能给出 roll/pitch/yawrate 频率结论。

## 5. 回放（G14）

```powershell
python tools\gcs.py --replay bb_20261207_153000.csv
```

- 时间轴可拖动，支持暂停/继续、0.25×/0.5×/1×/2× 速度；
- 姿态球、电机条、波形与 CSV 时间对齐；
- 黑匣子没记油门和电池电压，回放里 `thr`/`batt` 显示 0，**不是真实值**；
- 回放核心在 `tools/replay_core.py`，主机测试 `tests/test_replay_core.py`。
