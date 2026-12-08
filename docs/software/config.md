# 参数掉电保存（Flash）

> 2026-12-02：trim / 怠速 / PID / 保护参数写入 Flash，复位或掉电后自动恢复。  
> 代码：`firmware/drone/App/cfg.c` / `cfg.h`

---

## 1. 存了哪些参数

| 参数 | 变量 | 说明 |
|---|---|---|
| 机械零点 | `g_trim_roll` / `g_trim_pitch` | 静态安装角（电机停时调） |
| 怠速 | `g_idle_duty` | 解锁后四路基础占空比（‰） |
| 角速度环 | `g_kp` / `g_ki` / `g_kd` | 内环 PID |
| 每轴缩放 | `g_kp_scale[3]` / `g_ki_scale[3]` | 0=关闭该轴，1=正常；用于台架/真机只对某轴积分 |
| 每路推力偏置 | `g_motor_trim[4]` | ‰，±200；抵消左右推力差 |
| 角度环 | `g_kp_angle` | 外环 P |
| 输出限幅 | `g_fc_max_out` | PID 输出上限（‰） |
| 翻转保护 | `g_flip_prot_en` / `g_flip_limit` / `g_flip_ms` | 开关/角度/持续时间 |
| 自稳 | `g_stab_enable` | 1 = 角度环 |
| IMU 安装方向 | `g_imu_mount` | 0/1/2/3，见 `imu.md` |
| 低压保护 | `g_batt_prot_en` / `g_batt_low_mv` / `g_batt_crit_mv` | 电池阈值 |

不保存：`g_flip_trig`、`g_reset_cause`、实时角度、PID 积分状态。

> **cfg v2（2026-12-07）**：新增 `motor_trim[4]` 和每轴 `kp_scale/ki_scale`。
> 旧 v1 配置仍可加载：trim=0、缩放=1.0；保存时写成 v2。

---

## 2. 存在哪里

| 项 | 值 |
|---|---|
| Flash 扇区 | **3**（`0x0800C000 .. 0x0800FFFF`，16 KB） |
| 格式 | `magic "NBPC"` + version + size + 参数 + **CRC32** |
| 校验 | magic / version / size / CRC32 任一不符 → 用默认值 |
| 固件上限 | **47 KB 硬预算（`0x0800BC00`，1 KB guard）**；44 KB 软预算；链接 ASSERT + bin 检查 + `cfg_save` **-5**；当前 bin **42,000 B（87.3%）**，余 **6,128 B**；分区表见 `flash-map.md` |

> 扇区 3 是 16 KB，擦除约 250 ms。F411 的 128 KB 大扇区擦除要 1~2 s，
> 可能超过 IWDG 的 2 s 超时，所以选小扇区。

---

## 3. 怎么用

### SWD（推荐）

```powershell
# 1. 调好参数（例如）
python tools\fc.py trimr 0
python tools\fc.py trimp 5.1
python tools\fc.py idle 160
python tools\fc.py kp 2
python tools\fc.py ki 0
python tools\fc.py kd 0

# 2. 保存（会自动先上锁）
python tools\fc.py save

# 3. 看结果
python tools\fc.py cfgold     # 成功次数
python tools\fc.py cfgerr     # 失败次数
python tools\fc.py cfglast    # 0=ok, -1=unlock, -2=erase, -3=program, -4=verify

# 4. 复位后确认
python tools\fc.py cfgload    # 1 = 已从 Flash 恢复
```

### 串口 CLI

```
save
```

同样由 1 Hz 的 `mon` 任务执行；**必须先上锁**。

---

## 4. 注意

| 项 | 说明 |
|---|---|
| 必须上锁 | 擦除会阻塞 MCU ~250 ms；`fc.py save` 会先 `disarm` |
| 不要频繁保存 | 每次擦一个扇区，Flash 寿命有限（约 10k 次） |
| 保存中掉电 | 配置可能损坏 → 下次启动用默认值（magic/CRC 校验） |
| IWDG | 若已解锁过、看门狗已开，250 ms 擦除仍在 2 s 超时内 |
| 固件变大 | 代码接近 48 KB 时要换扇区（如扇区 7），并同步改 `CFG_FLASH_ADDR` |

---

## 5. 踩过的坑（F4 Flash）

| 现象 | 原因 | 修法 |
|---|---|---|
| 只写进第一个字 | F4 每个字需要**单独的 PG 脉冲** | 每个字 `CR |= PG` → 写 → `CR &= ~PG` |
| 一直报编程失败 | 只等 `EOP` 不可靠（EOP 可能早于 BSY 清零） | 只等 `BSY`，最后用 `memcmp` 读回校验 |
| 擦除/编程期间被任务打断 | 高优先级任务在字之间抢占 | 编程循环 `__disable_irq()` + `__DSB()` |
| 保存后校验失败 | 目标地址没擦干净/地址不对 | 扇区 3、`0x0800C000`，先擦后写 |

> 验证记录：`debug-log.md` #54。
