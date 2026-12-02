#!/usr/bin/env python
# -*- coding: utf-8 -*-
"""Hardware PID step test over SWD (drone on a test stand / suspension).

Prerequisites:
  - drone armed (python tools\\fc.py arm), throttle low
  - stab=0 (rate mode), a conservative maxout (e.g. 200)
  - the stand can rotate freely around the selected axis
  - props on ONLY if the stand is secure; keep the handset E-stop ready

Usage:
  python tools\\pid_step_hw.py --stick 100 --seconds 3 --csv step_kp2.csv

stick=100 -> about +40 deg/s roll (g_fc_sp_scale=4).
At the end the stick is returned to 0; the FC stays armed, disarm manually.
"""

import argparse
import os
import struct
import sys
import time

from pyocd.core.helpers import ConnectHelper

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import fc

DRONE_UID = "52FF70067572554905300867"


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--stick", type=int, default=100, help="-500..500 (100 ~= 40 deg/s)")
    ap.add_argument("--axis", choices=["roll", "pitch"], default="roll")
    ap.add_argument("--seconds", type=float, default=3.0)
    ap.add_argument("--rate", type=float, default=50.0, help="sample rate, Hz")
    ap.add_argument("--csv", default=None)
    ap.add_argument("--uid", default=DRONE_UID)
    args = ap.parse_args()

    syms = fc.load_symbols(fc.ELF)
    need = ["g_fc_state", "fc_sp_thr", "fc_sp_roll", "fc_sp_pitch",
            "g_gyro_used", "g_rate_sp", "g_pid_out", "g_motor_out"]
    for n in need:
        if n not in syms:
            raise SystemExit("missing symbol: " + n)

    sp_name = "fc_sp_roll" if args.axis == "roll" else "fc_sp_pitch"
    sp_addr = syms[sp_name]

    session = ConnectHelper.session_with_chosen_probe(
        unique_id=args.uid, target_override="cortex_m",
        options={"auto_unlock": True})

    with session:
        t = session.board.target
        t.resume()

        def rd(a, n=4):
            return int.from_bytes(bytes(t.read_memory_block8(a, n)), "little")

        def wr(a, v):
            t.write_memory(a, v & 0xFFFFFFFF)

        state = rd(syms["g_fc_state"])
        thr = rd(syms["fc_sp_thr"])
        if state != 1:
            raise SystemExit("FC not armed (state=%d); run: python tools\\fc.py arm" % state)
        if thr > 1060:
            raise SystemExit("throttle setpoint not low (thr=%d)" % thr)

        rows = []
        try:
            wr(sp_addr, 0)
            time.sleep(0.5)

            t0 = time.time()
            step_at = 0.5
            stop_at = 0.5 + args.seconds
            applied = False

            print("t(s)   gyro   sp   pid    M1   M2   M3   M4")
            while True:
                now = time.time() - t0
                if not applied and now >= step_at:
                    wr(sp_addr, args.stick)
                    applied = True
                if now >= stop_at:
                    break

                g = struct.unpack("<iii", bytes(t.read_memory_block8(syms["g_gyro_used"], 12)))
                sp = struct.unpack("<iii", bytes(t.read_memory_block8(syms["g_rate_sp"], 12)))
                p = struct.unpack("<iii", bytes(t.read_memory_block8(syms["g_pid_out"], 12)))
                m = struct.unpack("<IIII", bytes(t.read_memory_block8(syms["g_motor_out"], 16)))
                row = (now, g[0], sp[0], p[0], m[0], m[1], m[2], m[3])
                rows.append(row)
                print("%5.2f %6d %5d %5d  %4d %4d %4d %4d" % row)
                time.sleep(1.0 / args.rate)
        finally:
            wr(sp_addr, 0)

        if args.csv:
            with open(args.csv, "w", newline="") as f:
                f.write("t,gyro,sp,pid,m1,m2,m3,m4\n")
                for r in rows:
                    f.write("%.3f,%d,%d,%d,%d,%d,%d,%d\n" % r)
            print("csv ->", args.csv)

        print("stick returned to 0; FC still armed -- disarm with: python tools\\fc.py disarm")


if __name__ == "__main__":
    main()
