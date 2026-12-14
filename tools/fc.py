#!/usr/bin/env python
# -*- coding: utf-8 -*-
"""飞控调试工具 —— 通过 ST-Link(SWD) 直接读写机体固件里的飞控变量。

为什么需要它：每次编译后变量地址都会变，手敲 `pyocd read32 0x...` 很容易错。
这个工具会自己从 build/drone.elf 里查符号地址，你只要用名字操作。

用法（在项目根目录执行）：

    python tools\\fc.py status               # 打印全部状态
    python tools\\fc.py arm                  # 解锁（会检查油门/摇杆）
    python tools\\fc.py disarm               # 上锁
    python tools\\fc.py thr 1100             # 设油门设定值（1000~2000）
    python tools\\fc.py stick 0 0 0          # 设 roll pitch yaw（-500~500）
    python tools\\fc.py kp 2.5               # 设角速度环 P
    python tools\\fc.py sim 2 50             # 模拟 IMU：2=阶跃，幅度 50°/s
    python tools\\fc.py motor 3 200 3        # M3 输出 20%，持续 3 秒
    python tools\\fc.py fly 1100 1250 50 3   # 解锁+心跳+四路油门爬升（单连接，免并发抢探针）
    python tools\\fc.py thrust 10 60 10 5   # 推力扫描：10%..60% 每档 5 秒，配电子秤读数
    python tools\\fc.py watch 20             # 连看 20 次状态（1 秒一次）

可选参数：
    --uid <ST-Link序列号>   默认自动选第一个探针
    --elf <路径>            默认 firmware\\drone\\build\\drone.elf

说明：除 wdg 外，所有命令执行前都会自动关看门狗，并在检测到板子刚复位时提示
（IWDG 一旦启动只能靠复位清，而 pyocd 连接会暂停 CPU 触发它）。
"""

import os
import re
import sys
import time
import glob
import struct
import subprocess

# PowerShell 是 65001，而 Python 3.8 默认 gbk，中文会乱码
try:
    sys.stdout.reconfigure(encoding="utf-8")
except Exception:
    pass

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
ELF = os.path.join(ROOT, "firmware", "drone", "build", "drone.elf")
STATE = os.path.join(ROOT, "data", ".fc_state")

# ---------------------------------------------------------------- 工具链

def find_nm():
    pats = [
        r"C:\ST\STM32CubeIDE_*\STM32CubeIDE\plugins\com.st.stm32cube.ide.mcu.externaltools.gnu-tools-for-stm32.*\tools\bin\arm-none-eabi-nm.exe",
        r"C:\Program Files*\STMicroelectronics\*\*\bin\arm-none-eabi-nm.exe",
    ]
    for p in pats:
        hits = glob.glob(p)
        if hits:
            return hits[0]
    return None

def load_symbols(elf):
    nm = find_nm()
    if not nm:
        raise SystemExit("找不到 arm-none-eabi-nm.exe（应该随 STM32CubeIDE 安装）")
    out = subprocess.check_output([nm, "-n", elf], universal_newlines=True, errors="replace")
    syms = {}
    for line in out.splitlines():
        parts = line.split()
        if len(parts) >= 3:
            try:
                syms[parts[2]] = int(parts[0], 16)
            except ValueError:
                pass
    return syms

# ---------------------------------------------------------------- pyocd

def probe_uid():
    out = subprocess.check_output([sys.executable, "-m", "pyocd", "list"],
                                  universal_newlines=True, errors="replace")
    hits = re.findall(r"([0-9A-F]{24})", out)
    return hits

def batch(cmds, uid=None, timeout=90):
    """一次连接执行多条 pyocd 命令，返回原始输出"""
    args = [sys.executable, "-m", "pyocd", "cmd", "-t", "cortex_m", "-f", "100k",
            "--connect", "attach"]
    if uid:
        args += ["-u", uid]
    for c in cmds:
        args += ["-c", c]
    try:
        out = subprocess.check_output(args, universal_newlines=True, errors="replace",
                                      timeout=timeout, stderr=subprocess.STDOUT)
    except subprocess.CalledProcessError as e:
        out = e.output or ""
    return out

def parse_reads(out):
    """把 '20000878:  00000001 00000002 ...' 解析成 {addr: [words]}"""
    res = {}
    for line in out.splitlines():
        m = re.match(r"^([0-9a-fA-F]{8}):\s+((?:[0-9a-fA-F]{8}\s*)+)", line)
        if not m:
            continue
        addr = int(m.group(1), 16)
        words = [int(w, 16) for w in m.group(2).split()]
        for i, w in enumerate(words):
            res[addr + i * 4] = w
    return res

def f32(u):
    return struct.unpack("<f", struct.pack("<I", u & 0xFFFFFFFF))[0]

def f32bits(f):
    return struct.unpack("<I", struct.pack("<f", f))[0]

def s32(u):
    return u - 0x100000000 if u & 0x80000000 else u

def auto_prepare(syms, uid):
    """A3：命令执行前自动 (1) 关看门狗 (2) 检测是否发生过复位。

    为什么要关：IWDG 一旦启动就无法关闭，只有复位能清；而每次 pyocd 连接都会
    暂停 CPU 1~2 秒，2 秒看门狗就超时复位（debug-log #22 踩过两次）。

    为什么要检测：`g_fc_loops` 是只增计数，变小说明板子刚复位过。
    复位原因读 `g_reset_cause`（固件启动会清 RCC->CSR，读寄存器没用）。
    """
    if "g_fc_loops" not in syms or "g_wdg_enable" not in syms:
        return
    cmds = ["read32 0x%08X 4" % syms["g_fc_loops"],
            "write32 0x%08X 0" % syms["g_wdg_enable"]]
    if "g_reset_cause" in syms:
        cmds.append("read32 0x%08X 4" % syms["g_reset_cause"])
    r = parse_reads(batch(cmds, uid))
    loops = r.get(syms["g_fc_loops"], 0)
    cause = r.get(syms.get("g_reset_cause", 0), 0)

    prev = None
    try:
        prev = int(open(STATE).read().strip())
    except Exception:
        pass
    if prev is not None and loops < prev:
        names = {1: "上电", 2: "NRST", 3: "欠压", 4: "看门狗", 5: "软复位"}
        print("[复位检测] 板子刚复位过（原因 %s），看门狗已自动关闭"
              % names.get(cause, cause))
    try:
        os.makedirs(os.path.dirname(STATE), exist_ok=True)
        open(STATE, "w").write(str(loops))
    except Exception:
        pass

# ---------------------------------------------------------------- 变量表

# 变量名 -> (符号名, 类型)
VARS = {
    "state":   ("g_fc_state",  "u32"),
    "loops":   ("g_fc_loops",  "u32"),
    "reject":  ("g_fc_reject", "u32"),
    "thr":     ("fc_sp_thr",   "i32"),
    "roll":    ("fc_sp_roll",  "i32"),
    "pitch":   ("fc_sp_pitch", "i32"),
    "yaw":     ("fc_sp_yaw",   "i32"),
    "gyro_r":  ("g_gyro_used", "i32"),   # [0]
    "gyro_p":  ("g_gyro_used", "i32+4"), # [1]
    "gyro_y":  ("g_gyro_used", "i32+8"), # [2]
    "ang_r":   ("g_angle_used", "i32"),
    "ang_p":   ("g_angle_used", "i32+4"),
    "rsp_r":   ("g_rate_sp",   "i32"),
    "rsp_p":   ("g_rate_sp",   "i32+4"),
    "rsp_y":   ("g_rate_sp",   "i32+8"),
    "pid_r":   ("g_pid_out",   "i32"),
    "pid_p":   ("g_pid_out",   "i32+4"),
    "pid_y":   ("g_pid_out",   "i32+8"),
    "m1":      ("g_motor_out", "u32"),
    "m2":      ("g_motor_out", "u32+4"),
    "m3":      ("g_motor_out", "u32+8"),
    "m4":      ("g_motor_out", "u32+12"),
    "min1":    ("g_motor_min", "u32"),
    "min2":    ("g_motor_min", "u32+4"),
    "min3":    ("g_motor_min", "u32+8"),
    "min4":    ("g_motor_min", "u32+12"),
    "kp":      ("g_kp",        "f32"),
    "ki":      ("g_ki",        "f32"),
    "kd":      ("g_kd",        "f32"),
    "kpa":     ("g_kp_angle",  "f32"),
    "maxout":  ("g_fc_max_out", "i32"),
    "sim":     ("g_sim_mode",  "u32"),
    "amp":     ("g_sim_amp",   "i32"),
    "simang":  ("g_sim_angle", "i32"),
    "stab":    ("g_stab_enable", "u32"),
    "testm":   ("g_test_motor", "u32"),
    "testd":   ("g_test_duty",  "u32"),
    "kick":    ("g_fc_kick",    "u32"),
    "kicken":  ("g_fc_kick_en", "u32"),
    "wdg":     ("g_wdg_enable", "u32"),
    "reset":   ("g_reset_cause", "u32"),
    "flipen":  ("g_flip_prot_en", "u32"),
    "fliplim": ("g_flip_limit",   "i32"),
    "flipms":  ("g_flip_ms",      "u32"),
    "fliptrig":("g_flip_trig",    "u32"),
    "flipang": ("g_flip_angle",   "i32"),
    "idle":    ("g_idle_duty",    "i32"),
    "thrbench":("g_thr_bench",    "i32"),
    "comp":    ("g_batt_comp_en", "u32"),
    "compq8":  ("g_batt_comp_q8", "i32"),
    "trimr":   ("g_trim_roll",     "f32"),
    "trimp":   ("g_trim_pitch",    "f32"),
    "battmv":  ("g_batt_mv",      "i32"),
    "battraw": ("g_batt_mv_raw",  "i32"),
    "battadc": ("g_batt_adc_raw", "u32"),
    "battpct": ("g_batt_pct",     "u32"),
    "battflg": ("g_batt_flags",   "u32"),
    "battage": ("g_batt_age_ms",  "u32"),
    "battfr":  ("g_batt_frames",  "u32"),
    "battcrc": ("g_batt_crc_err", "u32"),
    "battlost":("g_batt_lost_cnt","u32"),
    "battcut": ("g_batt_cut_cnt", "u32"),
    "battlow": ("g_batt_low_mv",  "i32"),
    "battcrit":("g_batt_crit_mv", "i32"),
    "battprot":("g_batt_prot_en", "u32"),
    "battsim": ("g_batt_sim_mv",  "i32"),
    "battland":("g_batt_land_state", "u32"),
    "battcap": ("g_batt_land_cap",   "i32"),
    "battdelay":("g_batt_land_delay_ms", "u32"),
    "battramp":("g_batt_land_ramp_ms",  "u32"),
    "batthold":("g_batt_land_hold_ms",  "u32"),
    "imount":  ("g_imu_mount",    "u32"),
    "cfgold":  ("g_cfg_save_ok",  "u32"),
    "cfgerr":  ("g_cfg_save_err", "u32"),
    "cfglast": ("g_cfg_last_err", "i32"),
    "cfgload": ("g_cfg_loaded",   "u32"),
}

def addr_of(syms, key):
    spec = VARS[key]
    name = spec[0]
    off = spec[1].split("+")
    base_name = name
    if base_name not in syms:
        raise SystemExit("符号 %s 不在 elf 里（固件版本不对？）" % base_name)
    return syms[base_name] + (int(off[1]) if len(off) > 1 else 0), spec[1]

# ---------------------------------------------------------------- 命令

def cmd_status(syms, uid):
    keys = ["state", "loops", "reject", "thr", "roll", "pitch", "yaw",
            "ang_r", "ang_p", "gyro_r", "gyro_p", "gyro_y",
            "rsp_r", "rsp_p", "rsp_y", "pid_r", "pid_p", "pid_y",
            "m1", "m2", "m3", "m4", "min1", "min2", "min3", "min4",
            "kp", "ki", "kd", "kpa", "maxout", "sim", "amp", "stab", "reset",
            "flipen", "fliplim", "flipms", "fliptrig", "flipang", "idle",
            "battmv", "battraw", "battadc", "battpct", "battflg", "battage",
            "battfr", "battcrc", "battlost", "battcut", "battlow", "battcrit", "battprot",
            "battland", "battcap", "battdelay", "battramp", "batthold"]
    cmds = []
    for k in keys:
        a, _ = addr_of(syms, k)
        cmds.append("read32 0x%08X 4" % a)
    out = batch(cmds, uid)
    r = parse_reads(out)
    if not r:
        print("读取失败：\n" + out)
        return 1

    def get(k):
        a, typ = addr_of(syms, k)
        v = r.get(a, 0)
        if typ == "f32":
            return f32(v)
        if typ.startswith("i32"):
            return s32(v)
        return v

    st = get("state")
    print("=" * 54)
    print(" 飞控状态: %s     1kHz 循环: %d   解锁被拒: %d"
          % ("已解锁 ARM" if st else "上锁 DISARM", get("loops"), get("reject")))
    print("-" * 54)
    print(" 设定   thr=%-5d roll=%-5d pitch=%-5d yaw=%-5d"
          % (get("thr"), get("roll"), get("pitch"), get("yaw")))
    print(" 角度   roll=%-5d pitch=%-5d" % (get("ang_r"), get("ang_p")))
    print(" 陀螺   %-5d %-5d %-5d  (deg/s)"
          % (get("gyro_r"), get("gyro_p"), get("gyro_y")))
    print(" 期望   %-5d %-5d %-5d  (deg/s)"
          % (get("rsp_r"), get("rsp_p"), get("rsp_y")))
    print(" PID 输出 %-5d %-5d %-5d"
          % (get("pid_r"), get("pid_p"), get("pid_y")))
    print(" 电机   M1=%-4d M2=%-4d M3=%-4d M4=%-4d  (千分比)"
          % (get("m1"), get("m2"), get("m3"), get("m4")))
    print(" 死区   %-4d %-4d %-4d %-4d"
          % (get("min1"), get("min2"), get("min3"), get("min4")))
    print("-" * 54)
    print(" kp=%.3f ki=%.3f kd=%.3f  角度环 kp=%.2f  限幅=%d"
          % (get("kp"), get("ki"), get("kd"), get("kpa"), get("maxout")))
    print(" 自稳=%d  模拟IMU: mode=%d amp=%d  测试模式: motor=%d duty=%d"
          % (get("stab"), get("sim"), get("amp"), get("testm"), get("testd")))
    print(" 怠速=%d‰  死区表(旧/已不用)=%d %d %d %d"
          % (get("idle"), get("min1"), get("min2"), get("min3"), get("min4")))
    print(" 翻转保护: %s  门限=%d°  持续=%dms  已触发=%d 次  上次角度=%d°"
          % ("开" if get("flipen") else "关", get("fliplim"), get("flipms"),
             get("fliptrig"), get("flipang")))
    bmv = get("battmv")
    print(" 电池   %d.%02dV  %d%%  %s  门限 %d/%dmV  保护=%s"
          % (bmv // 1000, (bmv % 1000) // 10, get("battpct"),
             "OK" if (get("battflg") & 1) else "STALE",
             get("battlow"), get("battcrit"),
             "开" if get("battprot") else "关"))
    print("        帧=%d 超时=%d CRC错=%d 保护动作=%d  ADC=%d age=%dms"
          % (get("battfr"), get("battlost"), get("battcrc"), get("battcut"),
             get("battadc"), get("battage")))
    land_names = {0: "空闲", 1: "等待", 2: "缓降", 3: "保持"}
    print("        缓降=%s 上限=%d  等待/斜坡/保持=%d/%d/%dms"
          % (land_names.get(get("battland"), "?"), get("battcap"),
             get("battdelay"), get("battramp"), get("batthold")))
    causes = {1: "上电 POR", 2: "NRST 引脚", 3: "欠压 BOR", 4: "看门狗 IWDG", 5: "软复位 SFT"}
    print(" 上次复位原因: %d (%s)" % (get("reset"), causes.get(get("reset"), "?")))
    print("=" * 54)
    return 0

def read_var(syms, uid, key):
    """读一个变量并打印（只给名字不给值时用）"""
    a, typ = addr_of(syms, key)
    r = parse_reads(batch(["read32 0x%08X 4" % a], uid))
    raw = r.get(a, 0)
    if typ == "f32":
        print("%s = %.3f" % (key, f32(raw)))
    elif typ == "i32":
        print("%s = %d" % (key, s32(raw)))
    else:
        print("%s = %d" % (key, raw))
    return 0

def write_var(syms, uid, key, val):
    a, typ = addr_of(syms, key)
    if typ == "f32":
        raw = f32bits(float(val))
    else:
        raw = int(val) & 0xFFFFFFFF
    out = batch(["write32 0x%08X 0x%08X" % (a, raw)], uid)
    if "Error" in out:
        print("写入失败：\n" + out)
        return 1
    print("已写入 %s = %s" % (key, val))
    return 0

def write_raw(syms, uid, symname, val):
    if symname not in syms:
        raise SystemExit("符号 %s 不存在" % symname)
    out = batch(["write32 0x%08X 0x%08X" % (syms[symname], int(val) & 0xFFFFFFFF)], uid)
    if "Error" in out:
        print("写入失败：\n" + out)
        return 1
    return 0

def main(argv):
    uid = None
    elf = ELF
    args = []
    i = 0
    while i < len(argv):
        if argv[i] == "--uid" and i + 1 < len(argv):
            uid = argv[i + 1]; i += 2; continue
        if argv[i] == "--elf" and i + 1 < len(argv):
            elf = argv[i + 1]; i += 2; continue
        args.append(argv[i]); i += 1

    if not args or args[0] in ("-h", "--help", "help"):
        print(__doc__)
        return 0

    if not os.path.exists(elf):
        raise SystemExit("找不到 %s，先编译机体固件" % elf)
    syms = load_symbols(elf)
    if not uid:
        probes = probe_uid()
        if not probes:
            raise SystemExit("没有检测到 ST-Link，检查 USB")
        uid = probes[0]

    c = args[0]

    # A3：每个命令前自动关看门狗 + 检测是否发生过复位。
    # 原因：IWDG 一旦启动就无法关闭（只能靠复位清），而 pyocd 每次连接会暂停 CPU，
    # 2 秒看门狗就会把板子复位 —— 这个坑已经踩过两次（debug-log #22）。
    if c != "wdg":
        auto_prepare(syms, uid)

    if c == "status":
        return cmd_status(syms, uid)

    if c == "arm":
        write_raw(syms, uid, "g_fc_arm_req", 1)
        time.sleep(0.3)
        return cmd_status(syms, uid)
    if c == "disarm":
        write_raw(syms, uid, "g_fc_arm_req", 2)
        time.sleep(0.3)
        print("已上锁")
        return 0
    if c == "save":
        # Disarm first: the flash sector erase stalls the MCU for ~250 ms.
        write_raw(syms, uid, "g_fc_arm_req", 2)
        time.sleep(0.5)
        write_raw(syms, uid, "g_cfg_save_req", 1)
        time.sleep(2.0)
        read_var(syms, uid, "cfgold")
        read_var(syms, uid, "cfgerr")
        read_var(syms, uid, "cfgload")
        return 0
    if c == "thr":
        return write_var(syms, uid, "thr", args[1])
    if c == "stick":
        write_var(syms, uid, "roll", args[1])
        write_var(syms, uid, "pitch", args[2])
        write_var(syms, uid, "yaw", args[3])
        return 0
    if c in ("kp", "ki", "kd", "kpa", "idle", "flipen", "fliplim", "flipms",
             "comp", "trimr", "trimp", "thrbench"):
        # 只给名字（没给值）→ 读出来；给了值 → 写入
        if len(args) < 2:
            return read_var(syms, uid, c)
        return write_var(syms, uid, c, args[1])
    if c == "mtrim":
        if len(args) < 3:
            addrs = [syms["g_motor_trim"] + i * 4 for i in range(4)]
            r = parse_reads(batch(["read32 0x%08X 4" % a for a in addrs], uid))
            vals = [s32(r.get(a, 0)) for a in addrs]
            print("mtrim M1..M4 = %s" % vals)
            return 0
        idx = int(args[1])
        val = int(args[2])
        if idx < 1 or idx > 4:
            raise SystemExit("mtrim <1-4> <-200..200>")
        if val < -200:
            val = -200
        if val > 200:
            val = 200
        addr = syms["g_motor_trim"] + (idx - 1) * 4
        out = batch(["write32 0x%08X 0x%08X" % (addr, val & 0xFFFFFFFF)], uid)
        if "Error" in out:
            print("写入失败：\n" + out)
            return 1
        print("已写入 M%d trim=%d" % (idx, val))
        return 0
    if c == "preflight":
        fa = syms["g_preflight_fail_mask"]
        wa = syms["g_preflight_warn_mask"]
        r = parse_reads(batch(["read32 0x%08X 4" % fa,
                               "read32 0x%08X 4" % wa], uid))
        f = r.get(fa, 0)
        w = r.get(wa, 0)
        fail_names = [(0x0001, "IMU"), (0x0002, "BATT"),
                      (0x0004, "BATT_CRIT"), (0x0008, "RC"),
                      (0x0010, "PARAM"), (0x8000, "NOT_CHECKED")]
        warn_names = [(0x0100, "BATT_LOW"), (0x0200, "FLIP_OFF")]
        print("preflight: %s" % ("PASS" if f == 0 else "FAIL"))
        if f:
            names = ", ".join(n for b, n in fail_names if f & b)
            print("  FAIL: %s (0x%04X)" % (names, f))
        if w:
            names = ", ".join(n for b, n in warn_names if w & b)
            print("  WARN: %s (0x%04X)" % (names, w))
        return 0
    if c == "scales":
        a_kp = [syms["g_kp_scale"] + i * 4 for i in range(3)]
        a_ki = [syms["g_ki_scale"] + i * 4 for i in range(3)]
        r = parse_reads(batch(["read32 0x%08X 4" % a for a in a_kp + a_ki], uid))
        kp = [f32(r.get(a, 0)) for a in a_kp]
        ki = [f32(r.get(a, 0)) for a in a_ki]
        print("kp_scale roll/pitch/yaw = %.2f/%.2f/%.2f" % tuple(kp))
        print("ki_scale roll/pitch/yaw = %.2f/%.2f/%.2f" % tuple(ki))
        return 0
    if c == "scale":
        if len(args) < 4:
            raise SystemExit("scale <kp|ki> <0|1|2> <value>")
        which = args[1].lower()
        idx = int(args[2])
        val = float(args[3])
        if which not in ("kp", "ki") or idx < 0 or idx > 2:
            raise SystemExit("scale <kp|ki> <0|1|2> <value>")
        base = syms["g_kp_scale"] if which == "kp" else syms["g_ki_scale"]
        addr = base + idx * 4
        out = batch(["write32 0x%08X 0x%08X" % (addr, f32bits(val))], uid)
        if "Error" in out:
            print("写入失败：\n" + out)
            return 1
        print("已写入 %s_scale[%d]=%.2f" % (which, idx, val))
        return 0
    if c in ("battsim", "battprot", "battdelay", "battramp", "batthold"):
        return write_var(syms, uid, c, args[1])
    if c == "maxout":
        return write_var(syms, uid, "maxout", args[1])
    if c == "stab":
        return write_var(syms, uid, "stab", args[1])
    if c == "sim":
        mode = int(args[1]) if len(args) > 1 else 0
        write_var(syms, uid, "sim", mode)
        if len(args) > 2:
            write_var(syms, uid, "amp", args[2])
        return 0
    if c == "mhold":
        # mhold <N> <duty> —— 单电机测试并**保持住**（不自动停），用 motor 0 0 1 停止
        idx = int(args[1]); duty = int(args[2])
        write_var(syms, uid, "testd", duty)
        write_var(syms, uid, "testm", idx)
        print("M%d = %.1f%% 已锁定保持（停止：python tools\\fc.py motor 0 0 1）" % (idx, duty / 10.0))
        return 0
    if c == "motor":
        idx = int(args[1]); duty = int(args[2])
        secs = float(args[3]) if len(args) > 3 else 3.0
        write_var(syms, uid, "testd", duty)
        write_var(syms, uid, "testm", idx)
        print("M%d = %.1f%% 持续 %.1f 秒 ..." % (idx, duty / 10.0, secs))
        time.sleep(secs)
        write_var(syms, uid, "testm", 0)
        print("已停止")
        return 0
    if c == "hold":
        secs = float(args[1]) if len(args) > 1 else 10.0
        write_var(syms, uid, "kicken", 1)
        print("保持解锁 %.0f 秒（电脑一旦掉线，3 秒后自动停桨）" % secs)
        print("按 Ctrl+C 立即停桨")
        t0 = time.time()
        try:
            while time.time() - t0 < secs:
                write_raw(syms, uid, "g_fc_kick", 1)
                print("  ... 已运行 %.0f 秒" % (time.time() - t0))
                time.sleep(0.4)
        except KeyboardInterrupt:
            print("\n中断")
        finally:
            write_var(syms, uid, "kicken", 0)
            write_raw(syms, uid, "g_fc_arm_req", 2)
            print("已上锁")
        return 0
    if c == "ramp":
        # ramp <起> <止> <步> [每档秒数]  —— 配合电子秤读推力
        a, b, step = int(args[1]), int(args[2]), int(args[3])
        hold = float(args[4]) if len(args) > 4 else 3.0
        print("=== 油门爬升 %d -> %d，每档 %.1f 秒 ===" % (a, b, hold))
        print("（每档开始时读一次秤）")
        v = a
        while v <= b:
            write_raw(syms, uid, "fc_sp_thr", v)
            print(">>> thr = %d  (%.0f%%)   现在读秤..." % (v, (v - 1000) / 10.0))
            time.sleep(hold)
            v += step
        write_raw(syms, uid, "fc_sp_thr", 1000)
        print("=== 爬升结束，油门已回 1000 ===")
        return 0
    if c == "fly":
        # fly <起> <止> <步> [每档秒数] —— 解锁+心跳+油门爬升一条龙。
        # 不能用 arm + hold(后台) + ramp 的组合：三个 pyocd 进程抢同一个探针，
        # hold 的心跳会被挤掉，固件 3 秒无心跳就自动上锁（fc.c 的 kick 看门狗）。
        # 这里每次迭代用一条 batch 同时写 心跳+油门 并读回四路电机输出。
        a, b, step = int(args[1]), int(args[2]), int(args[3])
        hold = float(args[4]) if len(args) > 4 else 3.0
        roll = int(args[5]) if len(args) > 5 else 0
        pitch = int(args[6]) if len(args) > 6 else 0
        yaw = int(args[7]) if len(args) > 7 else 0
        need = ["g_fc_kick", "g_fc_kick_en", "g_fc_arm_req",
                "fc_sp_thr", "g_motor_out", "g_fc_state", "g_fc_loops"]
        for n in need:
            if n not in syms:
                raise SystemExit("符号 %s 不存在" % n)
        A = dict((n, syms[n]) for n in need)
        A_SP = {"roll": syms["fc_sp_roll"], "pitch": syms["fc_sp_pitch"],
                "yaw": syms["fc_sp_yaw"], "pid": syms["g_pid_out"]}

        def stop():
            batch(["write32 0x%08X 0x3E8" % A["fc_sp_thr"],       # 油门回 1000
                   "write32 0x%08X 0x0" % A_SP["roll"],
                   "write32 0x%08X 0x0" % A_SP["pitch"],
                   "write32 0x%08X 0x0" % A_SP["yaw"],
                   "write32 0x%08X 0x2" % A["g_fc_arm_req"],      # 上锁
                   "write32 0x%08X 0x0" % A["g_fc_kick_en"]], uid)

        print("=== fly: 解锁 + 油门 %d -> %d，每档 %.1f 秒 ===" % (a, b, hold))
        try:
            batch(["write32 0x%08X 0x1" % A["g_fc_kick_en"],
                   "write32 0x%08X 0x1" % A["g_fc_arm_req"]], uid)
            time.sleep(0.3)
            armed = True
            for thr in range(a, b + 1, step):
                for _ in range(max(1, int(round(hold)))):
                    cmds = ["write32 0x%08X 0x1" % A["g_fc_kick"],
                            "write32 0x%08X 0x%08X" % (A["fc_sp_thr"], thr & 0xFFFFFFFF),
                            "write32 0x%08X 0x%08X" % (A_SP["roll"], roll & 0xFFFFFFFF),
                            "write32 0x%08X 0x%08X" % (A_SP["pitch"], pitch & 0xFFFFFFFF),
                            "write32 0x%08X 0x%08X" % (A_SP["yaw"], yaw & 0xFFFFFFFF),
                            "read32 0x%08X 16" % A["g_motor_out"],   # 16=4字(字节计数!)
                            "read32 0x%08X 12" % A_SP["pid"],
                            "read32 0x40000834 16",   # TIM4 CCR1..4
                            "read32 0x40000034 16",   # TIM2 CCR1..4
                            "read32 0x%08X 8" % syms["s_duty"],
                            "read32 0x%08X 4" % syms["g_last_motor"],
                            "read32 0x%08X 4" % A["g_fc_state"],
                            "read32 0x%08X 4" % A["g_fc_loops"]]
                    r = parse_reads(batch(cmds, uid))
                    if not r:
                        print("  (读取失败，重试)")
                        continue
                    loops = r.get(A["g_fc_loops"], 0)
                    if r.get(A["g_fc_state"], 0) == 0:
                        print("  !! 固件已自动上锁，终止")
                        armed = False
                        break
                    m = [r.get(A["g_motor_out"] + i * 4, 0) for i in range(4)]
                    pid = [s32(r.get(A_SP["pid"] + i * 4, 0)) for i in range(3)]
                    ccr4 = [r.get(0x40000834 + i * 4, 0) for i in range(4)]
                    ccr2 = [r.get(0x40000034 + i * 4, 0) for i in range(4)]
                    sd_w = [r.get(syms["s_duty"] + i * 4, 0) for i in range(2)]
                    sd = [w & 0xFFFF for w in sd_w] + [w >> 16 for w in sd_w]
                    gyro = [s32(r.get(syms["g_gyro_used"] + i * 4, 0)) for i in range(3)]
                    rsp = [s32(r.get(syms["g_rate_sp"] + i * 4, 0)) for i in range(3)]
                    print("  thr=%d (%.0f%%)  M=%s" % (thr, (thr - 1000) / 10.0, m))
                    print("    pid=%s rsp=%s gyro=%s" % (pid, rsp, gyro))
                    print("    s_duty=%s  lastM=%d lastCCR=%d  T4=%s T2=%s"
                          % (sd, r.get(syms["g_last_motor"], 0),
                             r.get(syms["g_last_ccr"], 0), ccr4, ccr2))
                    print("    testm=%d testd=%d  sp_thr=%d sp_roll=%d  frames=%d rc_thr=%d rc_flags=0x%x arm_ovr=%d"
                          % (r.get(syms["g_test_motor"], 0),
                             r.get(syms["g_test_duty"], 0),
                             s32(r.get(syms["fc_sp_thr"], 0)),
                             s32(r.get(syms["fc_sp_roll"], 0)),
                             r.get(syms["g_rc_frames"], 0),
                             r.get(syms["g_rc_thr"], 0),
                             r.get(syms["g_rc_flags"], 0),
                             r.get(syms["s_arm_override"], 0)))
                    time.sleep(0.5)
                if not armed:
                    break
        finally:
            stop()
            print("=== 结束，油门已回 1000，已上锁 ===")
        return 0
    if c == "thrust":
        # thrust <起%> <止%> <步%> [每档秒数]
        # 一次连接内完成：逐档加油门 + 大字提示读数窗口，最后回 0 并上锁。
        # 第 0 档是 0%（电机停），秤读数就是整机重量 W0。
        # 注意：**不启用 g_fc_kick_en**。那个心跳看门狗是给"外部摇杆"用的，
        # 3 秒内不写 g_fc_kick 就自动上锁；而这里每条 pyocd 命令约 1 秒，
        # 启用它反而会在换档时误上锁（之前的坑）。
        p0 = int(args[1]); p1 = int(args[2]); pstep = int(args[3])
        hold = float(args[4]) if len(args) > 4 else 5.0
        need = ["g_fc_arm_req", "fc_sp_thr", "g_fc_state", "g_fc_kick_en"]
        for n in need:
            if n not in syms:
                raise SystemExit("符号 %s 不存在" % n)
        A = dict((n, syms[n]) for n in need)

        def w1(addr, val):
            batch(["write32 0x%08X 0x%X" % (addr, val & 0xFFFFFFFF)], uid)

        def rd_state():
            r = parse_reads(batch(["read32 0x%08X 4" % A["g_fc_state"],
                                   "read32 0x%08X 4" % A["fc_sp_thr"],
                                   "read32 0x%08X 4" % A["g_fc_arm_req"]], uid))
            return (r.get(A["g_fc_state"], 0),
                    s32(r.get(A["fc_sp_thr"], 0)),
                    r.get(A["g_fc_arm_req"], 0))

        print("=" * 60)
        print(" 推力扫描：%d%% -> %d%%，步长 %d%%，每档 %.1f 秒" % (p0, p1, pstep, hold))
        print(" 每出现一档提示就读一次电子秤，记下克数")
        print("=" * 60)
        print("")
        print(">>> 第 0 档：0%%（电机不转）—— 现在这个读数就是 W0 <<<")
        print("")
        try:
            # 先把油门降到最低再解锁（解锁条件：油门 < 1060 且摇杆中位）
            w1(A["g_fc_kick_en"], 0)
            w1(A["fc_sp_thr"], 1000)
            w1(A["g_fc_arm_req"], 1)
            time.sleep(0.3)
            st, thr_now, req = rd_state()
            if st != 1:
                print("!! 解锁失败：state=%d thr=%d arm_req=%d" % (st, thr_now, req))
                return 1
            print(" 已解锁（state=1, thr=%d）" % thr_now)
            print("")
            for pct in range(p0, p1 + 1, pstep):
                thr = 1000 + pct * 10
                w1(A["fc_sp_thr"], thr)
                print("-" * 60)
                print(">>> %d%%  (thr=%d) —— 读数窗口 %.1f 秒 <<<" % (pct, thr, hold))
                time.sleep(hold)
                st, thr_now, _ = rd_state()
                if st != 1:
                    print("  !! 已被上锁（state=%d），终止" % st)
                    break
                print("  （本档结束，thr 回读 %d）" % thr_now)
        finally:
            w1(A["fc_sp_thr"], 1000)
            w1(A["g_fc_arm_req"], 2)
            w1(A["g_fc_kick_en"], 0)
            print("=" * 60)
            print(" 结束：油门回 1000，已上锁")
            print(" 记录数据：python tools\\thrust.py add <档位> <克数>")
            print(" 计算结论：python tools\\thrust.py calc <W0克数>")
            print("=" * 60)
        return 0
    if c == "wdg":
        return write_var(syms, uid, "wdg", args[1])
    if c == "min":
        idx = int(args[1]); v = int(args[2])
        return write_var(syms, uid, "min%d" % idx, v)
    if c == "watch":
        n = int(args[1]) if len(args) > 1 else 10
        for _ in range(n):
            os.system("cls" if os.name == "nt" else "clear")
            cmd_status(syms, uid)
            time.sleep(1.0)
        return 0

    # 只给变量名（例如 compq8 / battmv / m1 / state）→ 直接读出来
    if c in VARS:
        return read_var(syms, uid, c)

    print("未知命令: %s" % c)
    print(__doc__)
    return 1

if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
