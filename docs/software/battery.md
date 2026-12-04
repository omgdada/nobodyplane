# 电池电压采集（`firmware/nrf51/Core/batt.c` + `firmware/drone/App/batt.c`）

> 硬件事实：1S 锂电池接在机体板上，分压中点是 **nRF51822 的 P0.04/AIN5**，
> **不是 STM32 的 ADC**。所以采集在 nRF51 侧，飞控通过 USART2 收本地帧。

---

## 1. 信号链

```
+BATT ── R2 49.9K ──┬── R3 49.9K ── P0.05 / AIN6 (VBAT_SINK)
                   │                      ▲
              C1 (跨 R3)                  │ 固件输出低
                   │                      │
             P0.04 / AIN5  (ADC) ─────────┘
                   │
        nRF51 固件：8 次平均 + 一阶低通
                   │
        UART: AA 55 06 03 …（115200，5 Hz）
                   │
  P0.30(TX) ──────► PA3 (STM32 USART2_RX)
                   │
        飞控固件：分帧 + CRC8 + 再滤波 + 告警
```

> **为什么不是 P0.05？** 网表实测：
> `VBAT = R2-2 / R3-1 / U1-8`，`VBAT_SINK = R3-2 / C1-1 / U1-9`。
> U1-8 是 P0.04/AIN5（中点），U1-9 是 P0.05/AIN6（R3 的另一端）。
> 板上 R3 下端**没有直接接地**，所以固件必须把 P0.05 输出低当作“接地端”，
> 分压才成立；ADC 采 P0.04。这也是网络名 `VBAT_SINK` 的含义。

引脚视角的坑见 `docs/log/debug-log.md` #27：

- 原理图网络名 `NRF_TX` / `NRF_RX` 是**以 nRF 为视角**的；
- `board.h` 的 `NRF_TX_PIN 2 / NRF_RX_PIN 3` 是**以 STM32 为视角**的；
- 实际接线：**nRF P0.30(TX) → STM32 PA3(RX)**，**STM32 PA2(TX) → nRF P0.00(RX)**。

> ⚠️ `docs/hardware/schematic-review.md` 第 2 条提醒过分压画法存疑。
> 本固件按“P0.05 输出低 + P0.04 采样”工作，不改硬件也能测。
> 更稳妥的硬件修法是把 R3 下端直接接地（P0.05 仍可保持输出低，不冲突）。
> 上电后量 `P0.04` 对地：4.2V 电池应约 **2.1V**；如果量到 4.2V，
> 说明 P0.05 没有被拉低（或 R3 下端悬空），先查固件/焊接。

---

## 2. nRF51 侧（`batt.c`）

### 2.1 ADC 配置

| 项目 | 值 | 说明 |
|---|---|---|
| 引脚 | `P0.04 / AIN5` | `ADC_CONFIG_PSEL_AnalogInput5`（P0.05 输出低作 sink） |
| 分辨率 | 10 位 | 0–1023 |
| 基准 | 内部 1.2V (`REFSEL_VBG`) | |
| 输入预分频 | 1/3 (`INPSEL_AnalogInputOneThirdPrescaling`) | 满量程 **3.6V** |
| 采样 | 8 次求平均，每 200ms 一批 | 抑制电机换向尖峰 |
| 滤波 | 一阶低通 `alpha = 1/8` | 时间常数约 1.6s |

换算：

```
Vpin(mV) = adc_raw × 3600 / 1023
Vbat(mV) = Vpin × 2          (49.9K / 49.9K 分压)
```

即 1 LSB ≈ 7.04mV 电池电压。`g_batt_adc_raw` 可以拿来和万用表对数。

### 2.2 状态位

| 位 | 名称 | 条件 |
|---|---|---|
| 0 | `VALID` | 采样正常 |
| 1 | `LOW` | ≤ 3500mV（回差 50mV） |
| 2 | `CRIT` | ≤ 3300mV（回差 50mV） |
| 3 | `SAT` | ADC 脚 > 3550mV，检查分压 |

### 2.3 SWD 锚点（nRF51）

```powershell
python -m pyocd cmd -t nrf51822 -c "read32 0x20000000 16"
```

符号地址以 `firmware/nrf51/build/nrf51.elf` 为准（`arm-none-eabi-nm`）：

| 变量 | 含义 |
|---|---|
| `g_batt_mv` | 滤波后的电池 mV |
| `g_batt_raw` | 8 次平均后的 ADC 值 |
| `g_batt_pin_mv` | ADC 脚 mV |
| `g_batt_pct` | 0–100 |
| `g_batt_flags` | 状态位 |
| `g_batt_samples` | 已完成的采样批次数 |
| `g_uart_frames` / `g_uart_drop` | 已入队 / 缓冲满丢弃的帧数 |
| `g_time_ok` | 时基状态：1=RTC/LFCLK，2=TIMER1 兜底 |

---

## 3. 飞控侧（`batt.c`）

### 3.1 分帧

`AA 55 LEN TYPE PAYLOAD CRC8`，只接受 `TYPE=0x03`、`LEN=6`。
CRC 错、长度错、电压不在 2500–4500mV 的帧都丢弃并计数。

接收用 **USART2 RX 中断 + 128 字节环形缓冲**，`batt_tick()` 只负责从缓冲里取字节解析。
当前由 FreeRTOS `batt` 任务 1 kHz 调用，不再占用控制环（历史原因见下方：主循环轮询会 ORE 丢字节）。

### 3.2 滤波与超时

- 相邻帧跳变 >1500mV 先丢弃（1S 电池不可能，基本只可能是坏帧）；
- 一阶低通 `alpha = 1/4`（5Hz 输入 → 约 0.8s 时间常数）；
- **1 秒**没有新帧 → `VALID` 清零、`g_batt_lost_cnt++`，串口打印一行提示；
  下一帧重新建立滤波基线，避免尖峰过滤把真实跳变永久卡住。
- 时间戳必须用**同一个 `now`**（`batt_tick(now)` 传进解析函数），
  不能在解析里重新调 `millis()`：两者差 1ms 就会让 `now - last` 无符号下溢，
  表现为“每帧都超时”，`g_batt_lost_cnt` 每秒涨一次。

### 3.3 门限与保护

| 参数 | 默认 | 说明 |
|---|---|---|
| `g_batt_low_mv` | 3500 | 低压告警；红灯闪 5 次 |
| `g_batt_crit_mv` | 3300 | 严重低压 |
| `g_batt_prot_en` | **0（关闭）** | 1 = 严重低压自动缓降/停桨 |
| `g_batt_land_delay_ms` | 3000 | 进入严重低压后先等多久（给飞手反应） |
| `g_batt_land_ramp_ms` | 12000 | 油门上限 2000 → 1100 的斜坡时间 |
| `g_batt_land_hold_ms` | 8000 | 降到最低后保持多久再停桨 |
| `g_batt_land_state` | 0 | 0 空闲 / 1 等待 / 2 缓降 / 3 保持 |
| `g_batt_sim_mv` | 0 | 台架模拟电压，0 = 关闭 |

**低压禁止解锁（始终生效，不受 `g_batt_prot_en` 影响）**

`CRIT + VALID` 时 `fc_arm(1)` 直接返回 `-2`，串口提示电池严重低压，必须先充电。
这样不会出现“刚解锁就触发缓降”。

**严重低压缓降（`batt prot 1` 后生效）**

```
CRIT + VALID + 已解锁
        │
        ├─ 等待 3s（g_batt_land_delay_ms）
        ├─ 12s 内把油门上限从 2000 线性降到 1100（g_batt_land_ramp_ms）
        │     └─ 横滚/俯仰/偏航仍可用，飞手可以操纵落地
        ├─ 在 1100 保持 8s（g_batt_land_hold_ms）
        └─ 上锁 + 停桨（g_batt_cut_cnt++）
```

- 电压回到 `CRIT + 50mV` 以上 → 自动取消缓降，恢复油门上限。
- 飞手主动上锁 / 关闭 `batt prot` → 立即取消缓降。
- 链路超时（`VALID` 丢失）→ 不启动，也不会拿最后一次电压触发停桨。

> 低压保护**默认关闭**：没有高度/位置环时，任何自动降油门都只能保证“慢慢掉下来”，
> 不能保证平稳着陆。首次试飞建议保持关闭，只用红灯/串口观察；
> 确认电压读数准确后再打开，并且**必须拆桨做台架验证**。

### 3.4 串口命令

```
batt                    打印电压、百分比、状态、缓降状态、帧计数
batt sim 3300           台架模拟 3.3V（每 200ms 自动刷新，0 = 关闭）
batt prot 1             打开严重低压自动缓降/停桨（默认 0）
batt low 3500           改低压门限
batt crit 3300          改严重低压门限
batt delay 3000         改缓降前等待时间（ms）
batt ramp 12000         改油门斜坡时间（ms）
batt hold 8000          改最低油门保持时间（ms）
```

> 台架验证顺序：先正常电压 `arm`，再 `batt sim 3250`。
> 3 秒后应看到 `开始缓降`，之后每 5 秒用 `batt` 看 `cap` 从 2000 降到 1100；
> 再等 8 秒应自动 `DISARMED`。想快速测完可以 `batt ramp 2000`、`batt hold 1000`。

每 5 秒 `print_status()` 后也会自动打印一行 `batt:`。

### 3.5 SWD 锚点（飞控）

`python tools\fc.py status` 会打印电池这一段：

```
 电池   3.98V  78%  OK  门限 3500/3300mV  保护=关
        帧=125 超时=0 CRC错=0 保护动作=0  ADC=565 age=120ms
        缓降=空闲 上限=2000  等待/斜坡/保持=3000/12000/8000ms
```

也可以直接读符号（地址每次编译都会变，先查 `drone.elf`）：

```powershell
cd firmware\drone
arm-none-eabi-nm build\drone.elf | findstr g_batt
# 然后用查到的地址读一批（示例，地址以实际为准）
python ..\..\tools\probe.py 52FF70067572554905300867 stm32f411ce 0x20000100:64
```

| 变量 | 含义 |
|---|---|
| `g_batt_mv` / `g_batt_mv_raw` | 滤波后 / 最近一帧的 mV |
| `g_batt_adc_raw` | nRF51 送来的 ADC 平均值 |
| `g_batt_pct` | 0–100 |
| `g_batt_flags` | `VALID/LOW/CRIT/SAT` |
| `g_batt_age_ms` | 距最近一帧的时间 |
| `g_batt_frames` | 校验通过的帧数 |
| `g_batt_crc_err` / `g_batt_bad` / `g_batt_spike` | 各类丢帧计数 |
| `g_batt_lost_cnt` | 链路超时次数 |
| `g_batt_uart_err` | USART2 溢出/帧错误次数 |
| `g_batt_alarm_cnt` | 进入低压/严重低压的次数（LED 用） |
| `g_batt_cut_cnt` | 低压保护停桨次数 |
| `g_batt_land_state` | 0 空闲 / 1 等待 / 2 缓降 / 3 保持 |
| `g_batt_land_cap` | 当前油门上限（1000–2000） |
| `g_thr_cap_en` / `g_thr_cap` | 飞控实际使用的上限开关/值 |

---

## 4. 编译与烧录

```powershell
# nRF51（电池采集 + 串口上报）
cd firmware\nrf51
make
# 用 ST-Link（SWD 接机体 J1 5/6 脚）烧录
python -m pyocd flash -t nrf51822 --format hex build\nrf51.hex

# 飞控（解析 + 显示 + 告警）
cd ..\drone
.\build.bat
.\flash.bat
```

> 两块 MCU 用同一个 ST-Link 时注意目标不同：nRF51 是 `-t nrf51822`，
> 飞控是 `-t stm32f411ce`（序列号见 `AGENTS.md`）。

---

## 5. 台架验证步骤（不装桨）

1. **先量电压**：电池接上，万用表量 `P0.04` 对地，应约为电池电压的一半
   （`P0.05` 应接近 0V；如果 `P0.04` 等于电池电压，说明 P0.05 没被拉低）。
2. **烧 nRF51**，读 `g_batt_raw` / `g_batt_mv`，和万用表对比。
   - 差得不多（<50mV）→ 正常；
   - 正好差 2 倍 → 检查 `BATT_DIV_NUM/DEN`；
   - `g_batt_pin_mv` 接近 3600 → 分压没接对（或 `SAT` 置位）。
3. **烧飞控**，串口 115200 看启动日志，输入 `batt`：
   ```
   batt: 3980mV (3.98V) 78% OK | raw=3980mV adc=565 age=120ms
   ```
4. **拔掉 nRF51 的 TX 线**，1 秒后应看到：
   ```
   [BATT] 1s 没有收到电压帧（检查 nRF51 P0.30 -> PA3）
   ```
   `batt` 显示 `STALE`，`g_batt_lost_cnt` 增加。
5. **低压告警**：`batt sim 3450` → 红灯闪 5 次；`batt sim 3250` → 严重低压。
   此时执行 `arm` 应被拒绝（电池严重低压），串口返回 `-2`。
6. **缓降**（必须拆桨）：先 `batt sim 4000` 并 `arm`，再 `batt sim 3250`。
   3 秒后应打印“开始缓降”，`batt` 里 `cap` 从 2000 逐步降到 1100；
   保持 8 秒后自动 `DISARMED`。想快点测：`batt delay 1000`、`batt ramp 2000`、`batt hold 1000`。
7. **恢复**：`batt sim 0`，重新接好 TX 线，`batt` 应回到 `OK`。

### 5.1 2026-11-30 首次真机结果

| 位置 | 变量 | 实测 |
|---|---|---|
| nRF51 | `g_batt_mv` / `g_batt_pin_mv` | 2801 mV / 1404 mV（正好一半） |
| nRF51 | `g_uart_frames` / `g_uart_sent` | 47 帧 / 517 字节（47×11） |
| nRF51 | `g_time_ok` | 1（RTC/LFCLK） |
| STM32 | `g_batt_frames` / `g_batt_crc_err` | 43 帧 / 2 错（启动同步期） |
| STM32 | `g_batt_mv` / `g_batt_flags` | ≈2661 mV / `0x07`（VALID+LOW+CRIT） |
| STM32 | 禁止解锁 | `g_fc_reject` 0 → 274，状态始终 DISARM |
| STM32 | 缓降状态机 | `land_state=2`、`cap=1885` → `cuts=1`、自动 DISARM |

> 测试时电池只有 **2.6~2.8V**，属于过放边缘；本次验证完成后必须先充电，
> 不要在这个电压下尝试起飞。继续测下去 STM32 会出现 BOR 复位（`g_reset_cause=3`），
> `lost`/`CRC` 计数也会被复位打断，不能当作串口质量指标。

### 5.2 2026-11-30 复测（充电后）

充电后电池 **3.97V**，重新烧录带 USART2 接收中断的飞控固件：

| 项目 | 复测结果 |
|---|---|
| 电池电压 | 3.97~3.99V，`VALID`，无 LOW/CRIT |
| 5 秒增量 | `uart_err +0`、`lost +0`、`crc_err +0`（总 CRC 仍为启动时的 1 帧） |
| 收帧 | 稳定 5Hz，`age` 约 100~150ms |
| 允许解锁 | `s_arm_override=1` 后 `g_fc_state=1`，四路电机 0（`idle=0`） |
| 释放解锁 | `s_arm_override=0` 后 `g_fc_state=0`，四路 0 |

**这次修掉的两个问题**：

1. USART2 原来是主循环轮询，1kHz 周期跟不上 115200 的 87µs/字节 → ORE 丢字节。
   改成 **RX 中断 + 128B 环形缓冲**。
2. 解析时重新调用 `millis()` 更新时间戳，和 `batt_tick(now)` 的 `now` 差 1ms，
   无符号减法下溢 → 每帧都判超时。改成**统一传同一个 `now`**。

> 复测后 `lost` 不再增长，充电后 `arm` 也恢复正常。**本次没有装桨，电机始终为 0。**

### 5.3 2026-12-04 首次悬停掉压

| 项目 | 实测 |
|---|---|
| 起飞前 | 4.100 V |
| 短悬停 + 落地 | **3.706 V**（约 10 s 掉 0.39 V） |
| 第二次 | 3.918 V → 落地 3.706 V |

> 1S 电池在悬停负载下掉压明显，调 PID 前必须充到 **≥4.0 V**；
> 连续测试建议换高倍率电池或限流电源。低压会先触发保护，数据也不可信。

---

## 6. 校准

如果和万用表有固定偏差，按下面顺序改一个参数再测：

1. **分压比**：`firmware/nrf51/Core/batt.h` 的 `BATT_DIV_NUM / BATT_DIV_DEN`
   （实测 R2/R3 都是 49.9K，理论值 2/1）。
2. **ADC 满量程**：`BATT_ADC_FULL_MV`，默认 3600（1.2V ÷ 1/3）。
   内部基准有 ±1.5% 初始误差，可用实测值微调（例如 3560）。
3. **不要**在飞控侧改换算——飞控只做滤波和门限，电压值以 nRF51 上报为准。

---

## 7. 已知限制

- 电池电压在**负载下会跌落**，电机一起转就低 0.2–0.5V，所以低电量判断宁早勿晚。
- nRF51 的 ADC 基准是内部 1.2V，不是高精度基准；绝对精度约 ±2%，用于告警足够。
- 目前只上报电压，没有库仑计/电流检测；百分比是电压查表，不是真实剩余容量。
- `batt prot` 默认关闭，原因见 §3.3。
- ⚠️ **复位/烧录期间** P0.05 是默认高阻，R3 下端悬空，P0.04 可能短暂接近电池电压
  （超过 nRF51 的 3.6V 上限）。固件启动后第一件事就是拉低 P0.05，但硬件上
  把 R3 下端直接接地才是彻底解法。

---

## 8. 手柄端显示（H / D 双电池）

手柄 OLED 第 48 行现在并排显示两组：

```text
H3.90V [图标]   D3.97V [图标]
  │                └─ D = 机体（Drone），来自 TLM 回传
  └─ H = 手柄（Handle），PA0 分压采样
```

- 图标按 **3.2V–4.2V** 映射填充；低于 **3.5V** 时填充每 400ms 闪烁。
- H/D 电压在 `ui` 任务里 **1 Hz 采样**，画面仍 10 Hz 刷新，避免电压末位闪烁。
- `D--.-V` = 没收到机体 TLM（回传线没接 / 机体没上电）。
- `H--.-V` = 手柄电池没接 / SW1 不在 BAT 档（ADC < 2.0V）。

### 8.1 回传链路

```
机体 USART1 TX (PA15 / P1 pin5)
        │  10Hz: AA 55 10 02 <16B TLM> CRC8
        ▼
手柄 USART1 RX (PA10 / J1 pin5)
        │  中断 + 256B 环形缓冲
        ▼
App/tlm.c 解析 vbat_mv/state/health -> draw() 显示 D
```

接线：**手柄 J1 pin5 (RX) ← 机体 P1 pin5 (TX)**，GND 共地。
只接 RC 方向（手柄 TX → 机体 P1 pin6）时，手柄显示 `D--.-V`。

### 8.2 相关代码

| 位置 | 作用 |
|---|---|
| `firmware/drone/App/tlm.c` | 10Hz 组 TLM 帧，包 UART 帧后从 USART1 TX 发出 |
| `firmware/controller/Core/uart.c` | USART1 RX 中断 + 256B 环形缓冲 |
| `firmware/controller/App/tlm.c` | 分帧、CRC8/CRC16 校验、1s 超时 |
| `firmware/controller/App/ui.c` | `draw_battery_icon()` + H/D 排版 |

### 8.3 台架模拟

```text
# 手柄 H 显示 3.90V（SWD 写 g_batt_mv_sim）
pyocd write32 <g_batt_mv_sim 地址> 0x00000F3C

# 机体 D 显示 3.90V（SWD 写 g_batt_sim_mv）
pyocd write32 <g_batt_sim_mv 地址> 0x00000F3C

# 恢复真实值：两边都写 0
```

> 注意：机体写 `g_batt_sim_mv` 时，nRF51 的真实电池帧仍在每 200ms 更新滤波值，
> 所以 D 会在“模拟值”和“真实值”之间被拉低；要单独看模拟值，需拔掉 nRF51 的
> 电池帧或直接看手柄 `g_drone_mv` 的瞬时值。

### 8.4 手柄界面切换（KEY_R）

| 页 | 内容 |
|---|---|
| `FLIGHT` | 摇杆/油门/H/D 电量/链路状态（按键状态只在 DEBUG 页） |
| `BATTERY` | 仅电池信息：H/D 电压+图标+OK/LOW/CRIT、门限 |
| `TELEMETRY` | 机体状态 `ARMED/DISARM/FAILSAFE`、链路 `LINK OK/AGE`、ROLL/PITCH/YAW 数字+条；故障时状态行后缀 `IMU!/RF!/BAT!/FLIP!/CAL!` |
| `DEBUG` | RF 模式/信道、TX/FAIL、CONFIG、按键、油门百分比 |

- 顶部统一标题栏 + 4 个页码点 + 分隔线。
- **KEY_R 长按 800ms**循环切页；短按不动作。
- **KEY_L + KEY_R 按住 3 秒**仍是解锁/上锁；L 按住时 R 不切页。
- 切页只改显示，不影响 RC 帧发送和 TLM 接收。

### 8.5 当前台架状态（2026-11-30）

| 项 | 现状 | 下一步 |
|---|---|---|
| TLM 回传线 | 本次 `g_rx_bytes=0`；代码在 #45 已实测 7,880 帧 / CRC 0 | 重接 J1 pin5 ↔ P1 pin5 + 共地 |
| 机体电池 | 约 2.8V，曾 BOR | 充电到 4.1V 以上 |
| 手柄 H 电量 | PA0 ≈0.04V，显示 `H--.-V` | 接电池 / SW1=BAT |
| 四页 UI | 代码完成并烧录 | 长按 KEY_R 目视验收 |

> 回传线没通时，BATTERY 页 D、TELEMETRY 页状态/姿态都会显示 `--`；
> 这是链路问题，不是解析器故障。
