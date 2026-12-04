# 机体黑匣子（G3）实现计划

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** 解锁后按油门触发，把 250 Hz × 10 s 的陀螺/角度/PID/电机记录到 RAM，落地后用 SWD 导出 CSV。

**Architecture:** 新增 `App/bb.c` 旁路模块，`ctl` 任务在 `fc_step()` 后调用；60 KB 静态缓冲；`tools/blackbox.py` 通过 pyocd 读取头部+缓冲并解码。固件启动时冻结调试暂停下的 IWDG。

**Tech Stack:** STM32F411 裸机 + FreeRTOS（无 HAL）、C11、Python 3.8 + pyocd、unittest。

**Spec:** `docs/superpowers/specs/2026-12-04-drone-blackbox-design.md`

## Global Constraints

- 记录：**250 Hz × 2500 条 × 24 B = 60,000 B**，小端。
- 采样：`ctl` 1 kHz，每 4 拍一条；只有 `g_fc_state==1` 时记录。
- 触发：油门 >1050 持续 200 ms 开始；<=1020 持续 1 s 停止；上锁停止；再次解锁覆盖。
- 头部：magic `0x3142424E`、version 1、rec_size 24、rate 250、capacity 2500。
- 不使用动态内存；`bb_tick()` 不阻塞、不调用 FreeRTOS API。
- SWD 导出固定 **500 kHz**；`g_fc_state != 0` 时拒绝导出。
- 固件启动置 `DBGMCU->APB1FZ` 的 `DBG_IWDG_STOP`（bit12）冻结调试暂停下的 IWDG。
- Python 新代码保持 3.8 兼容；文档用中文。

## Review Focus

- **armed 状态导出**：工具必须拒绝，避免暂停 CPU 时电机保持最后占空比。
- **IWDG 在 halt 下复位**：60 KB 读取可能超过 2 s，必须靠 DBGMCU 冻结，而不是靠读得快。
- **缓冲写满**：置 `full` 并停止，不能回绕覆盖起飞段。
- **油门抖动**：200 ms 去抖才开记；`t_ms` 从第一条样本起算，第一条必须是 0。
- **记录对齐**：24 B 记录必须无填充；用 `_Static_assert` + Python 解码测试双重锁定。

---

### Task 1: `bb` 模块与缓冲区

**Files:**
- Create: `firmware/drone/App/bb.h`
- Create: `firmware/drone/App/bb.c`
- Modify: `firmware/drone/Makefile:18-43`

**Interfaces:**
- Produces:
  - `#define BB_CAP 2500`
  - `typedef struct { uint16_t t_ms; int16_t gyro[3]; int16_t angle[2]; int16_t pid[3]; uint8_t motor[4]; uint8_t flags; uint8_t rsv; } bb_rec_t;`（24 B）
  - `typedef struct { uint32_t magic; uint16_t version, rec_size, rate_hz, capacity, count, flags; uint32_t start_ms, end_ms; float kp, ki, kd, kpa; int32_t maxout, idle; float kp_scale[3], ki_scale[3]; uint8_t stab, pid_mask, batt_comp, flip_en; int16_t sp_scale, trim_roll, trim_pitch; } bb_hdr_t;`（字段 82 B，`sizeof == 84`）
  - `extern volatile bb_hdr_t g_bb_hdr; extern bb_rec_t g_bb_buf[BB_CAP];`
  - `void bb_init(void); void bb_arm(uint32_t now_ms); void bb_begin(uint32_t now_ms); void bb_stop(uint32_t now_ms); void bb_tick(uint32_t now_ms);`
  - flags 位：`BB_F_ARMED 0x01`、`BB_F_FAILSAFE 0x02`、`BB_F_FLIP 0x04`、`BB_F_LOWBAT 0x08`、`BB_F_THRCAP 0x10`、`BB_F_FULL 0x20`。

- [ ] **Step 1: 写 `bb.h`**

定义上述常量、结构体、extern 与函数原型；包含 `<stdint.h>`。

- [ ] **Step 2: 写 `bb.c`**

包含 `bb.h`、`fc.h`、`rc_rx.h`、`batt.h`、`<string.h>`。加
`_Static_assert(sizeof(bb_rec_t) == 24, "bb_rec_t must be 24 bytes");`
`_Static_assert(sizeof(bb_hdr_t) == 84, "bb_hdr_t must be 84 bytes");`。

实现要点：

```c
static enum { BB_IDLE, BB_WAIT, BB_REC, BB_STOPPED } s_state;
static uint32_t s_decim, s_thr_ms, s_idle_ms, s_start_ms;

bb_init():  memset hdr; magic/version/rec_size/rate/capacity; count=0; state=BB_IDLE.
bb_arm():   count=0; flags=0; start_ms=end_ms=0; 快照 kp/ki/kd/kpa/maxout/idle/
            kp_scale[3]/ki_scale[3]/stab/pid_mask/batt_comp/flip_en/sp_scale/
            trim_roll/trim_pitch; 清计数器; state=BB_WAIT.
bb_begin(): s_start_ms=now; state=BB_REC.
bb_stop():  if (s_state==BB_REC) g_bb_hdr.end_ms=now; state=BB_STOPPED.
bb_tick(now):
   if (s_state==BB_WAIT) {
       thr = (g_thr_bench > 0) ? g_thr_bench : fc_sp_thr;
       if (thr > 1050) { if (++s_thr_ms >= 200) { bb_begin(now); } }
       else s_thr_ms = 0;
       return;
   }
   if (s_state != BB_REC) return;
   thr = ...
   if (thr <= 1020) { if (++s_idle_ms >= 1000) { g_bb_hdr.end_ms=now; s_state=BB_STOPPED; return; } }
   else s_idle_ms = 0;
   if ((s_decim++ & 3u) != 0) return;
   if (g_bb_hdr.count >= BB_CAP) { g_bb_hdr.flags |= BB_F_FULL; s_state=BB_STOPPED; return; }
   写记录：t_ms=now-s_start_ms; gyro/angle 来自 g_gyro_used/g_angle_used;
           pid=g_pid_out; motor[i]=(g_motor_out[i]+2)/4 上限 250;
           flags 按 rc_rx_lost()/g_flip_trig/g_batt_flags & BATT_F_LOW/
           (g_thr_cap_en && g_thr_cap < 2000) 置位，另加 BB_F_ARMED；
           count++; end_ms=now。
```

- [ ] **Step 3: Makefile 加 `App/bb.c`**

在 `C_SOURCES` 的 `App/cfg.c` 后加一行 `App/bb.c \`。

- [ ] **Step 4: 编译并检查 RAM**

Run: `cd firmware\drone; .\build.bat IMU_SOFT=1`
Expected: `OK -> build\drone.elf`；`arm-none-eabi-size` 的 bss 约 **92 KB**（原 32,272 B + 60,064 B），RAM 128 KB 有余量。

- [ ] **Step 5: Commit**

```bash
git add firmware/drone/App/bb.h firmware/drone/App/bb.c firmware/drone/Makefile
git commit -m "feat(drone): blackbox RAM buffer and sampler"
```

---

### Task 2: 接入控制环、初始化与 IWDG 冻结

**Files:**
- Modify: `firmware/drone/App/app_tasks.c`（`fc_step()` 之后，约 L139）
- Modify: `firmware/drone/Core/main.c`（`clock_init()` 后、`bb_init()` 与 `cfg_load()` 附近）

**Interfaces:**
- Consumes: Task 1 的 `bb_init/bb_arm/bb_begin/bb_stop/bb_tick` 与 `g_bb_hdr`。

- [ ] **Step 1: `app_tasks.c` 挂钩**

顶部 `#include "bb.h"`。在 `ctl` 任务里加 `static uint32_t s_bb_armed = 0;`，并在 `fc_step();` 之后：

```c
{
    int armed_now = (g_fc_state == 1u);
    if (armed_now && !s_bb_armed)      bb_arm(now);
    else if (!armed_now && s_bb_armed) bb_stop(now);
    s_bb_armed = (uint32_t)armed_now;
    if (armed_now) bb_tick(now);
}
```

- [ ] **Step 2: `main.c` 初始化 + DBGMCU**

`#include "bb.h"`；在 `cfg_load()` 之后调用 `bb_init();`。
在 `clock_init()` 之后加：

```c
DBGMCU->APB1FZ |= (1u << 12);   /* DBG_IWDG_STOP: halt 时冻结 IWDG */
```

（CMSIS 有 `DBGMCU_APB1_FZ_DBG_IWDG_STOP` 时优先用宏。）

- [ ] **Step 3: 编译并确认符号**

Run: `cd firmware\drone; .\build.bat IMU_SOFT=1`
Expected: 编译通过；`arm-none-eabi-nm build\drone.elf | findstr g_bb_` 能看到 `g_bb_hdr` 与 `g_bb_buf`。

- [ ] **Step 4: Commit**

```bash
git add firmware/drone/App/app_tasks.c firmware/drone/Core/main.c
git commit -m "feat(drone): hook blackbox to ctl task; freeze IWDG while halted"
```

---

### Task 3: Python 解码器与主机测试（TDD）

**Files:**
- Create: `tests/test_blackbox.py`
- Create: `tools/blackbox.py`

**Interfaces:**
- Produces（供 Task 4 文档与后续使用）：
  - `HDR_FMT = "<I6HII4f2i6f4B3h"`（字段 82 B；`HDR_SIZE = 84`，C 结构体尾部对齐 2 B）
  - `REC_FMT = "<H3h2h3h4B2B"`（24 B）
  - `decode_header(buf: bytes) -> dict`
  - `decode_records(buf: bytes, count: int) -> list[dict]`
  - `write_csv(path: str, hdr: dict, recs: list[dict]) -> None`
  - `ensure_disarmed(state: int) -> None`（state != 0 抛 RuntimeError）
  - `main()`（pyocd 读取；测试不调用）

- [ ] **Step 1: 写失败测试 `tests/test_blackbox.py`**

测试点：

```python
import struct, sys, os
sys.path.insert(0, os.path.join(os.path.dirname(__file__), "..", "tools"))
import blackbox

def test_record_layout():
    assert struct.calcsize(blackbox.REC_FMT) == 24
    assert struct.calcsize(blackbox.HDR_FMT) == 82
    assert blackbox.HDR_SIZE == 84

def test_decode_record():
    buf = struct.pack(blackbox.REC_FMT, 123, 1, -2, 3, 4, -5, 6, -7, 8,
                      10, 20, 30, 40, 0x21, 0)
    r = blackbox.decode_records(buf, 1)[0]
    assert r["t"] == 0.123 and r["gyro_r"] == 1 and r["gyro_y"] == 3
    assert r["angle_r"] == 4 and r["pid_r"] == 6 and r["m1"] == 10
    assert r["flags"] == 0x21

def test_decode_header_rejects_bad_magic():
    hdr = blackbox.make_test_header()   # 测试辅助：合法 84 B 头
    blackbox.decode_header(hdr)
    bad = bytearray(hdr); bad[0] ^= 0xFF
    try:
        blackbox.decode_header(bytes(bad))
    except ValueError:
        pass
    else:
        raise AssertionError("bad magic must raise")

def test_ensure_disarmed():
    blackbox.ensure_disarmed(0)
    try:
        blackbox.ensure_disarmed(1)
    except RuntimeError:
        pass
    else:
        raise AssertionError("armed state must be refused")

def test_csv_columns(tmp_path):
    ...
```

- [ ] **Step 2: 运行确认失败**

Run: `python -m unittest tests.test_blackbox -v`
Expected: FAIL（`ModuleNotFoundError: blackbox` 或缺少函数）。

- [ ] **Step 3: 实现 `tools/blackbox.py`**

- 常量 `MAGIC=0x3142424E`、`VERSION=1`、`REC_FMT`、`HDR_FMT`。
- `decode_header`：校验 magic/version/rec_size/rate/capacity，返回 dict。
- `decode_records`：按 `count` 解；`t = t_ms/1000.0`，字段名 `gyro_r/p/y`、`angle_r/p`、`pid_r/p/y`、`m1..m4`、`flags`。
- `write_csv`：列 `t,roll,pitch,yawrate,gyro_r,gyro_p,pid_r,pid_p,pid_y,m1,m2,m3,m4,flags`。
- `make_test_header()`：仅测试用，返回合法 96 B。
- `main()`：`argparse`（`--uid`、`--csv`、`--elf`）；pyocd 连接 500 kHz；先读 `g_fc_state`，非 0 拒绝；`t.resume()`；读 `g_bb_hdr` 与 `g_bb_buf[count]`；解码；写 CSV；打印摘要；结束时 `t.resume()`。

- [ ] **Step 4: 运行测试**

Run: `python -m unittest tests.test_blackbox -v`
Expected: PASS（5 个测试）。

- [ ] **Step 5: Commit**

```bash
git add tools/blackbox.py tests/test_blackbox.py
git commit -m "feat(tools): blackbox CSV decoder and host tests"
```

---

### Task 4: CLI 状态、文档与路线图

**Files:**
- Modify: `firmware/drone/App/cli.c`（命令分发，约 L84-260）
- Create: `docs/software/blackbox.md`
- Modify: `docs/README.md`（文档表）
- Modify: `docs/plan/roadmap.md`（G3 行）

**Interfaces:**
- Consumes: `g_bb_hdr` 与 Task 3 的 CSV 用法。

- [ ] **Step 1: CLI `bb` 命令**

在 `cli.c` 的命令链里加：

```c
if (strcmp(line, "bb") == 0) {
    log_printf("bb: magic=%08lX v%u count=%u/%u rate=%u full=%u\r\n", ...);
    return;
}
```

- [ ] **Step 2: 写 `docs/software/blackbox.md`**

内容：用途、记录字段/频率/时长、触发条件、导出命令

```
python tools\blackbox.py
python tools\log_analyze.py bb_YYYYmmdd_HHMMSS.csv
```

、安全（必须上锁/拆桨）、已知限制（100 Hz 传感器、10 s、断电丢失）、硬件验证步骤（设计文档 §5）。

- [ ] **Step 3: 文档导航与路线图**

`docs/README.md` 的 `software/` 表加 `blackbox.md`；`roadmap.md` 的 G3 状态改为
`🟡 RAM 模块完成，待硬件验证`。

- [ ] **Step 4: 编译 + 全量测试**

Run: `cd firmware\drone; .\build.bat IMU_SOFT=1`；`python -m unittest discover -s tests -v`
Expected: 构建 OK；测试全绿（22 + 4）。

- [ ] **Step 5: Commit**

```bash
git add firmware/drone/App/cli.c docs/software/blackbox.md docs/README.md docs/plan/roadmap.md
git commit -m "docs+cli: blackbox usage and status command"
```

---

### Task 5: 最终验证与交付

- [ ] **Step 1: 两种构建**

Run: `cd firmware\drone; .\build.bat clean; .\build.bat IMU_SOFT=1; .\build.bat`
Expected: 两者都 `OK`；`size` 记录 text/bss，bss 增量 ≈ 60 KB。

- [ ] **Step 2: Python 测试**

Run: `python -m unittest discover -s tests -v`
Expected: 全部 PASS。

- [ ] **Step 3: 静态检查**

- `grep -n "malloc\|free(" firmware/drone/App/bb.c` → 无输出；
- `_Static_assert` 存在；
- `bb_tick` 只在 `ctl` 任务调用一次。

- [ ] **Step 4: Commit 收尾**

```bash
git status --short
git add -A
git commit -m "chore: blackbox final checks"
```

（若前四步已各自提交，此步可跳过。）

## 硬件到手后的验收（不在本次代码任务内）

1. 上锁状态接 SWD，halt 5 s，确认不复位（DBGMCU 冻结）。
2. 连续读 60 KB，确认无 TransferFault。
3. `IMU_SOFT=1` 解锁、油门 >1050，读 `count` 与 `t_ms`：~2500 条、间隔 4±1 ms。
4. 实际悬停一次，导出 CSV，`log_analyze.py` 输出频率结论。
