# 汇报材料

`nobodyplane-技术汇报.pptx` — 8 页技术汇报，16:9，医疗风格配色（青绿 / 薄荷 / 浅底）。
每页都带演讲备注，放映时用"演示者视图"可以看。

| 页 | 内容 |
|---|---|
| 1 | 封面（v0.8 · 2026-12-03，双板 FreeRTOS） |
| 2 | 系统架构：两块板 + 四层拆分 |
| 3 | 项目进度 P1–P8 |
| 4 | 飞控核心：FreeRTOS 983 Hz 控制任务、串级结构、P/I/D 实测 |
| 5 | 安全设计：状态机 + FAILSAFE + 6 条硬规则（含 nRF51 低压采样） |
| 6 | 硬件实测偏差（debug-log 已归档 61 条） |
| 7 | 调试工具链（fc.py / probe.py / PC 端回归） |
| 8 | 下一步 A–D |

## 重新生成

```powershell
python data\briefing\make_ppt.py
```

脚本用 python-pptx（已安装 1.0.2）直接画版式，输出就写在同目录下。改内容就改脚本里的
`header(...)` / `rows = [...]` / `notes = [...]`，不要手动改 pptx，否则下次重新生成会被覆盖。

数据来源：`README.md`、`docs/software/architecture.md`、`docs/software/fc-framework.md`、`docs/log/debug-log.md`。
改文档里的数字时，记得同步脚本第 4 页（P/I/D 实测值）和第 6 页（硬件偏差表）。
