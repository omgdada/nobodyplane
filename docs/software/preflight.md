# 飞行前自检（preflight，G18）

> 2026-12-08：固件、CLI、`fc.py`、主机测试完成；待硬件验证。
> 代码：`App/preflight_core.c`（纯逻辑）、`App/fc.c` 的 `fc_preflight()`。

## 1. 它检查什么

`fc_preflight()` 在 `mon` 任务里 1 Hz 刷新，结果放在：

- `g_preflight_fail_mask`：**FAIL**，非 0 时 `fc_arm` 返回 **-4**，禁止解锁；
- `g_preflight_warn_mask`：**WARN**，只提示，不阻止解锁。

| 位 | 名称 | 条件 |
|---|---|---|
| `0x0001` | IMU | `imu_present()==0`（缺失/数据全 0/200 ms 无新帧） |
| `0x0002` | BATT | 电池帧无效（`BATT_F_VALID` 未置） |
| `0x0004` | BATT_CRIT | 严重低压（`BATT_F_CRIT`） |
| `0x0008` | RC | 从未收到 RC 帧（`g_rc_frames==0`）或当前失控 |
| `0x0010` | PARAM | PID/缩放/trim 超范围或 NaN |
| `0x8000` | NOT_CHECKED | 上电后 mon 还没跑第一拍；显示 FAIL，不能当 PASS |
| `0x0100` | BATT_LOW | 低压警告（WARN） |
| `0x0200` | FLIP_OFF | 翻转保护关闭（WARN） |

参数范围：`kp 0..10`、`ki 0..5`、`kd 0..1`、`kpa 0..20`、`maxout 100..1000`、
`idle 0..600`、`kp_scale/ki_scale 0..2`、`trim -200..200`。

## 2. 怎么用

```powershell
python tools\fc.py preflight
```

输出示例：

```
preflight: FAIL
  FAIL: IMU, RC (0x0009)
  WARN: BATT_LOW (0x0100)
```

机体串口 CLI 也可直接输入 `preflight`，打印同样的掩码。

## 3. 解锁行为

`fc_arm(1)` 顺序：

1. IMU 不健康 → **-3**；
2. 电池 CRIT → **-2**；
3. `fc_preflight()!=0` → **-4**（RC/参数等）；
4. 油门/摇杆中位检查 → **-1**。

所以 FAIL 时不会解锁，`g_fc_reject` 会增加；先按 `fc.py preflight` 的提示修。

## 4. 限制

- 结果 1 Hz 刷新；刚插电池/刚接手柄时等 1 秒再看。
- 电池帧来自 nRF51；电池没接时 BATT 会 FAIL（正常）。
- 参数范围是保守值；特殊台架测试可临时放宽 `preflight_core.c` 的阈值。
- 主机测试：`tests/host/test_preflight.c`（`python -m unittest tests.test_preflight_host -v`）。
