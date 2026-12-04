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
    ap.add_argument("--freq", type=int, default=500000,
                    help="SWD clock Hz (default 500 kHz; 1.8 MHz faults "
                         "on this ST-Link clone during sustained reads)")
    ap.add_argument("--csv", default=None)
    ap.add_argument("--thrbench", type=int, default=0,
                    help="bench throttle base 1000..2000 (0 = use fc_sp_thr)")
    ap.add_argument("--mask", type=int, default=None,
                    help="PID axis mask: 1=roll,2=pitch,4=yaw; default=axis only")
    ap.add_argument("--uid", default=DRONE_UID)
    args = ap.parse_args()

    syms = fc.load_symbols(fc.ELF)
    need = ["g_fc_state", "g_fc_arm_req", "g_fc_kick_en", "g_fc_kick",
            "g_rc_arm_override", "g_rc_stick_override", "g_pid_enable_mask",
            "g_kp_scale", "g_ki_scale", "g_thr_bench", "g_stab_enable",
            "fc_sp_thr", "fc_sp_yaw", "fc_sp_pitch", "fc_sp_roll",
            "g_gyro_used", "g_rate_sp", "g_pid_out", "g_motor_out"]
    for n in need:
        if n not in syms:
            raise SystemExit("missing symbol: " + n)

    sp_name = "fc_sp_roll" if args.axis == "roll" else "fc_sp_pitch"
    sp_addr = syms[sp_name]

    session = ConnectHelper.session_with_chosen_probe(
        unique_id=args.uid, target_override="cortex_m",
        options={"auto_unlock": True, "frequency": args.freq})

    with session:
        t = session.board.target
        t.resume()

        def rd(a, n=4):
            return int.from_bytes(bytes(t.read_memory_block8(a, n)), "little")

        def wr(a, v):
            t.write_memory(a, v & 0xFFFFFFFF)

        def wr_sym(name, v):
            wr(syms[name], v)

        def wf_addr(a, v):
            wr(a, struct.unpack("<I", struct.pack("<f", v))[0])

        rows = []
        try:
            # Safety heartbeat: fc_step disarms after 3 s without g_fc_kick.
            # If this script dies or the SWD link drops, the drone stops.
            wr_sym("g_fc_kick_en", 1)
            wr_sym("g_fc_kick", 1)

            # Bench mode: the handset keeps sending frames, but ignore its
            # stick/arm fields so the SWD step is not overwritten every 10 ms.
            # F_ESTOP is handled first by rc_rx.c and clears both flags.
            wr_sym("fc_sp_thr", 1000)
            wr_sym("fc_sp_yaw", 0)
            wr_sym("fc_sp_pitch", 0)
            wr_sym("fc_sp_roll", 0)
            wr_sym("g_thr_bench", args.thrbench if args.thrbench > 0 else 0)
            # Default: only the tested axis. Use --mask 7 on a free 3-axis
            # stand so yaw/pitch actively damp the coupling.
            mask = args.mask if args.mask is not None else (1 if args.axis == "roll" else 2)
            wr_sym("g_pid_enable_mask", mask)
            # Roll keeps full P; yaw/pitch only damp the 3-axis stand coupling.
            wf_addr(syms["g_kp_scale"], 1.0)
            wf_addr(syms["g_kp_scale"] + 4, 0.2)
            wf_addr(syms["g_kp_scale"] + 8, 0.2)
            # Integrate only the tested axis; yaw/pitch integrators stay off.
            wf_addr(syms["g_ki_scale"], 1.0)
            wf_addr(syms["g_ki_scale"] + 4, 0.0)
            wf_addr(syms["g_ki_scale"] + 8, 0.0)
            # Arm override must be written first: while disarmed, every RC
            # frame calls fc_arm(0), which clears BOTH overrides. Once armed
            # is visible, the RC task stops clearing, so the stick override
            # written next survives (previously an RC frame could land
            # between the two writes and wipe g_rc_stick_override).
            wr_sym("g_rc_arm_override", 1)
            wr_sym("g_rc_stick_override", 1)
            wr_sym("g_fc_arm_req", 1)
            time.sleep(0.4)

            state = rd(syms["g_fc_state"])
            thr = rd(syms["fc_sp_thr"])
            if state != 1:
                raise SystemExit("FC not armed (state=%d, thr=%d)" % (state, thr))
            if thr > 1060:
                raise SystemExit("throttle setpoint not low (thr=%d)" % thr)

            wr(sp_addr, 0)
            time.sleep(0.5)

            t0 = time.time()
            step_at = 0.5
            stop_at = 0.5 + args.seconds
            applied = False

            print("t(s)   gyro   sp   pid    M1   M2   M3   M4")
            while True:
                now = time.time() - t0
                wr_sym("g_fc_kick", 1)
                if not applied and now >= step_at:
                    wr(sp_addr, args.stick)
                    applied = True
                    print("[dbg] step: sp_roll=%d stick_ovr=%d arm_ovr=%d state=%d stab=%d" % (
                        rd(sp_addr), rd(syms["g_rc_stick_override"]),
                        rd(syms["g_rc_arm_override"]), rd(syms["g_fc_state"]),
                        rd(syms["g_stab_enable"])))
                if now >= stop_at:
                    break

                if rd(syms["g_fc_state"]) != 1:
                    print("FC disarmed during test (E-stop?); stopping")
                    break

                g = struct.unpack("<iii", bytes(t.read_memory_block8(syms["g_gyro_used"], 12)))
                sp = struct.unpack("<iii", bytes(t.read_memory_block8(syms["g_rate_sp"], 12)))
                p = struct.unpack("<iii", bytes(t.read_memory_block8(syms["g_pid_out"], 12)))
                m = struct.unpack("<IIII", bytes(t.read_memory_block8(syms["g_motor_out"], 16)))
                row = (now, g[0], sp[0], p[0], m[0], m[1], m[2], m[3],
                       g[1], g[2], sp[1], sp[2])
                rows.append(row)
                print("%5.2f %6d %5d %5d  %4d %4d %4d %4d | P%5d Y%5d spP%5d spY%5d" % row)
                time.sleep(1.0 / args.rate)
        finally:
            # Always leave the drone disarmed and return the handset to normal.
            try:
                wr(sp_addr, 0)
                wr_sym("g_fc_kick_en", 0)
                wr_sym("g_thr_bench", 0)
                wr_sym("g_pid_enable_mask", 7)
                wf_addr(syms["g_kp_scale"], 1.0)
                wf_addr(syms["g_kp_scale"] + 4, 1.0)
                wf_addr(syms["g_kp_scale"] + 8, 1.0)
                wf_addr(syms["g_ki_scale"], 1.0)
                wf_addr(syms["g_ki_scale"] + 4, 1.0)
                wf_addr(syms["g_ki_scale"] + 8, 1.0)
                wr_sym("g_rc_stick_override", 0)
                wr_sym("g_rc_arm_override", 0)
                wr_sym("g_fc_arm_req", 2)
            except Exception:
                pass

        if args.csv:
            with open(args.csv, "w", newline="") as f:
                f.write("t,gyro,sp,pid,m1,m2,m3,m4,gyro_p,gyro_y,sp_p,sp_y\n")
                for r in rows:
                    f.write("%.3f,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d\n" % r)
            print("csv ->", args.csv)

        print("disarmed; overrides cleared")


if __name__ == "__main__":
    main()
