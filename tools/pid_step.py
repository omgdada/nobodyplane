"""PID 调参工具：给横滚一个阶跃，看响应曲线，算指标。

用法：
    python tools/pid_step.py                     # 用当前默认参数
    python tools/pid_step.py --kp 0.005          # 改单个参数
    python tools/pid_step.py --kp 0.003 --ki 0 --kd 0.0001 --agile 1.0
    python tools/pid_step.py --sweep             # 自动扫一组 Kp，出对比表

指标说明：
    上升时间   从 10% 到 90% 目标角度用了多久（越小越跟手）
    超调       冲过目标角度多少 %（10~20% 比较舒服，>30% 就是"过冲发飘"）
    稳态误差   稳定后还差目标多少度（有积分项才会变成 0）
    振荡幅度   最后 1 秒里角度的峰峰值（<1° 算稳，>3° 就是"抖"）
"""

import argparse
import os
import sys

# Windows 控制台实际是 UTF-8，但 Python 3.8 会按 GBK 输出，这里纠正一下
try:
    sys.stdout.reconfigure(encoding="utf-8", errors="replace")
except Exception:
    pass

_ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
if _ROOT not in sys.path:
    sys.path.insert(0, _ROOT)

from tools.proto import RCFrame, State, F_ARM
from sim.flight import FlightController
from sim.simulator import Physics

DT = 0.01
HOVER_THR = 0.40        # 模拟器里的悬停油门
SETTLE_SEC = 6.0        # 阶跃后观察多久
STEP_AT = 1.0           # 起飞后第几秒给阶跃


class Bench:
    """和 tests/test_flight.py 里的 Rig 一样的闭环，外加参数注入。"""

    def __init__(self, kp, ki, kd, angle_kp, agile=1.0, ki_yaw=0.0, kp_yaw=0.002):
        self.fc = FlightController()
        self.fc.RATE_KP = kp
        self.fc.RATE_KI = ki
        self.fc.RATE_KD = kd
        self.fc.ANGLE_KP = angle_kp
        self.fc.ANGLE_MAX = 30.0 * agile
        self.fc.pid_r.kp, self.fc.pid_r.ki, self.fc.pid_r.kd = kp, ki, kd
        self.fc.pid_p.kp, self.fc.pid_p.ki, self.fc.pid_p.kd = kp, ki, kd
        self.fc.pid_y.kp, self.fc.pid_y.ki = kp_yaw, ki_yaw
        self.phy = Physics()
        self.seq = 0

    def step(self, thr, flags, roll=0, pitch=0, yaw=0, link=True):
        rc = RCFrame(seq=self.seq, thr=int(1000 + thr * 1000),
                     roll=roll, pitch=pitch, yaw=yaw, flags=flags)
        self.seq = (self.seq + 1) & 0xFF
        rc = RCFrame.unpack(rc.pack())
        delivered = rc if link else None
        if delivered:
            self.fc.stick_roll = delivered.roll / 500.0
            self.fc.stick_pitch = delivered.pitch / 500.0
            self.fc.stick_yaw = delivered.yaw / 500.0
        self.fc.update(delivered, DT, link_ok=delivered is not None)
        self.phy.step(self.fc.motors, DT)
        gyro, acc = self.phy.imu()
        self.fc.att.update(gyro, acc, DT)


def run_step(kp=0.0035, ki=0.0008, kd=0.00002, angle_kp=6.0, agile=1.0,
             stick=250, axis="roll", mode="angle"):
    """起飞 -> 悬停 -> 给阶跃 -> 记录角度（或角速度）。"""
    b = Bench(kp, ki, kd, angle_kp, agile)
    flags = F_ARM | (0x10 if mode == "rate" else 0)   # 0x10 = F_MODE 手动

    # 解锁 + 起飞
    for _ in range(int(1.5 / DT)):
        b.step(0.0, flags)
    if b.fc.state != State.ARMED:
        raise RuntimeError("解锁失败，检查参数是否破坏了状态机")

    for _ in range(int(2.0 / DT)):
        b.step(0.55, flags)
    for _ in range(int(1.5 / DT)):
        b.step(HOVER_THR, flags)

    if mode == "rate":
        target = 200.0 * (stick / 500.0)      # 手动模式：摇杆 -> 目标角速度
    else:
        target = (30.0 * agile) * (stick / 500.0)

    ts, ys = [], []
    n = int(SETTLE_SEC / DT)
    for i in range(n):
        t = i * DT
        # 前 1 秒保持水平作为基准，之后一直保持阶跃（这样才看得出稳态）
        s = 0 if t < STEP_AT else stick
        if axis == "roll":
            b.step(HOVER_THR, flags, roll=s)
            y = b.phy.roll_rate if mode == "rate" else b.phy.roll
        elif axis == "pitch":
            b.step(HOVER_THR, flags, pitch=s)
            y = b.phy.pitch_rate if mode == "rate" else b.phy.pitch
        else:
            b.step(HOVER_THR, flags, yaw=s)
            y = b.phy.yaw_rate
        ts.append(t)
        ys.append(y)
    return ts, ys, target


def metrics(ts, ys, target):
    if abs(target) < 1e-6:
        return {}
    sign = 1.0 if target > 0 else -1.0
    y = [v * sign for v in ys]
    tgt = abs(target)

    t10 = t90 = None
    for t, v in zip(ts, y):
        if t < STEP_AT:
            continue
        if t10 is None and v >= 0.1 * tgt:
            t10 = t
        if t90 is None and v >= 0.9 * tgt:
            t90 = t
            break

    peak = max(y[len(y) // 2:]) if y else 0.0
    overshoot = (peak - tgt) / tgt * 100.0 if tgt else 0.0

    tail = [v for t, v in zip(ts, y) if t > ts[-1] - 1.0]
    ss_err = (sum(tail) / len(tail)) - tgt
    wobble = (max(tail) - min(tail)) if tail else 0.0

    return {
        "rise_ms": None if (t10 is None or t90 is None) else (t90 - t10) * 1000.0,
        "overshoot": overshoot,
        "ss_err": ss_err,
        "wobble": wobble,
        "peak": peak,
    }


def ascii_plot(ts, ys, target, width=64, height=15):
    """粗糙但够看的 ASCII 曲线。"""
    if not ys:
        return ""
    lo = min(min(ys), 0.0)
    hi = max(max(ys), target * 1.15, 0.1)
    span = hi - lo if hi > lo else 1.0

    grid = [[" "] * width for _ in range(height)]
    for r in range(height):
        val = hi - span * r / (height - 1)
        for c in range(0, width, 8):
            grid[r][c] = "."

    # 目标线
    if lo <= target <= hi:
        r = int(round((hi - target) / span * (height - 1)))
        for c in range(width):
            grid[r][c] = "-"

    step_col = int(STEP_AT / ts[-1] * (width - 1))
    for c in range(height):
        grid[c][step_col] = "|"

    n = len(ys)
    for i in range(width):
        idx = int(i * (n - 1) / (width - 1))
        v = ys[idx]
        r = int(round((hi - v) / span * (height - 1)))
        r = max(0, min(height - 1, r))
        grid[r][i] = "#"

    lines = ["%7.1f | %s" % (hi - span * r / (height - 1), "".join(grid[r]))
             for r in range(height)]
    lines.append("        +" + "-" * width)
    lines.append("         t=0" + " " * (width - 14) + "%.1fs" % ts[-1])
    return "\n".join(lines)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--kp", type=float, default=0.0035)
    ap.add_argument("--ki", type=float, default=0.0008)
    ap.add_argument("--kd", type=float, default=0.00002)
    ap.add_argument("--angle-kp", type=float, default=6.0)
    ap.add_argument("--agile", type=float, default=1.0, help="最大倾角倍率，1.0 = 30 度")
    ap.add_argument("--stick", type=int, default=250, help="阶跃量 -500..500")
    ap.add_argument("--axis", choices=["roll", "pitch", "yaw"], default="roll")
    ap.add_argument("--mode", choices=["angle", "rate"], default="angle",
                    help="angle=自稳角度模式（调外环/整体手感），rate=手动模式（调内环 Kp/Ki/Kd）")
    ap.add_argument("--no-plot", action="store_true")
    ap.add_argument("--csv", default="", help="把曲线存成 csv，可用 Excel 画图")
    ap.add_argument("--sweep", action="store_true", help="扫一组 Kp 做对比")
    args = ap.parse_args()

    if args.sweep:
        print("%-9s %-9s %-8s %-8s %s" % ("Kp", "rise(ms)", "overshoot", "ss_err", "verdict"))
        for kp in (0.0015, 0.0025, 0.0035, 0.005, 0.007, 0.010, 0.015):
            ts, ys, tgt = run_step(kp=kp, ki=args.ki, kd=args.kd,
                                   angle_kp=args.angle_kp, agile=args.agile,
                                   stick=args.stick, axis=args.axis, mode=args.mode)
            m = metrics(ts, ys, tgt)
            rise = m.get("rise_ms")
            rise_s = "%.0f" % rise if rise else "-"
            verdict = "太软" if (rise or 0) > 900 else ("抖" if m["wobble"] > 3 else "ok")
            if m["overshoot"] > 40:
                verdict = "过冲大"
            print("%-9.4f %-9s %-8.1f %-8.2f %s" % (
                kp, rise_s, m["overshoot"], m["ss_err"], verdict))
        return

    ts, ys, tgt = run_step(kp=args.kp, ki=args.ki, kd=args.kd,
                           angle_kp=args.angle_kp, agile=args.agile,
                           stick=args.stick, axis=args.axis, mode=args.mode)
    m = metrics(ts, ys, tgt)

    if not args.no_plot:
        print(ascii_plot(ts, ys, tgt))
        print()

    label = "目标角速度" if args.mode == "rate" else "目标角度"
    unit = " deg/s" if args.mode == "rate" else " deg"
    print("%s      %.2f%s" % (label, tgt, unit))
    print("Kp/Ki/Kd      %.4f / %.6f / %.6f" % (args.kp, args.ki, args.kd))
    print("上升时间      %s" % ("-" if m["rise_ms"] is None else "%.0f ms" % m["rise_ms"]))
    print("超调          %.1f %%" % m["overshoot"])
    print("稳态误差      %+.2f%s" % (m["ss_err"], unit))
    print("末段振荡      %.2f%s (峰峰值)" % (m["wobble"], unit))

    verdict = []
    if m["overshoot"] > 30:
        verdict.append("过冲太大 -> 降 Kp 或加 Kd")
    if m["wobble"] > 3:
        verdict.append("抖/持续振荡 -> 降 Kp 和 Ki")
    if m["rise_ms"] and m["rise_ms"] > 800:
        verdict.append("反应太慢 -> 加 Kp")
    if abs(m["ss_err"]) > 1.5:
        verdict.append("回不到目标 -> 加一点 Ki")
    if not verdict:
        verdict.append("可以了")
    print("建议          " + "；".join(verdict))

    if args.csv:
        with open(args.csv, "w", encoding="utf-8") as f:
            f.write("t,angle\n")
            for t, v in zip(ts, ys):
                f.write("%.3f,%.3f\n" % (t, v))
        print("曲线已存到    %s" % args.csv)


if __name__ == "__main__":
    main()
