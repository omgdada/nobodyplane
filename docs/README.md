# docs 索引

> 22 份正文，按"职责"分 6 个目录（外加本索引）。**不知道看哪个就从这张表找。**
> 全部文档的状态时间基准：**2026-12-03**。

---

## 1. 按"我现在要干什么"找

| 我想… | 看这个 | 目录 |
|---|---|---|
| **知道整体进度、下一步做什么** | [`roadmap.md`](plan/roadmap.md) | `plan/` |
| 按步骤执行（阶段 A~H 的清单） | [`fc-debug-plan.md`](plan/fc-debug-plan.md) | `plan/` |
| **查某个 bug 以前怎么解决的**（67 条） | [`debug-log.md`](log/debug-log.md) | `log/` |
| **看 AI 开发闭环怎么跑 / 和 GitHub 项目差在哪** | [`github-better.md`](plan/github-better.md) | `plan/` |
| 改飞控代码（PID/混控/安全逻辑） | [`fc-framework.md`](software/fc-framework.md) | `software/` |
| **看任务怎么分、优先级/周期/看门狗** | [`freertos.md`](software/freertos.md) | `software/` |
| **调完参数怎么让它掉电不丢** | [`config.md`](software/config.md) | `software/` |
| **灯亮/闪是什么意思** | [`led-status.md`](software/led-status.md) | `software/` |
| 接 IMU 模块 / 换传感器 | [`imu.md`](software/imu.md) | `software/` |
| **查电池电压怎么采**（为什么在 nRF51 上） | [`battery.md`](software/battery.md) | `software/` |
| 接手柄↔机体的线 | [`wired-link.md`](links/wired-link.md) | `links/` |
| 修手柄的射频 | [`wireless-plan.md`](links/wireless-plan.md) | `links/` |
| 查引脚 / 电源 / 接线 / EMC | [`hardware-design.md`](hardware/hardware-design.md) | `hardware/` |
| 核对原理图与实物的差异 | [`pdf-notes.md`](hardware/pdf-notes.md) §5 | `hardware/` |
| 看设计缺陷评审（11 条） | [`schematic-review.md`](hardware/schematic-review.md) | `hardware/` |
| 理解整体软件架构 | [`architecture.md`](software/architecture.md) | `software/` |
| 查通信帧格式 | [`protocol.md`](software/protocol.md) | `software/` |
| 调 PID | [`pid-tuning.md`](tuning/pid-tuning.md) | `tuning/` |
| 和我配合调参的方法 | [`tuning-with-ai.md`](tuning/tuning-with-ai.md) | `tuning/` |

---

## 2. 第一次读的顺序（新手建议）

```
1. plan/roadmap.md           ← 现在在哪、还差什么（10 分钟）
2. software/architecture.md  ← 软件怎么分层、数据怎么流（15 分钟）
3. hardware/hardware-design.md §3 §4 §7  ← 引脚/电源/电机（按需查）
4. plan/fc-debug-plan.md     ← 要动手时按阶段做
5. log/debug-log.md          ← 出问题时先搜这里
```

---

## 3. 目录结构与每份文档的职责

```
docs/
├── README.md               ← 本文件（索引）
├── plan/                   计划与进度（"要去哪"）
│   ├── roadmap.md             ★ 唯一的状态源：P0~P9 十阶段、当前进度、还差什么
│   ├── fc-debug-plan.md       执行层：阶段 A~H 的逐条任务与验收标准
│   ├── github-better.md       Agent 开发闭环：与 GitHub 对比 + 本次执行记录
│   ├── wireless-test-plan.md  无线诊断的测试固件与验证矩阵
│   └── reference-analysis.md  开源参考(RoboFly/四轴飞机)分析 + 新计划
├── hardware/               硬件（"板子是什么样"）
│   ├── hardware-design.md     ★ 硬件设计说明书（HDDD）：电源树、引脚、射频、接线、EMC
│   ├── pdf-notes.md           原理图 PDF 解读笔记 + 实测修正（历史参考，含 §5 偏差表）
│   └── schematic-review.md    原理图评审 11 条（🔴/🟡/🟢 分级）
├── software/               软件（"代码怎么跑"）
│   ├── architecture.md        分层架构、数据流、安全状态机、开发顺序
│   ├── fc-framework.md        飞控核心：1kHz 循环、PID、混控、保护 + 实测数据
│   ├── freertos.md            ★ 机体/手柄的 7 任务分工、优先级、周期、心跳与看门狗
│   ├── config.md              参数掉电保存：Flash 第 3 扇区布局、fc.py save、上电恢复
│   ├── led-status.md          LED 灯语表（M1=DS1 / M2=D2 / M3=DS2 / M4=D1）
│   ├── imu.md                 IMU 决策记录、外接模块接线、构建、验收 V1~V7
│   ├── battery.md             电池采集 + TLM 回传 + 手柄 H/D 四页 UI
│   ├── gcs.md                 地面站 tools/gcs.py：姿态球/波形/命令行 + \ 遥测格式
│   └── protocol.md            RC 帧 / TLM 帧 / UART 帧 / 无线链路参数
├── links/                  通信链路（"怎么连起来"）
│   ├── wired-link.md          有线方案：接线、帧、失步重同步、排查
│   └── wireless-plan.md       无线方案：nRF24↔nRF51 兼容、U1 故障、兜底路线
├── tuning/                 调参（"怎么调好"）
│   ├── pid-tuning.md          PID 方法与工具
│   └── tuning-with-ai.md      和 AI 配合调参的流程
└── log/
    └── debug-log.md           ★ 67 条实测排查记录（最强的问题索引）
```

★ = 最常用的三份：`roadmap.md`（现状）、`hardware-design.md`（硬件）、`debug-log.md`（历史）。

> 原始资料（原理图 PDF、网表、引脚图、实物照片、汇报 PPT）不在 `docs/` 里，
> 而是放在 `data/`，其结构与"哪些不能动"见 [`data/README.md`](../data/README.md)。

---

## 4. 每份文档的"状态"标记

| 文档 | 状态 | 说明 |
|---|---|---|
| `plan/roadmap.md` | ✅ 当前 | 2026-12-03 同步 #59/#60 与手柄 IWDG/栈实测 |
| `plan/fc-debug-plan.md` | ✅ 当前 | §1~§10 于 2026-11-27 **重建**（原文被误截断） |
| `hardware/hardware-design.md` | ✅ 当前 | §7.4~附录 B 于 2026-11-27 **重建**（原文被误截断，共丢约 690 行） |
| `hardware/pdf-notes.md` | 📚 参考 | 早期 PDF 解读；**权威参数以 `hardware-design.md` 为准** |
| `hardware/schematic-review.md` | 📚 参考 | 2026-11 评审；多数 🔴 已修复，条目保留作依据 |
| `software/architecture.md` | ✅ 当前 | 2026-12-03：按 FreeRTOS 任务模型与实测阈值同步 |
| `software/fc-framework.md` | ✅ 当前 | 与固件同步（含 #35 混控修正、#51 电机位置纠正） |
| `software/freertos.md` | ✅ 当前 | 2026-12-03：机体 + 手柄都是 7 任务；手柄 IWDG/栈已实测（#58/#59/#60） |
| `software/config.md` | ✅ 当前 | 2026-12-02：Flash 第 3 扇区（`0x0800C000`） |
| `software/led-status.md` | ✅ 当前 | 2026-12-02：按电机位（M1~M4）定稿，含 nRF51 的 DS1 |
| `software/imu.md` | ✅ 当前 | 与实物/决策同步（**已定：GY-521 / MPU6050**） |
| `software/battery.md` | ✅ 当前 | nRF51 ADC → 0x03 帧 → 飞控滤波/报警/禁止解锁/分级缓降；TLM → 手柄四页 UI（H/D 电量） |
| `software/protocol.md` | ✅ 当前 | 帧格式未变（新增 `0x03` 电池帧） |
| `software/blackbox.md` | 🟡 待硬件验证 | G3：250 Hz × 10 s RAM 记录；SWD 导出 CSV；必须上锁 |
| `software/motor-trim.md` | 🟡 待飞行验证 | 每路推力偏置；cfg v2 掉电保存；`mtrim` 迭代 |
| `software/preflight.md` | 🟡 待硬件验证 | G18：IMU/电池/RC/参数自检；FAIL 禁止解锁（-4） |
| `software/flash-map.md` | ✅ 当前 | F411 扇区表、47 KB 硬预算/44 KB 软预算、护栏 |
| `links/wired-link.md` | ✅ 当前 | 2026-11-30：双向链路已实测（上行 100 帧/秒 + 下行 TLM 10 Hz） |
| `links/wireless-plan.md` | ✅ 当前 | U1 故障已定性 |
| `tuning/*.md` | ✅ 当前 | 方法稳定 |
| `log/debug-log.md` | ✅ 当前 | 追加式，只增不改（67 条） |

**约定**：`📚 参考` = 内容可能过时，但保留了当时的依据；遇到冲突以 `✅ 当前` 的文档为准。

---

## 5. 文档之间的依赖关系

```
                        roadmap.md（要做什么）
                              │
        ┌─────────────────────┼──────────────────────┐
        ▼                     ▼                      ▼
 fc-debug-plan.md      hardware-design.md        architecture.md
 （怎么做）             （板子是什么）              （软件怎么分层）
        │                     │                      │
        │                     ├── pdf-notes.md       ▼
        │                     └── schematic-review   fc-framework.md
        ▼                                            │
 wired-link.md / wireless-plan.md ◄──────────────────┘
        │
        ▼
   imu.md / protocol.md / tuning/*
        │
        ▼
   debug-log.md（所有结论的原始记录）
```

---

## 6. 2026-11-27 的目录调整（一次性）

| 变化 | 原因 |
|---|---|
| 14 个文件从平铺 → 6 个子目录 | 平铺看不出逻辑；现在"计划/硬件/软件/链路/调参/日志"一眼分开 |
| `hardware.md` → `hardware/pdf-notes.md` | 名字看不出它是"PDF 解读笔记"，易与 `hardware-design.md` 混淆 |
| 所有相对链接自动改写 | 移动文件后链接不能断（已全量校验：0 失效） |
| `architecture.md` §5/§6 改为指针 | 原来与 `roadmap.md` 重复，两边容易不同步 |
| `fc-debug-plan.md` §0 加状态指针 | 同上：**状态只认 `roadmap.md`** |

> 同一批操作中，`plan/roadmap.md`、`plan/fc-debug-plan.md`、`hardware/hardware-design.md`
> 被一个写错的批量脚本截断；`roadmap.md` 与另两份已按源资料重建，
> 详细经过记在 `log/debug-log.md` #37。
