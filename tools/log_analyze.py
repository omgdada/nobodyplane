"""分析真机/模拟器的飞行日志，判断"抖"是哪个参数的问题。

日志格式：CSV，第一行是表头，100Hz 采样，至少要有 t 和 roll/pitch 两列。
    t,thr,roll,pitch,yawrate,m1,m2,m3,m4
    0.000,0.41,0.2,-0.1,0.0,0.45,0.45,0.45,0.45

用法：
    python tools/log_analyze.py flight.csv
    python tools/log_analyze.py flight.csv --window 3.0     # 只看第 3 秒到结尾
    python tools/log_analyze.py log.csv --simulate 0.012    # 用模拟器造一份日志先试试
"""

import argparse
import csv
import math
import os
import sys

try:
    sys.stdout.reconfigure(encoding="utf-8", errors="replace")
except Exception:
    pass

_ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
if _ROOT not in sys.path:
    sys.path.insert(0, _ROOT)


# ---------------------------------------------------------------- 读日志

def load_csv(path):
    rows = []
    with open(path, "r", encoding="utf-8", errors="replace") as f:
        reader = csv.DictReader(f)
        for r in reader:
            try:
                rows.append({k.strip(): float(v) for k, v in r.items() if k and v.strip() != ""})
            except ValueError:
                continue
    return rows


def column(rows, name):
    return [r.get(name, 0.0) for r in rows]


# ---------------------------------------------------------------- 分析

def detrend(vals, win):
    """减去移动平均，去掉慢漂移，只留下"抖"的部分。"""
    n = len(vals)
    if n == 0:
        return []
    out = []
    acc = 0.0
    for i in range(n):
        acc += vals[i]
        if i >= win:
            acc -= vals[i - win]
        k = min(i + 1, win)
        out.append(vals[i] - acc / k)
    return out


def zero_cross_freq(vals, dt):
    """用零交叉次数估主频率（Hz）。"""
    if len(vals) < 4:
        return 0.0
    crossings = 0
    prev = vals[0]
    for v in vals[1:]:
        if (prev <= 0 < v) or (prev >= 0 > v):
            crossings += 1
        prev = v
    duration = (len(vals) - 1) * dt
    if duration <= 0:
        return 0.0
    return crossings / (2.0 * duration)


def stats(vals):
    n = len(vals)
    if n == 0:
        return 0.0, 0.0, 0.0
    mean = sum(vals) / n
    var = sum((v - mean) ** 2 for v in vals) / n
    return mean, math.sqrt(var), max(vals) - min(vals)


# 各轴的最小峰峰值门限：低于它视为量化/噪声，不报振荡。
PP_MIN = {"roll": 2.0, "pitch": 2.0, "yawrate": 5.0}


def classify(freq, pp, rms, pp_min=3.0):
    """把一轴的抖动归类，并给出该改哪个参数。

    pp_min 是最小峰峰值门限：低于它视为量化/噪声，不给调参建议。
    roll/pitch 用度，yawrate 用 °/s，见 PP_MIN。
    """
    if pp < pp_min:
        return "稳", "不用动", "ok"

    if freq >= 4.0:
        return ("高频抖动 %.1fHz" % freq,
                "内环 Kp 太大（或 Kd 太大）。先把 Kp 降到 70%，Kd 减半再看",
                "high")
    if freq >= 1.5:
        return ("中频摆动 %.1fHz" % freq,
                "多半是 Kd 太大把噪声放大了。Kd 先减到 50%",
                "mid")
    if freq >= 0.4:
        return ("低频摆动 %.1fHz" % freq,
                "积分项 Ki 太大（典型的「喝醉划圈」）。Ki 减到 50%，必要时归零",
                "low")
    return ("慢漂 %.1fHz" % freq,
            "不是 PID 的事：检查重心、桨是否变形、电机是否松动",
            "slow")


# ---------------------------------------------------------------- 主流程

def analyze(rows, window=0.0):
    if len(rows) < 50:
        print("日志太短（%d 行），至少给 1 秒数据" % len(rows))
        return

    ts = column(rows, "t")
    dt = (ts[-1] - ts[0]) / (len(ts) - 1) if len(ts) > 1 else 0.01
    if dt <= 0:
        dt = 0.01

    start = 0
    if window > 0:
        for i, t in enumerate(ts):
            if t >= window:
                start = i
                break

    print("日志 %d 行，时长 %.1f s，采样约 %.0f Hz" % (
        len(rows) - start, (len(rows) - start) * dt, 1.0 / dt))
    print("")
    print("%-6s %-10s %-9s %-9s %s" % ("轴", "平均", "峰峰值", "抖动RMS", "判定"))
    print("-" * 78)

    verdicts = []
    for axis in ("roll", "pitch", "yawrate"):
        vals = column(rows, axis)[start:]
        if not any(vals):
            continue
        mean, rms, pp = stats(vals)
        det = detrend(vals, max(5, int(0.3 / dt)))
        f = zero_cross_freq(det, dt)
        label, advice, sev = classify(f, pp, rms, PP_MIN.get(axis, 3.0))
        print("%-6s %+8.2f  %8.2f  %8.2f  %s" % (axis, mean, pp, rms, label))
        verdicts.append((axis, label, advice, sev))

    print("")
    bad = [v for v in verdicts if v[3] != "ok"]
    if not bad:
        print("没有发现明显振荡。")
        return

    print("建议（一次只改一条，改完再飞一次）：")
    for axis, label, advice, sev in bad:
        print("  %-6s %s" % (axis, advice))

    print("")
    print("改完的下一步：小步试飞 10 秒，重新采一份日志，再跑一次这个脚本。")


def generate_demo(kp, path, seconds=6.0):
    """用模拟器造一份日志（故意用坏参数），方便先熟悉工具。"""
    from tools.proto import RCFrame, F_ARM
    from sim.flight import FlightController
    from sim.simulator import Physics

    fc = FlightController()
    fc.RATE_KP = kp
    fc.pid_r.kp = kp
    fc.pid_p.kp = kp
    phy = Physics()
    dt = 0.01
    seq = 0
    rows = []
    t = 0.0

    def step(thr, flags, roll=0):
        nonlocal seq, t
        rc = RCFrame(seq=seq, thr=int(1000 + thr * 1000), roll=roll, flags=flags)
        seq = (seq + 1) & 0xFF
        rc = RCFrame.unpack(rc.pack())
        fc.stick_roll = rc.roll / 500.0
        fc.stick_pitch = fc.stick_yaw = 0.0
        fc.update(rc, dt, link_ok=True)
        phy.step(fc.motors, dt)
        gyro, acc = phy.imu()
        fc.att.update(gyro, acc, dt)
        t += dt

    while t < 1.5:
        step(0.0, F_ARM)
    while t < 3.5:
        step(0.55, F_ARM)
    while t < 13.5:
        step(0.40, F_ARM, roll=60)         # 一直给一点横滚，让它忙起来
        rows.append({
            "t": round(t, 3), "thr": round(fc.thr_cmd, 3),
            "roll": round(phy.roll, 3), "pitch": round(phy.pitch, 3),
            "yawrate": round(phy.yaw_rate, 3),
            "m1": round(fc.motors.out[0], 3), "m2": round(fc.motors.out[1], 3),
            "m3": round(fc.motors.out[2], 3), "m4": round(fc.motors.out[3], 3),
        })

    with open(path, "w", encoding="utf-8", newline="") as f:
        w = csv.DictWriter(f, fieldnames=["t", "thr", "roll", "pitch", "yawrate",
                                          "m1", "m2", "m3", "m4"])
        w.writeheader()
        w.writerows(rows)
    print("已生成 %s：%d 行，%.1f 秒数据，Kp=%.4f" % (
        path, len(rows), len(rows) * dt, kp))


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("log", nargs="?", help="CSV 日志文件")
    ap.add_argument("--window", type=float, default=0.0, help="只分析这个时刻之后的数据")
    ap.add_argument("--simulate", type=float, metavar="KP",
                    help="先用模拟器造一份日志来试工具，参数是横滚 Kp")
    args = ap.parse_args()

    if args.simulate is not None:
        path = args.log or "demo_flight.csv"
        generate_demo(args.simulate, path)
        print("")
        analyze(load_csv(path), args.window)
        return

    if not args.log:
        ap.print_help()
        return
    if not os.path.exists(args.log):
        print("找不到文件：%s" % args.log)
        return
    analyze(load_csv(args.log), args.window)


if __name__ == "__main__":
    main()
