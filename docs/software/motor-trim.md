# 每路推力偏置（motor trim）

> 2026-12-07：用于抵消左右/对角推力不一致；cfg v2 掉电保存。
> 代码：`firmware/drone/App/fc.c` 的 `g_motor_trim[4]`、`cfg.c`。

## 1. 它是什么

四路电机在同样占空比下推力不一致（桨、电机、装配、重心），飞控的 roll/pitch
环就会长期补一个大差动；弱侧先饱和后形成左右 limit cycle。

`g_motor_trim[4]` 是加在混控输出上的偏置，单位 ‰：

```
d = base + pid_roll*MIX + pid_pitch*MIX + pid_yaw*MIX + motor_trim[i]
```

- 正值 = 增大该路；负值 = 减小该路；范围 **±200**。
- 在限幅和 `map_output()` 之前叠加，所以不会破坏怠速/电压补偿。
- 存在 Flash（cfg v2）；旧的 v1 配置读入时 trims=0，不会丢 PID。

## 2. 怎么调

```powershell
python tools\fc.py mtrim            # 读四路
python tools\fc.py mtrim 1 -20      # M1 减 20‰
python tools\fc.py mtrim 4 -30      # M4 减 30‰
python tools\fc.py save             # 存 Flash（cfg v2）
```

### 起始值（按 2026-12-07 黑匣子）

| 电机 | 平均输出 | 建议起始 trim |
|---|---|---|
| M1 右后 | 115.7 | **-20** |
| M2 左后 | 88.3 | 0 |
| M3 左前 | 108.7 | 0 |
| M4 右前 | 140.6 | **-30** |

原则：**只削弱强侧**（负值），不要给弱侧正值——弱侧已经接近饱和，再加会先到 1000‰。

### 迭代

1. 充满电、装桨，短悬停 5 秒；
2. 如果仍向右滚（右侧强）→ M1/M4 再各减 10；
3. 如果开始向左滚（削过头）→ 往回加 5~10；
4. 稳定后 `fc.py save`。

> 有电子秤时更准：四路分别给 300‰，记录推力，按偏差比例设 trim；
> 没有秤就用上面的“黑匣子 + 悬停”迭代。

## 3. 验证（不飞）

电池断开、桨可拆时，用 `thr_cap=1000` 让混控 base=0，或者直接读
`g_motor_out`：

```
thr_bench=1200, idle=0, maxout=0, thr_cap_en=1, thr_cap=1000
```

四路应显示 `M1=180, M2=200, M3=200, M4=170`（示例 trim -20/-30）。
确认后 `mtrim` 清零或保留。

## 4. 限制

- trim 是**开环补偿**：总推力会略降，强侧被削、弱侧仍可能先饱和；
- 如果弱侧电机/桨本身有问题（打滑、老化），优先换件；
- cfg v2 同时保存 `kp_scale/ki_scale`，所以“仅 yaw 积分”可以掉电保留；
  换固件/换配置时注意版本兼容（v1 自动按缩放 1.0 加载）。
- **IWDG**：解锁过一次后看门狗已启动；`fc.py` 的 pyocd 连接若暂停 CPU 超过 2 s 会复位。
  调 trim / `save` 尽量在**上电后未解锁**时做（此时 IWDG 未启动），或改完立即 `save`。
