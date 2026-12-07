"""机体黑匣子（G3）导出工具。

用法：
    python tools\\blackbox.py
    python tools\\blackbox.py --csv bb.csv
    python tools\\log_analyze.py bb.csv

安全：只在机体上锁时导出；armed 状态直接拒绝。
"""

import argparse
import datetime
import os
import struct
import sys

MAGIC = 0x3142424E          # "NBB1"
VERSION = 1
REC_FMT = "<H3h2h3h4B2B"  # 24 B
HDR_FMT = "<I6HII4f2i6f4B3h"  # 82 B fields
HDR_SIZE = 84               # C struct 尾部对齐 2 B

CSV_COLUMNS = [
    "t", "roll", "pitch", "yawrate",
    "gyro_r", "gyro_p", "pid_r", "pid_p", "pid_y",
    "m1", "m2", "m3", "m4", "flags",
]


def _u16(raw, off):
    return struct.unpack_from("<H", raw, off)[0]


def make_test_header():
    """测试辅助：生成一个合法的 84 B 头部。"""
    fields = (
        MAGIC, VERSION, 24, 250, 2500, 3, 0,
        1000, 1012,
        2.0, 0.0, 0.02, 6.0,
        400, 160,
        1.0, 1.0, 1.0,
        1.0, 1.0, 1.0,
        1, 7, 1, 1,
        4, 0, 0,
    )
    return struct.pack(HDR_FMT, *fields) + b"\x00\x00"


def decode_header(buf):
    if len(buf) < HDR_SIZE:
        raise ValueError("header too short: %d < %d" % (len(buf), HDR_SIZE))
    f = struct.unpack_from(HDR_FMT, buf, 0)
    magic, version, rec_size, rate_hz, capacity, count, flags = f[0:7]
    if magic != MAGIC:
        raise ValueError("bad magic: 0x%08X" % magic)
    if version != VERSION:
        raise ValueError("unsupported version: %d" % version)
    if rec_size != 24:
        raise ValueError("bad record size: %d" % rec_size)
    if rate_hz != 250:
        raise ValueError("bad sample rate: %d" % rate_hz)
    if capacity == 0 or capacity > 5000:
        raise ValueError("bad capacity: %d" % capacity)
    if count > capacity:
        raise ValueError("count %d > capacity %d" % (count, capacity))
    return {
        "magic": magic, "version": version, "rec_size": rec_size,
        "rate_hz": rate_hz, "capacity": capacity, "count": count,
        "flags": flags,
        "start_ms": f[7], "end_ms": f[8],
        "kp": f[9], "ki": f[10], "kd": f[11], "kpa": f[12],
        "maxout": f[13], "idle": f[14],
        "kp_scale": list(f[15:18]), "ki_scale": list(f[18:21]),
        "stab": f[21], "pid_mask": f[22], "batt_comp": f[23],
        "flip_en": f[24],
        "sp_scale": f[25], "trim_roll": f[26], "trim_pitch": f[27],
    }


def decode_records(buf, count):
    if count < 0:
        raise ValueError("negative count")
    rec_size = struct.calcsize(REC_FMT)
    if len(buf) < count * rec_size:
        raise ValueError("buffer too short: %d < %d"
                         % (len(buf), count * rec_size))
    out = []
    for i in range(count):
        (t_ms, gr, gp, gy, ar, ap, pr, pp, py,
         m1, m2, m3, m4, flags, _rsv) = struct.unpack_from(
            REC_FMT, buf, i * rec_size)
        out.append({
            "t": t_ms / 1000.0,
            "roll": ar, "pitch": ap, "yawrate": gy,
            "gyro_r": gr, "gyro_p": gp, "gyro_y": gy,
            "angle_r": ar, "angle_p": ap,
            "pid_r": pr, "pid_p": pp, "pid_y": py,
            "m1": m1, "m2": m2, "m3": m3, "m4": m4,
            "flags": flags,
        })
    return out


def write_csv(path, hdr, recs):
    del hdr  # 参数摘要由 main() 打印；CSV 保持 log_analyze.py 可直接读
    with open(path, "w", newline="", encoding="utf-8") as f:
        f.write(",".join(CSV_COLUMNS) + "\n")
        for r in recs:
            f.write("%.3f,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d\n" % (
                r["t"], r["roll"], r["pitch"], r["yawrate"],
                r["gyro_r"], r["gyro_p"],
                r["pid_r"], r["pid_p"], r["pid_y"],
                r["m1"], r["m2"], r["m3"], r["m4"], r["flags"]))


def ensure_disarmed(state):
    if state != 0:
        raise RuntimeError(
            "机体已解锁（state=%d），拒绝导出；请先上锁/拆桨" % state)


def session_options(freq):
    """attach 不 halt CPU：先读状态再决定是否继续，避免带桨时暂停控制环。"""
    return {
        "auto_unlock": True,
        "frequency": freq,
        "connect_mode": "attach",
    }


def main():
    here = os.path.dirname(os.path.abspath(__file__))
    sys.path.insert(0, here)
    import fc
    from pyocd.core.helpers import ConnectHelper

    ap = argparse.ArgumentParser(description="导出机体黑匣子 CSV")
    ap.add_argument("--uid", default=getattr(
        fc, "DRONE_UID", "52FF70067572554905300867"))
    ap.add_argument("--elf", default=fc.ELF)
    ap.add_argument("--csv", default=None)
    ap.add_argument("--freq", type=int, default=500000)
    args = ap.parse_args()

    syms = fc.load_symbols(args.elf)
    for need in ("g_bb_hdr", "g_bb_buf", "g_fc_state"):
        if need not in syms:
            raise SystemExit("missing symbol: " + need)

    if args.csv:
        csv_path = args.csv
    else:
        csv_path = "bb_%s.csv" % datetime.datetime.now().strftime("%Y%m%d_%H%M%S")

    session = ConnectHelper.session_with_chosen_probe(
        unique_id=args.uid, target_override="cortex_m",
        options=session_options(args.freq))
    with session:
        t = session.board.target
        t.resume()

        state = int.from_bytes(
            bytes(t.read_memory_block8(syms["g_fc_state"], 4)), "little")
        try:
            ensure_disarmed(state)
        except RuntimeError as e:
            print(str(e))
            t.resume()
            raise SystemExit(2)

        raw_hdr = bytes(t.read_memory_block8(syms["g_bb_hdr"], HDR_SIZE))
        try:
            hdr = decode_header(raw_hdr)
        except ValueError as e:
            print("黑匣子头部无效：%s" % e)
            print("确认 --elf 与当前固件一致（IMU_SOFT=1 与默认构建地址不同）")
            t.resume()
            raise SystemExit(3)
        count = hdr["count"]
        if count == 0:
            print("黑匣子为空（count=0）；先解锁飞行一次再导出")
            t.resume()
            raise SystemExit(1)

        rec_size = struct.calcsize(REC_FMT)
        total = count * rec_size
        chunks = []
        off = 0
        while off < total:
            n = min(4096, total - off)
            chunks.append(bytes(t.read_memory_block8(
                syms["g_bb_buf"] + off, n)))
            off += n

        # 读的过程中如果被解锁，缓冲可能被新飞行覆盖：再检查一次。
        state2 = int.from_bytes(
            bytes(t.read_memory_block8(syms["g_fc_state"], 4)), "little")
        try:
            ensure_disarmed(state2)
        except RuntimeError as e:
            print(str(e))
            t.resume()
            raise SystemExit(2)
        t.resume()

    recs = decode_records(b"".join(chunks), count)
    write_csv(csv_path, hdr, recs)

    dur = (hdr["end_ms"] - hdr["start_ms"]) / 1000.0
    rate = (count / dur) if dur > 0 else 0.0
    full = (hdr["flags"] & 0x20) or (count == hdr["capacity"])
    print("黑匣子: %d 条, %.2f s, %.1f Hz%s" % (
        count, dur, rate, " (FULL)" if full else ""))
    print("参数: kp=%.2f ki=%.2f kd=%.3f kpa=%.1f maxout=%d idle=%d" % (
        hdr["kp"], hdr["ki"], hdr["kd"], hdr["kpa"],
        hdr["maxout"], hdr["idle"]))
    print("scales: kp=%s ki=%s stab=%d mask=%d" % (
        hdr["kp_scale"], hdr["ki_scale"], hdr["stab"], hdr["pid_mask"]))
    print("csv ->", csv_path)
    print("分析: python tools\\log_analyze.py %s" % csv_path)


if __name__ == "__main__":
    main()
