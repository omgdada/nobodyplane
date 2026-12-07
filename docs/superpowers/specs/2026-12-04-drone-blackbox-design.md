# 机体黑匣子（G3）设计

> 2026-12-04 · 状态：待评审 · 对应 `docs/plan/roadmap.md` §4.5 G3

## 1. 目的与背景

2026-12-04 首次真机悬停出现 roll 高频摆动、左侧推力弱（M3 最后离地）、yaw 逆时针漂。
现有手段只有手柄页面和 SWD 单点读数，无法判断摆动是 PID、机械不平衡还是传感器问题。

G3 要提供一次飞行前 ~10 秒的**高频记录**：陀螺、角度、PID 输出、四路电机，落地后用 SWD 导出成 CSV，
供 `tools/log_analyze.py` 和人工分析。它不改控制逻辑，只旁路记录。

## 2. 目标 / 非目标

### 目标

- 油门超过怠速自动开始、上锁停止；`t_ms` 从第一条样本起算，**10 秒全部留给飞行**。
- 记录字段：时间、三轴陀螺、roll/pitch 角度、三轴 PID 输出、四路电机、故障/模式标志。
- 头部自带采样率、条数、起止时间和**当时的 PID/模式/配平参数**，回放时不需要另查。
- 落地后一条命令导出 CSV，列名兼容 `tools/log_analyze.py`。
- 不动态分配内存，不影响 1 kHz 控制环。
- 导出用 **pyocd attach（不 halt）**：核心继续跑、`mon` 继续喂狗，60 KB 读取不会触发 IWDG。

### 非目标

- 不做飞行中实时上传（USB/UART 流式）。
- 不做断电保存（Flash 日志、循环覆盖、56 s 长记录）。
- 不做 >50 Hz 的传感器带宽（IMU 仍是 100 Hz，见 §7）。
- 不做地面站时间轴回放（G14）。

### 失败判据（anti-goals）

- 记录本身导致控制环抖动、丢拍或复位。
- 导出时未上锁、带桨暂停 CPU。
- 记录的数据无法与参数对应，回放时不知道当时的 PID。

## 3. 方案选择

| 方案 | 容量 | 优点 | 代价 |
|---|---|---|---|
| **A. RAM 缓冲 + 落地 SWD 导出（选定）** | 60 KB → 250 Hz × 10 s | 不影响控制环、不磨 Flash、工具简单 | 只保留一次 10 s；需接 SWD |
| B. Flash 扇区 4~7 | 448 KB → 500 Hz × 56 s | 时长长、断电不丢 | 擦写卡 1 kHz、磨 Flash、驱动复杂 |
| C. USB CDC 实时上传 | 不限 | 长时间记录 | 飞行拖 USB 线，只适合系留 |

选 A：本次问题集中在起飞后前 10 秒，RAM 足够；SWD 在 500 kHz 已稳定（debug-log #62）。

## 4. 详细设计

### 4.1 文件与接口

新增 `firmware/drone/App/bb.c` / `bb.h`：

```c
void bb_init(void);                  /* main() 里调用：写头部常量，count=0 */
void bb_start(uint32_t now_ms);      /* 解锁沿：清零、记 start_ms、快照参数 */
void bb_stop(uint32_t now_ms);       /* 上锁沿：记 end_ms */
void bb_tick(uint32_t now_ms);       /* ctl 任务每拍调用；内部 4 分频 */
```

全局调试锚点（`nm` 可见，供 SWD 工具）：

```c
extern volatile bb_hdr_t g_bb_hdr;
extern bb_rec_t          g_bb_buf[BB_CAP];
```

### 4.2 记录格式（24 B，小端）

```c
typedef struct {
    uint16_t t_ms;      /* 解锁后毫秒，0..65535（10 s 远小于回绕） */
    int16_t  gyro[3];   /* deg/s，来自 g_gyro_used */
    int16_t  angle[2];  /* deg，来自 g_angle_used（roll/pitch） */
    int16_t  pid[3];    /* 千分比，来自 g_pid_out */
    uint8_t  motor[4];  /* 0..250 = 0..1000‰（d/4，四舍五入） */
    uint8_t  flags;     /* bit0=armed  bit1=failsafe  bit2=flip
                           bit3=lowbat  bit4=thr_cap  bit5=full（仅头部） */
    uint8_t  rsv;       /* 0 */
} bb_rec_t;             /* _Static_assert(sizeof == 24) */
```

### 4.3 头部（84 B）

```c
typedef struct {
    uint32_t magic;      /* 0x3142424E = "NBB1" */
    uint16_t version;    /* 1 */
    uint16_t rec_size;   /* 24 */
    uint16_t rate_hz;    /* 250 */
    uint16_t capacity;   /* 2500 */
    uint16_t count;      /* 已写条数 */
    uint16_t flags;      /* bit5 = full (0x20) */
    uint32_t start_ms;   /* 解锁时刻 millis() */
    uint32_t end_ms;     /* 最后一条的 millis() */
    float    kp, ki, kd, kpa;
    int32_t  maxout, idle;
    float    kp_scale[3];
    float    ki_scale[3];
    uint8_t  stab;        /* 1=角度模式 */
    uint8_t  pid_mask;    /* g_pid_enable_mask */
    uint8_t  batt_comp;   /* g_batt_comp_en */
    uint8_t  flip_en;     /* g_flip_prot_en */
    int16_t  sp_scale;    /* g_fc_sp_scale */
    int16_t  trim_roll, trim_pitch;  /* 0.1° */
} bb_hdr_t;
```

参数在 `bb_arm()` 时快照，避免飞行中改参数导致日志与参数不一致。

### 4.4 采样与容量

- `ctl` 任务在 `fc_step()` 之后调用 `bb_tick(now)`。
- 仅 `g_fc_state==1` **且油门有效**（`fc_sp_thr > 1050` 或 `g_thr_bench > 1050`，连续 200 ms）时开始记录。
- 内部计数器每 **4 拍**写一条 → 1 kHz / 4 = **250 Hz**。
- 第一条样本时 `start_ms = now`，`t_ms = now - start_ms`；`millis()` 1 ms 分辨率。
- `BB_CAP = 2500`（60,000 B）；写满置 `full` 并停止，**保留前 10 s 飞行数据**。
- `ctl` 在低功耗时是 100 Hz，但只有解锁才记录，解锁必为 1 kHz。

### 4.5 触发与覆盖

- `ctl` 任务检测 `g_fc_state` 边沿：
  - 0→1：`bb_arm(now)`，清零 `count`/`full`，快照参数；**先不开始写**；
  - 1→0：`bb_stop(now)`，记 `end_ms`，停止写入。
- 解锁后油门超过怠速并持续 200 ms：`bb_begin(now)`，记 `start_ms`，开始写。
- 油门回到怠速持续 1 s：停止写，保留已记录数据，避免落地后占满缓冲。
- 再次解锁会**覆盖上一次**记录（只保留最近一次飞行）。
- 第一条样本 `t_ms=0`，不会把“解锁到起飞”的地面时间算进 10 s。

### 4.6 导出工具 `tools/blackbox.py`

- 参数：`--uid`（默认机体 ST-Link）、`--csv`（默认 `bb_YYYYmmdd_HHMMSS.csv`）、`--elf`。
- 连接：pyocd API，**500 kHz**（1.8 MHz 持续读会 TransferFault）。
- **导出不 halt**：pyocd 用 `connect_mode=attach`，核心继续跑、`mon` 继续喂狗；
  60 KB 读取期间不会触发 IWDG。实测 `DBG_IWDG_STOP` 在本板 halt 5 s 仍会复位
  （debug-log #65），所以不依赖它。
- 安全：先读 `g_fc_state`；**非 0 直接拒绝导出**，避免带桨时暂停 CPU。
- 连接后先 `t.resume()`，导出结束再次 `t.resume()`，不把 CPU 留在 halt。
- 校验：magic/version/rec_size/rate/capacity；`count <= capacity`。
- 读取：`g_bb_hdr` 固定长度 + `g_bb_buf` 按 4 KB 分块读 `count*24` 字节。
- 解码：`struct.unpack_from('<H3h2h3h4B2B', ...)`。
- CSV 列：`t,roll,pitch,yawrate,gyro_r,gyro_p,pid_r,pid_p,pid_y,m1,m2,m3,m4,flags`
  - `t=t_ms/1000`、`roll/pitch=angle`、`yawrate=gyro[2]`，直接兼容 `log_analyze.py`。
- 摘要：时长、实际采样率、条数、是否写满、参数（kp/ki/kd/kpa、maxout、idle、scales）。

### 4.7 CLI（可选但推荐）

`cli.c` 增加 `bb` 命令：打印 magic/version/count/capacity/rate/是否满。
不通过 UART 导出（115200 下 60 KB 约 5 s，且会与 TLM 抢 USART1）。

### 4.8 内存与实时性

- 当前 bss 32,272 B；加 60 KB 缓冲 + 84 B 头 → 约 92 KB；RAM 128 KB，余 ~36 KB。
- 写入一条 24 B 是纯 memcpy + 约 10 次赋值，250 Hz 下开销可忽略。
- 不使用动态内存；`bb_tick()` 不调用阻塞函数。
- 编译期 `-Werror` 下加 `_Static_assert` 校验记录大小。

## 5. 验证计划

### 无硬件（现在）

1. `make IMU_SOFT=1` 通过；`size` 显示 bss 增量 ≈ 60 KB，RAM 余量 >30 KB。
2. `python -m compileall tools/blackbox.py`；`tests/test_blackbox.py` 用合成 24 B 数据验证解码、CSV 列、异常头部。
3. 代码审查：`bb_tick()` 只在 armed 时写、写满即停、无动态分配。

### 有硬件（下次）

4. **attach 模式**连接，读 `g_reset_cause`/`g_bb_hdr.magic`；连续读 60 KB 缓冲，
   确认无 TransferFault（500 kHz）且不复位。**不要用 halt 模式**（#65）。
5. `IMU_SOFT=1` 解锁、推油门到 1050 以上，SWD 读 `count` 与时间戳：
   期望 ~2500 条、相邻 `t_ms` 差 4±1（第一条为 0）。
6. 实际记录一次悬停，导出 CSV，`log_analyze.py` 能读出 `roll/pitch/yawrate` 并给频率结论。
7. 记录期间 `g_hb_ctl` 正常增长、无 IWDG 复位、`g_fc_loops` 不丢拍。

## 6. 风险与对策

| 风险 | 对策 |
|---|---|
| RAM 不足/栈溢出 | 60 KB 上限；构建后检查 `size` 与 `_estack` 余量；必要时降到 200 Hz×10 s（48 KB） |
| 导出时 CPU 被暂停/复位 | 工具用 **attach（不 halt）**；拒绝 armed；实测 `DBG_IWDG_STOP` 无效（#65） |
| 10 s 不够 | 先保留前 10 s；需要更长再走方案 B（Flash） |
| 陀螺只有 100 Hz | 文档标注；>50 Hz 振荡需先做 G2（IMU 提频） |
| 记录与参数不一致 | 头部快照 PID/模式/配平参数；后续 G15 加参数哈希 |
| 解锁后地面时间浪费窗口 | 油门有效才触发，`t_ms` 从第一条样本起算 |

## 7. 已知限制

- 陀螺/角度来自 100 Hz 的 `imu` 任务，250 Hz 记录里它们会重复；PID/电机是 250 Hz 的新值。
- 只保留一次飞行，再次解锁覆盖。
- 断电即丢；不做 Flash 持久化。
- 不支持飞行中实时上传。

## 8. 交付物

- `firmware/drone/App/bb.c` / `bb.h`（新模块）。
- `firmware/drone/App/app_tasks.c`（ctl 任务挂钩）、`Core/main.c`（`bb_init()`）。
- `firmware/drone/Makefile`（源文件/依赖）。
- `tools/blackbox.py`、`tests/test_blackbox.py`。
- `docs/software/blackbox.md`（用法）；`docs/README.md` 导航；`docs/plan/roadmap.md` G3 状态。
