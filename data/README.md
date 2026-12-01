# data 目录说明

> 最后整理：2026-11-27。**改动前请先看"不要动"那一节。**

## 目录结构

```
data/
├── Ctrl.pdf              手柄板原理图（3 页）      ← 硬件源头，勿移
├── Flying.pdf            机体板原理图（5 页）      ← 硬件源头，勿移
├── net_ctrl.txt          手柄板网表（网络→元件-引脚）← 由 Ctrl.pdf 解析生成
├── net_flying.txt        机体板网表                 ← 由 Flying.pdf 解析生成
├── .fc_state             上次复位检测状态（tools/fc.py 读写）
├── png/                  原理图渲染截图（4~20 倍放大），供文档引用
├── pinout/               芯片/探针引脚图
│   ├── stlink-pinout.jpg       ST-Link 4 种线序对照
│   ├── stlink-pinout.md        同上，文字版
│   └── stm32f103-lqfp48-pinout.jpg  F103 LQFP48 引脚图（手柄 MCU 对照）
├── media/                照片与视频
│   ├── drone-photo.jpg        整机实物照（绿板 + 保护罩 + 电池）
│   ├── drone-hero.jpg         上面这张的方形裁切（760×760），README 顶部用
│   └── push-power-cla.mp4     推力/电流相关录像
└── briefing/             汇报材料（原 `汇报/`）
    ├── make_ppt.py            用 python-pptx 生成 8 页技术汇报
    ├── nobodyplane-技术汇报.pptx  生成结果（不要手改，会被覆盖）
    └── README.md              汇报内容说明
```

## ⚠️ 不要动的东西

| 文件 | 原因 |
|---|---|
| `Ctrl.pdf` / `Flying.pdf` | `AGENTS.md`、`README.md`、`firmware/*/Core/board.h`、`tools/netlist.py` 的示例都按这两个路径写 |
| `net_ctrl.txt` / `net_flying.txt` | 文档 §附录 A 与 `docs/hardware/*.md` 大量引用 |
| `png/` | `docs/hardware/hardware-design.md` 直接引用具体文件名（如 `crop_nrf_right.png`） |
| `.fc_state` | `tools/fc.py` 的硬编码路径（`data/.fc_state`），移了会导致"复位检测"失效 |

要动这几个，必须同步改：`AGENTS.md`、`README.md`、`docs/hardware/hardware-design.md`、
`firmware/*/Core/board.h` 的注释、`tools/fc.py`。

## 常用操作

```powershell
# 从原理图 PDF 重新生成网表
python tools\netlist.py data\Flying.pdf data\net_flying.txt
python tools\netlist.py data\Ctrl.pdf   data\net_ctrl.txt

# 坐标法复核引脚（页号 + 位号）
python tools\pinmap.py data\Flying.pdf 3 U6

# 重新生成汇报 PPT
python data\briefing\make_ppt.py
```

## 2026-11-27 整理记录

| 变化 | 说明 |
|---|---|
| `汇报/` → **`briefing/`** | 统一英文目录名 |
| 散图 → **`pinout/`** | 芯片/探针引脚图归一类 |
| `push-power-cla.mp4`、`919db898-….jpg` → **`media/`** | 后者改名为 `drone-photo.jpg`（无意义的 UUID 名） |
| 新增本文件 | 说明"哪些能动、哪些不能动" |

> 整理前已备份到 `%TEMP%\opencode\data_backup_20261127`。
