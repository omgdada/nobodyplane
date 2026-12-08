# Flash 分区表与固件尺寸预算（F411CE）

> 2026-12-08。**改分区/改链接脚本/加 bootloader 前必须先改这张表。**
> 护栏代码：`STM32F411CEUx_FLASH.ld`、`Makefile`、`App/cfg.c`。

## 1. 扇区表（STM32F411CE，512 KB）

| 扇区 | 地址范围 | 大小 | 用途 |
|---|---|---|---|
| 0 | `0x08000000..0x08003FFF` | 16 KB | 固件 |
| 1 | `0x08004000..0x08007FFF` | 16 KB | 固件 |
| 2 | `0x08008000..0x0800BFFF` | 16 KB | 固件（末尾 1 KB 为 guard） |
| **3** | **`0x0800C000..0x0800FFFF`** | **16 KB** | **参数 cfg v2** |
| 4 | `0x08010000..0x0801FFFF` | 64 KB | 预留（bootloader / 日志） |
| 5~7 | `0x08020000..0x0807FFFF` | 128 KB ×3 | 预留 |

## 2. 固件预算

| 项 | 值 |
|---|---|
| 软预算（评审线） | **44 KB = 45,056 B**（`0x0800B000`） |
| 硬上限（链接失败） | **47 KB = 48,128 B**（`0x0800BC00`） |
| Guard band | `0x0800BC00..0x0800BFFF`（1 KB） |
| 默认构建当前 | **42,000 B（87.3% of hard）**，余 **6,128 B** |
| `IMU_SOFT=1` 当前 | 41,012 B（85.2%） |
| 旧 prebuilt | 36,352 B（75.5%，仍在上限内） |

## 3. 护栏

| 层 | 位置 | 行为 |
|---|---|---|
| 链接期 | `STM32F411CEUx_FLASH.ld` | `ASSERT(LOADADDR(.data)+SIZEOF(.data) <= 0x0800BC00)` |
| 构建期 | `Makefile` | bin > 47 KB 失败；> 44 KB 打印 WARNING |
| 运行期 | `cfg_save()` | 镜像末尾 > `0x0800C000` 返回 **-5**，拒绝擦除 |
| CI | `.github/workflows/ci.yml` | 正常构建 + 故意超限的 negative test 必须失败 |

## 4. 规则

- cfg 只放扇区 3；**不要**为了省事搬到扇区 4（64 KB 擦除可能超过 IWDG 2 s）。
- WRP/option bytes 目前**未启用**；启用前先写清升级解锁流程。
- 新增 G4~G17 功能前先看 CI 的 `flash image` 行；超过软预算必须评审。
- prebuilt 包也必须 < 47 KB；发版前核对。
- 加 bootloader/DFU（G12）时，APP 起始地址、VTOR、分区表全部重算，并更新本文件。
