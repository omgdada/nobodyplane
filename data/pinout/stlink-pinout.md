# LS ST-Link 引脚定义

> 来源：随机附带的引脚说明图（2026-11-24 调试 SWD 争夺问题时存档）。
> 注意：这是 LS 定制版 ST-Link，不是 ST 官方 Mini ST-Link。

## SWIM 接口（4 脚）

| 1 | 2 | 3 | 4 |
|---|---|---|---|
| VDDIN | DATA | GND | RESET |

（SWIM 是 STM8 用的，本项目的两颗芯片都用不上）

## JTAG 接口（20 脚，2×10）

| 3V3 | NC | NRST | TDO | NC | TCK | TMS | TDI | TRST | VCCIN |
|-----|----|------|-----|----|-----|-----|-----|------|-------|
| 19  | 17 | 15   | 13  | 11 | 9   | 7   | 5   | 3    | 1     |
| 20  | 18 | 16   | 14  | 12 | 10  | 8   | 6   | 4    | 2     |
| GND | GND | GND | GND | GND | GND | GND | GND | GND  | VCCIN |

- 奇数行 1~19，偶数行 2~20；1/20 脚 = VCCIN（电源输入脚，**目标板给 ST-Link 供电**）
- TCK = SWCLK，TMS = SWDIO（SWD 模式复用）

## SWD 调试（4 脚）

| GND | TCK | TMS | VCCIN |
|-----|-----|-----|-------|
| GND | SWCLK | SWDIO | 3.3V |

⚠️ **SWD 4 脚里没有 NRST**——用这组线时 `STM32_Programmer_CLI` 的
"Connect mode: Under Reset / Hardware reset" 实际够不到 NRST，复位靠软复位完成。

## 本项目接线（机体板 J1）

| 芯片 | J1 脚 | 信号 |
|---|---|---|
| STM32F411 | J1 pin3/4 | SWDIO/SWCLK（`tools/fc.py` 默认假设） |
| nRF51822 | J1 pin5/6 | SWDIO/SWCLK（`firmware/nrf51/Makefile` 注释） |

⚠️ 两颗芯片的 SWD 都引到 J1，**插的位置决定连上谁**：
- 2026-11-24 教训：给 nRF51 烧完 A1 固件后，4 脚 SWD 线若停在 5/6（或跨压 3~6），
  `pyocd -t cortex_m` 会应答 nRF51——读 STM32 RAM 全是乱码/0。
  判别方法：读 `0xE0042004`（DBGMCU_IDCODE），F411 应为 `0x10016419`，nRF51 读 0。
