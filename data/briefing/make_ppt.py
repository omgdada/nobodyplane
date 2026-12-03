# -*- coding: utf-8 -*-
"""nobodyplane technical report deck builder (python-pptx)."""
import os, sys
from pptx import Presentation
from pptx.util import Inches, Pt
from pptx.dml.color import RGBColor
from pptx.enum.text import PP_ALIGN, MSO_ANCHOR
from pptx.enum.shapes import MSO_SHAPE
from pptx.oxml.ns import qn

sys.stdout.reconfigure(encoding="utf-8")

NAVY = RGBColor(0x0F, 0x3D, 0x46)
NAVY2 = RGBColor(0x17, 0x53, 0x5E)
INK = RGBColor(0x1B, 0x3A, 0x44)
GREY = RGBColor(0x6A, 0x87, 0x91)
LIGHT = RGBColor(0xF6, 0xFA, 0xFB)
WHITE = RGBColor(0xFF, 0xFF, 0xFF)
CYAN = RGBColor(0x12, 0xA5, 0x94)
GREEN = RGBColor(0x2E, 0x9E, 0x7B)
AMBER = RGBColor(0xE2, 0xA0, 0x3C)
RED = RGBColor(0xD4, 0x5B, 0x5B)
FONT = "微软雅黑"
MONO = "Consolas"


def solid(shape, color):
    shape.fill.solid()
    shape.fill.fore_color.rgb = color


def noline(shape):
    shape.line.fill.background()


def tx(s, l, t, w, h, text, size=16, color=INK, bold=False, align=PP_ALIGN.LEFT,
       anchor=MSO_ANCHOR.TOP, font=FONT, spacing=1.15, italic=False):
    box = s.shapes.add_textbox(Inches(l), Inches(t), Inches(w), Inches(h))
    tf = box.text_frame
    tf.word_wrap = True
    tf.margin_left = tf.margin_right = 0
    tf.margin_top = tf.margin_bottom = 0
    tf.vertical_anchor = anchor
    lines = text.split("\n")
    for i, line in enumerate(lines):
        p = tf.paragraphs[0] if i == 0 else tf.add_paragraph()
        p.alignment = align
        p.line_spacing = spacing
        r = p.add_run()
        r.text = line
        f = r.font
        f.name, f.size, f.bold, f.italic = font, Pt(size), bold, italic
        f.color.rgb = color
        rpr = r._r.get_or_add_rPr()
        ea = rpr.find(qn("a:ea"))
        if ea is None:
            ea = rpr.makeelement(qn("a:ea"), {})
            rpr.append(ea)
        ea.set("typeface", FONT)
    return box


def rect(s, l, t, w, h, fill, radius=None, shape=MSO_SHAPE.RECTANGLE):
    if radius is not None:
        shape = MSO_SHAPE.ROUNDED_RECTANGLE
    sp = s.shapes.add_shape(shape, Inches(l), Inches(t), Inches(w), Inches(h))
    solid(sp, fill)
    noline(sp)
    if radius is not None:
        try:
            sp.adjustments[0] = radius
        except Exception:
            pass
    sp.text_frame.word_wrap = True
    return sp


def rule(s, l, t, w, color=CYAN, h=0.045):
    rect(s, l, t, w, h, color)


def page(bg=LIGHT):
    s = prs.slides.add_slide(prs.slide_layouts[6])
    rect(s, 0, 0, 13.333, 7.5, bg)
    return s


def header(s, kicker, title, dark=False):
    c1 = CYAN if dark else CYAN
    c2 = WHITE if dark else INK
    tx(s, 0.75, 0.42, 6, 0.3, kicker, 11, c1, True)
    tx(s, 0.75, 0.72, 11.8, 0.6, title, 30, c2, True)
    rule(s, 0.75, 1.44, 1.1, CYAN)
    rect(s, 1.95, 1.44, 10.6, 0.045, RGBColor(0xDD, 0xE8, 0xEA))


def footer(s, n, dark=False):
    c = RGBColor(0x5F, 0x7C, 0x84)
    tx(s, 0.75, 6.95, 6, 0.3, "nobodyplane  ·  自制四轴无人机技术汇报", 9, c)
    tx(s, 11.6, 6.95, 1.0, 0.3, "%02d" % n, 10, c, True, PP_ALIGN.RIGHT)


prs = Presentation()
prs.slide_width = Inches(13.333)
prs.slide_height = Inches(7.5)

# ---------------------------------------------------------------- 1 cover
s = page(RGBColor(0xF7, 0xFB, 0xFB))
rect(s, 0, 0, 0.22, 7.5, CYAN)
rect(s, 8.55, 0, 4.78, 7.5, RGBColor(0xE4, 0xF1, 0xEF))
rect(s, 8.55, 0, 0.03, 7.5, RGBColor(0xC9, 0xE4, 0xDF))
rule(s, 8.95, 0.98, 0.9, CYAN)
tx(s, 8.95, 1.16, 3.4, 0.35, "TECHNICAL  REPORT", 11, CYAN, True)
tx(s, 8.95, 1.78, 3.6, 3.2,
   "手柄\nSTM32F103 + FreeRTOS\n\n机体\nSTM32F411 + FreeRTOS\n+ nRF51 网桥\n\nMPU6050 · 4× 有刷电机",
   13, RGBColor(0x3F, 0x62, 0x6B), False, spacing=1.2)
tx(s, 8.95, 6.1, 3.6, 0.5, "v0.8  ·  2026-12-03", 11, CYAN, True)

tx(s, 1.0, 1.55, 7.2, 0.5, "STEP 0 → 6  ·  从协议原型到闭环飞控", 13, CYAN, True)
tx(s, 1.0, 2.05, 7.4, 1.3, "nobodyplane", 62, INK, True)
rule(s, 1.05, 3.42, 2.0, CYAN, 0.06)
tx(s, 1.0, 3.75, 7.2, 1.0, "自制小型四轴无人机\n双板嵌入式方案 · 技术汇报", 26,
   RGBColor(0x2F, 0x57, 0x60), True, spacing=1.35)
tx(s, 1.0, 5.55, 7.2, 0.9,
   "协议层 / 链路层 / 控制层分层实现  ·  双板 FreeRTOS · 飞控 983 Hz 控制任务\n"
   "全部关键参数用 SWD 在真机上实测验证",
   12.5, GREY, spacing=1.5)

# ---------------------------------------------------------------- 2 arch
s = page()
header(s, "01   SYSTEM", "系统架构：两块板，四层分工")
card = rect(s, 0.75, 1.85, 6.05, 1.55, NAVY, 0.06)
tx(s, 1.02, 2.02, 3.4, 0.3, "手柄板", 15, CYAN, True)
tx(s, 1.02, 2.33, 3.6, 0.3, "STM32F103C8T6 · FreeRTOS 7 任务", 10, RGBColor(0x7C, 0x99, 0x9F), font=MONO)
for i, (t, sub) in enumerate([("摇杆 ADC", "100 Hz"), ("按键 / 电池", "输入整形"), ("RC 打包", "1 kHz"), ("OLED", "10 Hz")]):
    x = 1.02 + i * 1.42
    rect(s, x, 2.72, 1.28, 0.52, NAVY2, 0.12)
    tx(s, x + 0.08, 2.80, 1.12, 0.2, t, 9.5, WHITE, True, PP_ALIGN.CENTER)
    tx(s, x + 0.08, 3.00, 1.12, 0.2, sub, 8, CYAN, align=PP_ALIGN.CENTER)

tx(s, 0.75, 3.45, 6.05, 0.3, "▼  2.4 GHz 无线（本次改走有线 UART）   ▼", 9.5, GREY, True, PP_ALIGN.CENTER)

card = rect(s, 0.75, 3.85, 6.05, 2.5, WHITE, 0.05)
rect(s, 0.75, 3.85, 0.07, 2.5, CYAN)
tx(s, 1.02, 4.00, 3.4, 0.3, "机体板", 15, INK, True)
tx(s, 1.02, 4.31, 3.4, 0.3, "STM32F411CEU6 · 96 MHz · FreeRTOS", 10, GREY, font=MONO)
chain = ["接收校验", "安全状态机", "姿态解算", "串级 PID", "混控", "4×PWM"]
for i, name in enumerate(chain):
    y = 4.72 + i * 0.27
    rect(s, 1.02, y, 0.16, 0.16, CYAN if i < 5 else AMBER, shape=MSO_SHAPE.OVAL)
    tx(s, 1.30, y - 0.04, 1.6, 0.26, name, 10.5, INK)
tx(s, 2.95, 4.66, 3.6, 1.9,
   "FreeRTOS 7 任务：ctl 983 Hz\n"
   "MPU6050 (软 I2C) → 姿态\n"
   "nRF51 → 电池电压 5 Hz\n"
   "状态回传 TLM 10 Hz",
   9.5, GREY, spacing=1.9)

tx(s, 7.25, 1.85, 5.4, 0.3, "四层拆分：换硬件只改最下面一层", 12.5, INK, True)
layers = [("输入 / 输出层", "ADC · 按键 · OLED · PWM", CYAN),
          ("协议层（两侧共用）", "16 B RC 帧 · CRC8/16 · 必须一字不差", GREEN),
          ("链路层", "nRF24 SPI 发送 / UART 透传", AMBER),
          ("控制层", "状态机 · 姿态 · PID · 混控 · 失效保护", RED)]
for i, (name, sub, col) in enumerate(layers):
    y = 2.35 + i * 1.02
    rect(s, 7.25, y, 5.35, 0.85, WHITE, 0.08)
    rect(s, 7.25, y, 0.06, 0.85, col)
    tx(s, 7.52, y + 0.14, 4.9, 0.28, name, 12.5, INK, True)
    tx(s, 7.52, y + 0.45, 4.9, 0.28, sub, 9.5, GREY)
tx(s, 7.25, 6.45, 5.35, 0.3, "双板 FreeRTOS：飞控 ctl 任务 983 Hz（TIM3 通知），循环内绝不阻塞", 9.5, CYAN, True)
footer(s, 2)

# ---------------------------------------------------------------- 3 progress
s = page()
header(s, "02   STATUS", "项目进度：能飞之前，先把每一段打通")
rows = [
    ("P1", "两块板“活过来”：烧录 / 串口 / OLED / 摇杆 / 按键 / LED", "完成", GREEN),
    ("P2", "传感器：板载 MPU9250 加速度计坏（换过 2 颗），等 GY-521 模块", "阻塞", RED),
    ("P3", "四路电机 + 转向 + 死区：M2 已修（R22）、MOS 换 AO3400", "完成", GREEN),
    ("P4", "无线：手柄 U1 的 VDD_PA 内部断路，需换芯片（暂用有线）", "阻塞", RED),
    ("P5", "双向链路：上行 100.1 帧/秒、下行 TLM 10 Hz，CRC 零错", "完成", GREEN),
    ("P6", "姿态闭环：软件完成（串级 PID / 983 Hz），等真实 IMU", "验证中", AMBER),
    ("P7", "首次悬停：依赖 P2 + 推力曲线标定", "待开始", RGBColor(0x9A, 0xB2, 0xB6)),
    ("P8", "安全保护：失控 / 急停 / 翻转 / 低压禁止解锁 + 分级缓降", "完成", GREEN),
]
for i, (pid, desc, st, col) in enumerate(rows):
    y = 1.78 + i * 0.502
    rect(s, 0.75, y, 11.8, 0.43, WHITE, 0.12)
    rect(s, 0.75, y, 0.055, 0.43, col)
    tx(s, 1.00, y + 0.09, 0.7, 0.3, pid, 12.5, col, True, font=MONO)
    tx(s, 1.72, y + 0.095, 8.9, 0.3, desc, 11, INK)
    rect(s, 10.75, y + 0.09, 1.05, 0.24, col, 0.5)
    tx(s, 10.75, y + 0.12, 1.05, 0.22, st, 8.5, WHITE, True, PP_ALIGN.CENTER)

stats = [("15", "单元测试用例"), ("58 条", "调试记录归档"), ("983 Hz", "飞控控制任务"), ("2 板", "已迁移 FreeRTOS")]
for i, (num, label) in enumerate(stats):
    x = 0.75 + i * 3.02
    rect(s, x, 5.86, 2.82, 0.72, NAVY, 0.10)
    tx(s, x + 0.22, 5.94, 1.5, 0.35, num, 17, CYAN, True)
    tx(s, x + 0.22, 6.31, 2.3, 0.25, label, 9, RGBColor(0xA8, 0xC6, 0xC9))
footer(s, 3)

# ---------------------------------------------------------------- 4 fc
s = page()
header(s, "03   FLIGHT  CONTROL", "飞控核心：FreeRTOS 983 Hz 控制任务，逐项实测")

tx(s, 0.75, 1.78, 6.4, 0.3, "ctl 任务每次触发（TIM3 通知 ≈ 1 ms）内的固定流水线", 12, INK, True)
steps = ["读陀螺", "姿态解算", "串级 PID", "混控", "限幅死区", "PWM 输出"]
for i, name in enumerate(steps):
    x = 0.75 + i * 1.07
    fill = NAVY if i < 3 else NAVY2
    rect(s, x, 2.18, 0.92, 0.78, fill, 0.10)
    tx(s, x + 0.06, 2.47, 0.80, 0.25, name, 8.5, WHITE, True, PP_ALIGN.CENTER)
    if i < 5:
        tx(s, x + 0.92, 2.50, 0.16, 0.2, "›", 14, CYAN, True, PP_ALIGN.CENTER)

tx(s, 0.75, 3.08, 6.4, 0.3, "双板 FreeRTOS 同构：7 任务，优先级 7..1，IWDG 心跳看门", 11, GREY, True)
rect(s, 0.75, 3.42, 6.42, 1.12, WHITE, 0.06)
tx(s, 0.98, 3.55, 6.0, 0.9,
   "手柄：input 100 Hz · rc 1 kHz · tlm · ui · mon\n"
   "机体：ctl 983 Hz · imu 100 Hz · batt · tlm · mon\n"
   "millis() = xTaskGetTickCount()，delay_ms() 用 DWT",
   10, INK, spacing=1.5)

tx(s, 0.75, 4.72, 6.4, 0.3, "串级结构：角度环（外）→ 角速度环（内）", 11, GREY, True)
rect(s, 0.75, 5.05, 6.42, 1.18, NAVY, 0.06)
tx(s, 0.98, 5.18, 6.0, 1.1,
   "摇杆 → 目标角 ±30° → 角度环 P ×6.0 → 期望角速度 ±300°/s\n"
   "→ 角速度环 PID → ±400‰ 控制量 → X 型混控 → 4 路占空比",
   10.5, RGBColor(0xA7, 0xE6, 0xDF), spacing=1.4)
tx(s, 0.75, 6.38, 6.4, 0.3, "死区实测（1S 满电）：M1/M2 = 80‰，M4 = 130‰，M3 = 150‰", 9.5, GREY)

tx(s, 7.55, 1.78, 5.0, 0.3, "SWD 实测验证（2026-11-23 全部通过）", 12, INK, True)
checks = [("P", "kp = 1.0，阶跃 +50°/s", "输出 −50（理论 −50）"),
          ("I", "ki = 0.5，累计 2929 循环", "输出 −74（理论 −73.2）"),
          ("D", "kd = 0.01，三角波 ±1000°/s²", "输出 ±9（理论 ±10）")]
for i, (k, cond, res) in enumerate(checks):
    y = 2.18 + i * 1.10
    rect(s, 7.55, y, 5.0, 0.94, WHITE, 0.08)
    rect(s, 7.55, y, 0.06, 0.94, GREEN)
    tx(s, 7.80, y + 0.10, 0.4, 0.35, k, 16, GREEN, True, font=MONO)
    tx(s, 8.28, y + 0.12, 4.0, 0.28, cond, 9.5, GREY)
    tx(s, 8.28, y + 0.44, 4.0, 0.3, res, 12, INK, True)
rect(s, 7.55, 5.55, 5.0, 0.85, RGBColor(0xE7, 0xF4, 0xF2), 0.08)
tx(s, 7.80, 5.68, 4.6, 0.6,
   "2026-12-02 双板迁入 FreeRTOS：实测 100 fps 遥测\n"
   "1600 B/s 有线链路零丢帧，IWDG 心跳全员到位", 9.5, RGBColor(0x1D, 0x6B, 0x62), spacing=1.4)
footer(s, 4)

# ---------------------------------------------------------------- 5 safety
s = page()
header(s, "04   SAFETY", "安全设计：把“不该转”的情况写进代码")
states = [("BOOT", "上电自检", NAVY2), ("DISARMED", "电机不转", NAVY), ("ARMED", "电机怠速", NAVY), ("FLYING", "姿态闭环", CYAN)]
for i, (name, sub, col) in enumerate(states):
    x = 0.75 + i * 3.03
    rect(s, x, 1.82, 2.45, 0.86, col, 0.10)
    tx(s, x + 0.20, 1.96, 2.05, 0.3, name, 13, WHITE, True, font=MONO)
    tx(s, x + 0.20, 2.28, 2.05, 0.28, sub, 9, RGBColor(0xA8, 0xC6, 0xC9))
    if i < 3:
        tx(s, x + 2.45, 1.96, 0.58, 0.5, "›", 16, CYAN, True, PP_ALIGN.CENTER)
tx(s, 0.75, 2.72, 12.11, 0.26,
   "自检通过  →  长按解锁 1 s 且油门最低  →  推油门进入闭环；收油门 3 s 判定落地并锁桨",
   9, GREY, True)

rect(s, 0.75, 3.06, 12.11, 0.68, RGBColor(0xFB, 0xF2, 0xE4), 0.08)
rect(s, 0.75, 3.06, 0.06, 0.68, AMBER)
tx(s, 1.02, 3.18, 11.6, 0.5,
   "FAILSAFE   丢包 > 200 ms → 姿态回平 + 油门缓降；> 1 s → 直接停桨（宁可掉下来，也不飞走）",
   11.5, RGBColor(0x8F, 0x63, 0x22), True)

rules = [("解锁条件", "油门 < 5% 且解锁键持续 1 s，防止上电就打桨"),
         ("丢包保护", "连续 200 ms 无有效帧 → 失效保护，姿态回平缓降"),
         ("姿态异常", "横滚/俯仰 > 60° 持续 0.5 s → 停桨，避免烧电机"),
         ("低压保护", "nRF51 采样电压（5 Hz 帧）→ 报警，低压禁止解锁，可选分级缓降"),
         ("上电静默", "GPIO 初始化完成前栅极保持下拉，电机不动"),
         ("看门狗", "IWDG 2 s，mon 任务校验全员心跳后才喂狗；卡死自动复位")]
for i, (name, desc) in enumerate(rules):
    col_i, row_i = i % 2, i // 2
    x = 0.75 + col_i * 6.13
    y = 3.94 + row_i * 0.92
    rect(s, x, y, 5.95, 0.80, WHITE, 0.08)
    tx(s, x + 0.22, y + 0.11, 0.34, 0.3, "0%d" % (i + 1), 10, CYAN, True, font=MONO)
    tx(s, x + 0.68, y + 0.09, 1.5, 0.3, name, 11.5, INK, True)
    tx(s, x + 0.68, y + 0.40, 5.05, 0.3, desc, 9.5, GREY)
footer(s, 5)

# ---------------------------------------------------------------- 6 hardware
s = page()
header(s, "05   HARDWARE", "硬件实测偏差：文档与板子不一致的地方")
rect(s, 0.75, 1.72, 12.11, 0.62, RGBColor(0xFB, 0xF2, 0xE4), 0.06)
rect(s, 0.75, 1.72, 0.06, 0.62, AMBER)
tx(s, 1.02, 1.83, 11.6, 0.4,
   "影响最大的一条：机体晶振实测 16 MHz（原理图写 8 MHz）→ 真实 SYSCLK 是 96 MHz，波特率全部重算",
   10.5, RGBColor(0x8F, 0x63, 0x22), True)

rows = [("机体", "R22", "装成 100 Ω，应为 10 kΩ", "M2 不转 —— 已换好", GREEN),
        ("机体", "C16 / VCAP1", "装成 104 (100 nF)，应为 2.2 µF", "内核稳压余量不足 —— 待换", AMBER),
        ("机体", "MPU9250", "板载 IMU 的 I2C 全地址无应答，供电/上拉/地址均正常", "疑似 QFN 虚焊 → 改外挂 MPU6050", RED),
        ("机体", "NRST", "多电机同转时被 EMI 拉低，MCU 复位", "nRF51 主动拉高 → 连续 30 s 零复位", GREEN),
        ("手柄", "R1", "装成 33 kΩ，应为 22 kΩ", "发射功率不足 —— 已换 22 kΩ", GREEN),
        ("手柄", "U1 (nRF24)", "VDD_PA 内部断路，功放无输出", "射频完全出不去 → 改走有线 UART", RED)]
COLS = [(0.85, 0.85), (1.72, 2.30), (4.10, 4.30), (8.55, 4.10)]
for j, head in enumerate(["板", "位置", "实测问题", "影响 / 现状"]):
    tx(s, COLS[j][0], 2.40, COLS[j][1], 0.26, head, 9, RGBColor(0x8A, 0xA3, 0xA8), True)
rect(s, 0.85, 2.68, 11.85, 0.012, RGBColor(0xD6, 0xE4, 0xE6))
for i, (brd, pos, prob, imp, col) in enumerate(rows):
    y = 2.78 + i * 0.60
    tx(s, COLS[0][0], y + 0.14, 0.7, 0.28, brd, 9, GREY, True)
    tx(s, COLS[1][0], y + 0.12, 2.3, 0.28, pos, 10, INK, True, font=MONO)
    tx(s, COLS[2][0], y + 0.13, 4.3, 0.28, prob, 9.5, GREY)
    tx(s, COLS[3][0], y + 0.13, 4.1, 0.28, imp, 9.5, col, True)
    if i < len(rows) - 1:
        rect(s, 0.85, y + 0.52, 11.85, 0.008, RGBColor(0xE2, 0xEC, 0xEE))
tx(s, 0.75, 6.52, 12.11, 0.4,
   "结论：6 处偏差全部逐条记入 docs/log/debug-log.md（共 58 条，最后一条 2026-12-03），每条都有“现象 → 排查 → 根因 → 修法”。",
   10, GREY)
footer(s, 6)

# ---------------------------------------------------------------- 7 tools
s = page()
header(s, "06   TOOLING", "调试工具链：每一段都能单独验证")
cols = [("硬件在环 · SWD", "按符号名取值，不用手算地址", CYAN,
         ["fc.py status", "fc.py arm / disarm", "fc.py sim 2 50",
          "fc.py motor 3 200 3", "fc.py ramp 1000 1400 50 4"], "一条连接搞定读状态、改参数、跑模拟 IMU、油门爬升标推力"),
        ("无硬件验证 · PC", "改逻辑先在这里回归", GREEN,
         ["proto.py", "simulator.py --demo", "unittest discover -s tests"], "sim/flight.py 是飞控 Python 原型，逐函数翻译成 C"),
        ("数据 · 日志", "把“抖”翻译成频率和元凶", AMBER,
         ["pid_step.py --mode rate --sweep", "log_analyze.py flight.csv"], "按振荡频率分类，直接点名最可能的环节")]
for i, (title, sub, col, cmds, note) in enumerate(cols):
    x = 0.75 + i * 4.07
    rect(s, x, 1.85, 3.87, 3.35, WHITE, 0.05)
    rect(s, x, 1.85, 3.87, 0.075, col)
    tx(s, x + 0.26, 2.02, 3.4, 0.3, title, 13.5, INK, True)
    tx(s, x + 0.26, 2.34, 3.4, 0.28, sub, 9.5, GREY)
    rect(s, x + 0.26, 2.72, 3.35, 1.62, NAVY, 0.05)
    tx(s, x + 0.40, 2.82, 3.1, 1.45, "\n".join(["$ " + c for c in cmds]), 9,
       RGBColor(0xA7, 0xE6, 0xDF), font=MONO, spacing=1.55)
    tx(s, x + 0.26, 4.55, 3.35, 0.6, note, 9, GREY, spacing=1.4)

rect(s, 0.75, 5.55, 12.11, 0.85, RGBColor(0xE8, 0xF2, 0xF4), 0.06)
rect(s, 0.75, 5.55, 0.06, 0.85, CYAN)
tx(s, 1.02, 5.67, 11.6, 0.6,
   "踩过的坑：两块 ST-Link 已按 IDCODE 分清（0x431 = 机体 / 0x410 = 手柄），多进程抢探针会造出假象；\n"
   "每次新连接都会复位目标，所以计数器要用 probe.py 在同一次连接里读两次。",
   9.5, RGBColor(0x1A, 0x5C, 0x6D), spacing=1.4)
footer(s, 7)

# ---------------------------------------------------------------- 8 next
s = page(RGBColor(0xF7, 0xFB, 0xFB))
rect(s, 0, 0, 0.22, 7.5, CYAN)
tx(s, 0.95, 0.62, 6, 0.3, "07   NEXT", 11, CYAN, True)
tx(s, 0.95, 0.94, 10.5, 0.6, "下一步：从“电机会转”到“能悬停”", 30, INK, True)
rule(s, 1.0, 1.66, 1.1, CYAN)

steps = [("A", "补硬件", "换 C16 为 2.2 µF；插上 GY-521（MPU6050）模块接通真实姿态"),
         ("B", "标推力", "电子秤 + 油门爬升，做四路推力曲线，定悬停油门"),
         ("C", "调内环", "试飞架上只开 P，扫 Kp；出现高频抖动即到上限"),
         ("D", "试飞", "室内、护罩、低高度，目标：稳定悬停 10 秒")]
for i, (k, name, desc) in enumerate(steps):
    y = 2.00 + i * 1.02
    tx(s, 1.00, y + 0.02, 0.5, 0.35, k, 15, CYAN, True, font=MONO)
    tx(s, 1.62, y, 2.0, 0.3, name, 14, INK, True)
    tx(s, 3.90, y + 0.03, 7.0, 0.4, desc, 11.5, GREY)
    rect(s, 1.0, y + 0.52, 9.85, 0.012, RGBColor(0xD6, 0xE4, 0xE6))

rect(s, 11.15, 3.15, 1.60, 1.60, NAVY, 0.12)
tx(s, 11.15, 3.57, 1.60, 0.4, "P7", 22, WHITE, True, PP_ALIGN.CENTER, font=MONO)
tx(s, 11.15, 4.07, 1.60, 0.3, "悬停", 10, RGBColor(0x8F, 0xD8, 0xCC), True, PP_ALIGN.CENTER)

footer(s, 8)

rule(s, 1.0, 6.05, 1.0, CYAN)
tx(s, 1.0, 6.20, 11.4, 0.8,
   "“能飞起来”不是靠调出一个好 Kp，而是靠把每一段都做成可以单独验证的模块。",
   14, RGBColor(0x2F, 0x57, 0x60), italic=True)

notes = [
    "开场：自制小型四轴，手柄 + 机体两块板，双板都已跑 FreeRTOS，从协议原型一路做到闭环飞控。",
    "讲分层：协议层两侧共用、必须一字不差；链路层换模块只动这一层。飞控是 983 Hz 的 ctl 任务，循环里不许阻塞。",
    "进度：P5 双向链路打通（上行 100 帧/秒、下行 TLM 10 Hz 零 CRC 错），P8 安全保护全部台架验证，P6 软件就绪只等 IMU。",
    "飞控：P/I/D 三项都用模拟 IMU 单独测过，实测值和理论值吻合；12 月初双板迁入 FreeRTOS，实测零丢帧。",
    "安全：丢包 200 ms 回平、1 s 停桨；电压在 nRF51 侧采样，低压禁止解锁。宁可掉下来，也不让它飞走。",
    "硬件：原理图和板子不一致的地方都靠实测确认，晶振 16 MHz 这条影响最大；调试记录已归档 58 条。",
    "工具链：能飞的关键不是调参天赋，而是每一段都有办法单独验证，fc.py 一条连接搞定全部真机操作。",
    "收尾：下一步 A 补硬件（C16 + GY-521）、B 标推力、C 调内环、D 试飞，目标是室内稳定悬停 10 秒。",
]
for i, sl in enumerate(prs.slides):
    sl.notes_slide.notes_text_frame.text = notes[i]

out = os.path.join(os.path.dirname(os.path.abspath(__file__)), "nobodyplane-技术汇报.pptx")
prs.save(out)
print("saved:", out, len(prs.slides.__iter__.__self__._sldIdLst))

