# -*- coding: utf-8 -*-
"""地面站（串口调试工具）—— 只用标准库，Windows 上直接跑。

用法：
    python tools\\gcs.py                 # 打开界面，选串口连接
    python tools\\gcs.py --demo          # 演示模式（不需要硬件，自动造数据）
    python tools\\gcs.py COM5            # 直接连 COM5

数据来源：机体固件 20 Hz 输出的遥测行（见 firmware/drone/Core/main.c 的 gcs_tick）
    $D1,thr,state,roll,pitch,gx,gy,gz,pid_r,pid_p,pid_y,m1,m2,m3,m4,batt_mv,loops

功能：
    · 姿态球（横滚/俯仰）
    · 四路电机输出条 + 数值
    · 四通道滚动波形（可选曲线）
    · 状态灯（上锁/解锁）、电池电压
    · 发送文本命令（与串口命令行一致）
    · 记录 CSV

注意：pyserial 没装也能用 —— 这里用 ctypes 直接调 Win32 的串口 API。
"""

import os
import sys
import time
import csv
import replay_core
import math
import threading
import ctypes
from ctypes import wintypes

# ---------------------------------------------------------------- 串口后端

GENERIC_READ = 0x80000000
GENERIC_WRITE = 0x40000000
OPEN_EXISTING = 3
INVALID_HANDLE_VALUE = ctypes.c_void_p(-1).value


class DCB(ctypes.Structure):
    _fields_ = [
        ("DCBlength", wintypes.DWORD),
        ("BaudRate", wintypes.DWORD),
        ("fBinary", wintypes.DWORD, 1),
        ("fParity", wintypes.DWORD, 1),
        ("fOutxCtsFlow", wintypes.DWORD, 1),
        ("fOutxDsrFlow", wintypes.DWORD, 1),
        ("fDtrControl", wintypes.DWORD, 2),
        ("fDsrSensitivity", wintypes.DWORD, 1),
        ("fTXContinueOnXoff", wintypes.DWORD, 1),
        ("fOutX", wintypes.DWORD, 1),
        ("fInX", wintypes.DWORD, 1),
        ("fErrorChar", wintypes.DWORD, 1),
        ("fNull", wintypes.DWORD, 1),
        ("fRtsControl", wintypes.DWORD, 2),
        ("fAbortOnError", wintypes.DWORD, 1),
        ("fDummy2", wintypes.DWORD, 17),
        ("wReserved", wintypes.WORD),
        ("XonLim", wintypes.WORD),
        ("XoffLim", wintypes.WORD),
        ("ByteSize", wintypes.BYTE),
        ("Parity", wintypes.BYTE),
        ("StopBits", wintypes.BYTE),
        ("XonChar", ctypes.c_char),
        ("XoffChar", ctypes.c_char),
        ("ErrorChar", ctypes.c_char),
        ("EofChar", ctypes.c_char),
        ("EvtChar", ctypes.c_char),
        ("wReserved1", wintypes.WORD),
    ]


class COMMTIMEOUTS(ctypes.Structure):
    _fields_ = [
        ("ReadIntervalTimeout", wintypes.DWORD),
        ("ReadTotalTimeoutMultiplier", wintypes.DWORD),
        ("ReadTotalTimeoutConstant", wintypes.DWORD),
        ("WriteTotalTimeoutMultiplier", wintypes.DWORD),
        ("WriteTotalTimeoutConstant", wintypes.DWORD),
    ]


class WinSerial(object):
    """最小可用的串口封装（Win32 API，无需 pyserial）。"""

    def __init__(self, port, baud=115200):
        self.k32 = ctypes.WinDLL("kernel32", use_last_error=True)
        self.k32.CreateFileW.restype = wintypes.HANDLE
        path = "\\\\.\\" + port
        self.h = self.k32.CreateFileW(path, GENERIC_READ | GENERIC_WRITE, 0,
                                      None, OPEN_EXISTING, 0, None)
        if self.h == INVALID_HANDLE_VALUE or self.h is None:
            raise OSError("打不开 %s（被占用或不存在）" % port)

        dcb = DCB()
        dcb.DCBlength = ctypes.sizeof(DCB)
        if not self.k32.GetCommState(self.h, ctypes.byref(dcb)):
            self.close()
            raise OSError("GetCommState 失败")
        dcb.BaudRate = baud
        dcb.ByteSize = 8
        dcb.Parity = 0          # NOPARITY
        dcb.StopBits = 0        # ONESTOPBIT
        dcb.fBinary = 1
        dcb.fParity = 0
        dcb.fDtrControl = 1     # DTR_CONTROL_ENABLE
        dcb.fRtsControl = 1     # RTS_CONTROL_ENABLE
        if not self.k32.SetCommState(self.h, ctypes.byref(dcb)):
            self.close()
            raise OSError("SetCommState 失败（波特率不支持？）")

        to = COMMTIMEOUTS(0, 0, 100, 0, 200)
        self.k32.SetCommTimeouts(self.h, ctypes.byref(to))
        self.k32.PurgeComm(self.h, 0x000F)

    def read(self, n=4096):
        buf = ctypes.create_string_buffer(n)
        got = wintypes.DWORD(0)
        ok = self.k32.ReadFile(self.h, buf, n, ctypes.byref(got), None)
        if not ok or got.value == 0:
            return b""
        return buf.raw[:got.value]

    def write(self, data):
        if isinstance(data, str):
            data = data.encode("ascii", "replace")
        wrote = wintypes.DWORD(0)
        self.k32.WriteFile(self.h, data, len(data), ctypes.byref(wrote), None)
        return wrote.value

    def close(self):
        try:
            self.k32.CloseHandle(self.h)
        except Exception:
            pass
        self.h = None


def list_ports():
    """枚举本机串口：优先用注册表（stdlib），拿不到再退回 COM1..COM16。"""
    ports = []
    try:
        import winreg
        key = winreg.OpenKey(winreg.HKEY_LOCAL_MACHINE,
                             r"HARDWARE\DEVICEMAP\SERIALCOMM")
        i = 0
        while True:
            try:
                name, value, _ = winreg.EnumValue(key, i)
                ports.append(value)
                i += 1
            except OSError:
                break
    except Exception:
        pass
    if not ports:
        ports = ["COM%d" % i for i in range(1, 17)]
    return sorted(set(ports))


# ---------------------------------------------------------------- 解析

FIELDS = ["thr", "state", "roll", "pitch", "gx", "gy", "gz",
          "pid_r", "pid_p", "pid_y", "m1", "m2", "m3", "m4",
          "batt", "loops"]


def parse_line(line):
    """把 $D1,... 解析成 dict；不是遥测行就返回 None。"""
    line = line.strip()
    if not line.startswith("$D1,"):
        return None
    parts = line[4:].split(",")
    if len(parts) < len(FIELDS):
        return None
    out = {}
    for i, name in enumerate(FIELDS):
        try:
            out[name] = int(float(parts[i]))
        except ValueError:
            return None
    return out


class DemoSource(object):
    """演示模式：没有硬件也能看界面（模拟悬停时的小幅抖动）。"""

    def __init__(self):
        self.t = 0.0
        self.loops = 0
        self.armed = 0

    def read(self):
        self.t += 0.05
        self.loops += 48
        roll = 6.0 * math.sin(self.t * 1.1)
        pitch = 4.0 * math.sin(self.t * 0.7 + 1.0)
        thr = int(1500 + 120 * math.sin(self.t * 0.25))
        gx = 40 * math.cos(self.t * 1.1)
        gy = 30 * math.cos(self.t * 0.7 + 1.0)
        gz = 8 * math.sin(self.t * 0.3)
        m = [int(200 + (thr - 1000) * 0.8)] * 4
        m[0] += int(20 * math.sin(self.t * 2))
        m[1] -= int(20 * math.sin(self.t * 2))
        line = "$D1,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d" % (
            thr, self.armed, int(roll), int(pitch),
            int(gx), int(gy), int(gz), 0, 0, 0,
            m[0], m[1], m[2], m[3], 4050, self.loops)
        return line + "\r\n"


class ReplaySource(object):
    """把黑匣子 CSV 当成一个可暂停/拖动/变速的遥测源。"""

    def __init__(self, path, speed=1.0):
        self.rows = replay_core.load_blackbox(path)
        self.t0 = self.rows[0]["t"]
        self.t1 = self.rows[-1]["t"]
        self.t = self.t0
        self.speed = float(speed)
        self.paused = False
        self.lock = threading.Lock()
        self.last_wall = time.time()

    def duration(self):
        return max(0.001, self.t1 - self.t0)

    def seek(self, t):
        with self.lock:
            self.t = max(self.t0, min(self.t1, float(t)))
            self.last_wall = time.time()

    def set_speed(self, s):
        with self.lock:
            self.speed = float(s)

    def set_paused(self, p):
        with self.lock:
            self.paused = bool(p)
            self.last_wall = time.time()

    def position(self):
        with self.lock:
            return (self.t - self.t0) / self.duration()

    def read(self):
        now = time.time()
        with self.lock:
            dt = now - self.last_wall
            self.last_wall = now
            if not self.paused:
                self.t += dt * self.speed
                if self.t > self.t1:
                    self.t = self.t1
            row, idx = replay_core.frame_at(self.rows, self.t)
            return replay_core.to_d1(row, idx)


# ---------------------------------------------------------------- 界面

import tkinter as tk
from tkinter import ttk, messagebox, filedialog
from collections import deque


class Gcs(object):
    SCOPE_N = 600            # 波形保留点数（20 Hz × 30 s）

    def __init__(self, root, port=None, demo=False, replay=None):
        self.root = root
        self.ser = None
        self.demo = None
        self.replay = None
        self._seek_guard = False
        self.running = False
        self.buf = b""
        self.last = None
        self.port_name = port
        self.csv_file = None
        self.csv_writer = None
        self.t0 = time.time()

        self.hist = {k: deque([0] * self.SCOPE_N, maxlen=self.SCOPE_N)
                     for k in ("m1", "m2", "m3", "m4")}
        self.show = {"m1": True, "m2": True, "m3": True, "m4": True}

        root.title("nobodyplane 地面站")
        root.geometry("1120x720")
        self._build()
        self._tick()

        if demo:
            self.start_demo()
        elif replay:
            self.start_replay(replay)
        elif port:
            self.port_var.set(port)
            self.connect()

    # ---------------- 布局 ----------------
    def _build(self):
        top = ttk.Frame(self.root, padding=6)
        top.pack(fill="x")

        ttk.Label(top, text="串口").pack(side="left")
        self.port_var = tk.StringVar()
        self.port_cb = ttk.Combobox(top, textvariable=self.port_var, width=10,
                                    values=list_ports())
        self.port_cb.pack(side="left", padx=4)

        ttk.Label(top, text="波特率").pack(side="left", padx=(8, 0))
        self.baud_var = tk.StringVar(value="115200")
        ttk.Combobox(top, textvariable=self.baud_var, width=8,
                     values=("115200", "230400", "57600")).pack(side="left", padx=4)

        self.btn_conn = ttk.Button(top, text="连接", command=self.toggle_conn)
        self.btn_conn.pack(side="left", padx=6)
        ttk.Button(top, text="刷新端口", command=self.refresh_ports).pack(side="left")
        ttk.Button(top, text="演示模式", command=self.start_demo).pack(side="left", padx=6)
        ttk.Button(top, text="记录 CSV", command=self.toggle_csv).pack(side="left")

        self.status = tk.StringVar(value="未连接")
        ttk.Label(top, textvariable=self.status, foreground="#555").pack(side="left", padx=10)

        rbar = ttk.Frame(self.root, padding=(6, 0, 6, 6))
        rbar.pack(fill="x")
        ttk.Button(rbar, text="回放 CSV", command=self.choose_replay).pack(side="left")
        self.replay_scale = ttk.Scale(rbar, from_=0, to=1000, command=self.on_seek)
        self.replay_scale.pack(side="left", fill="x", expand=True, padx=6)
        self.replay_scale.state(["disabled"])
        self.btn_pause = ttk.Button(rbar, text="暂停", command=self.toggle_pause,
                                    state="disabled")
        self.btn_pause.pack(side="left")
        ttk.Label(rbar, text="速度").pack(side="left", padx=(8, 0))
        self.speed_var = tk.StringVar(value="1.0")
        self.speed_cb = ttk.Combobox(rbar, textvariable=self.speed_var, width=5,
                                     values=("0.25", "0.5", "1.0", "2.0"),
                                     state="disabled")
        self.speed_cb.pack(side="left", padx=4)
        self.speed_cb.bind("<<ComboboxSelected>>", lambda _e: self.set_replay_speed())
        self.replay_label = tk.StringVar(value="")
        ttk.Label(rbar, textvariable=self.replay_label, foreground="#555").pack(
            side="left", padx=8)

        body = ttk.Frame(self.root, padding=6)
        body.pack(fill="both", expand=True)

        # 左：姿态球
        left = ttk.Frame(body)
        left.pack(side="left", fill="y")
        self.att = tk.Canvas(left, width=320, height=320, bg="#101418",
                             highlightthickness=0)
        self.att.pack()
        self.att_text = tk.StringVar(value="")
        ttk.Label(left, textvariable=self.att_text, font=("Consolas", 10)).pack(pady=4)

        # 中：数值面板
        mid = ttk.LabelFrame(body, text="实时数据", padding=8)
        mid.pack(side="left", fill="y", padx=8)
        self.vars = {}
        rows = [("油门", "thr"), ("状态", "state"), ("横滚 °", "roll"),
                ("俯仰 °", "pitch"), ("陀螺X", "gx"), ("陀螺Y", "gy"),
                ("陀螺Z", "gz"), ("PID横滚", "pid_r"), ("PID俯仰", "pid_p"),
                ("PID偏航", "pid_y"), ("M1 ‰", "m1"), ("M2 ‰", "m2"),
                ("M3 ‰", "m3"), ("M4 ‰", "m4"), ("电池 mV", "batt"),
                ("循环", "loops")]
        for r, (label, key) in enumerate(rows):
            ttk.Label(mid, text=label, width=10).grid(row=r, column=0, sticky="w")
            v = tk.StringVar(value="-")
            ttk.Label(mid, textvariable=v, width=12, font=("Consolas", 10)).grid(
                row=r, column=1, sticky="e")
            self.vars[key] = v

        # 右：电机条
        right = ttk.LabelFrame(body, text="电机输出", padding=8)
        right.pack(side="left", fill="y")
        self.bars = []
        for i in range(4):
            f = ttk.Frame(right)
            f.pack(fill="x", pady=3)
            ttk.Label(f, text="M%d" % (i + 1), width=3).pack(side="left")
            c = tk.Canvas(f, width=150, height=18, bg="#20262c", highlightthickness=0)
            c.pack(side="left", padx=4)
            self.bars.append(c)

        # 下：波形
        bottom = ttk.Frame(self.root, padding=6)
        bottom.pack(fill="both", expand=True)
        bar = ttk.Frame(bottom)
        bar.pack(fill="x")
        for k in ("m1", "m2", "m3", "m4"):
            var = tk.BooleanVar(value=True)
            ttk.Checkbutton(bar, text=k.upper(), variable=var,
                            command=lambda k=k, v=var: self.show.__setitem__(k, v.get())
                            ).pack(side="left")
        self.scope = tk.Canvas(bottom, height=200, bg="#0d1117", highlightthickness=0)
        self.scope.pack(fill="both", expand=True, pady=4)

        # 命令行
        cmd = ttk.Frame(self.root, padding=6)
        cmd.pack(fill="x")
        ttk.Label(cmd, text="命令").pack(side="left")
        self.cmd_var = tk.StringVar()
        e = ttk.Entry(cmd, textvariable=self.cmd_var)
        e.pack(side="left", fill="x", expand=True, padx=6)
        e.bind("<Return>", lambda _e: self.send_cmd())
        ttk.Button(cmd, text="发送", command=self.send_cmd).pack(side="left")

    def refresh_ports(self):
        self.port_cb["values"] = list_ports()

    # ---------------- 连接 ----------------
    def toggle_conn(self):
        if self.running:
            self.disconnect()
        else:
            self.connect()

    def connect(self):
        port = self.port_var.get().strip()
        if not port:
            messagebox.showwarning("提示", "先选一个串口（点“刷新端口”）")
            return
        try:
            self.ser = WinSerial(port, int(self.baud_var.get()))
        except Exception as e:
            messagebox.showerror("串口打不开", str(e))
            return
        self.demo = None
        self.replay = None
        self._replay_controls(False)
        self.replay_label.set("")
        self.running = True
        self.btn_conn.config(text="断开")
        self.status.set("已连接 %s @ %s" % (port, self.baud_var.get()))
        threading.Thread(target=self._reader, daemon=True).start()

    def disconnect(self):
        self.running = False
        time.sleep(0.05)
        if self.ser:
            self.ser.close()
            self.ser = None
        self.replay = None
        self._replay_controls(False)
        self.replay_label.set("")
        self.btn_conn.config(text="连接")
        self.status.set("未连接")

    def start_demo(self):
        if self.ser:
            self.disconnect()
        self.replay = None
        self._replay_controls(False)
        self.demo = DemoSource()
        self.running = True
        self.btn_conn.config(text="断开")
        self.status.set("演示模式（无硬件）")
        threading.Thread(target=self._reader, daemon=True).start()

    # ---------------- 黑匣子回放 ----------------
    def _replay_controls(self, on):
        st = ["!disabled"] if on else ["disabled"]
        self.replay_scale.state(st)
        self.btn_pause.state(st)
        self.speed_cb.state(st)

    def choose_replay(self):
        path = filedialog.askopenfilename(
            title="选择黑匣子 CSV", filetypes=[("CSV", "*.csv")])
        if path:
            self.start_replay(path)

    def start_replay(self, path):
        if self.ser:
            self.disconnect()
        self.demo = None
        self.replay = ReplaySource(path)
        self.running = True
        self.btn_conn.config(text="断开")
        self.status.set("回放 %s" % os.path.basename(path))
        n = len(self.replay.rows)
        self.replay_label.set("%.2f s / %.0f Hz" % (
            self.replay.duration(),
            (n - 1) / self.replay.duration() if n > 1 else 0))
        self._replay_controls(True)
        self.btn_pause.config(text="暂停")
        self.speed_var.set("1.0")
        threading.Thread(target=self._reader, daemon=True).start()

    def toggle_pause(self):
        if not self.replay:
            return
        self.replay.set_paused(not self.replay.paused)
        self.btn_pause.config(text="继续" if self.replay.paused else "暂停")

    def set_replay_speed(self):
        if not self.replay:
            return
        try:
            self.replay.set_speed(float(self.speed_var.get()))
        except ValueError:
            pass

    def on_seek(self, value):
        if not self.replay or self._seek_guard:
            return
        t = self.replay.t0 + self.replay.duration() * float(value) / 1000.0
        self.replay.seek(t)
        self.last = None
        for k in self.hist:
            self.hist[k].clear()
            self.hist[k].extend([0] * self.SCOPE_N)

    def _reader(self):
        while self.running:
            if self.demo:
                chunk = self.demo.read().encode()
                time.sleep(0.05)
            elif self.replay:
                chunk = self.replay.read().encode()
                time.sleep(0.05)
            elif self.ser:
                try:
                    chunk = self.ser.read()
                except Exception:
                    break
                if not chunk:
                    continue
            else:
                break
            self.buf += chunk

            # 2026-11-30：不能按 '\n' 切行！
            # 同一条 USART1 TX 上还混着二进制 TLM 帧，其中的数据字节可能就是 0x0A，
            # 会把 $D1 文本行截断（实测 20 行/秒只收到 14 行）。
            # 正确做法：按 "$D1," 标记切分，二进制垃圾直接丢掉。
            while True:
                i = self.buf.find(b"$D1,")
                if i < 0:
                    if len(self.buf) > 16:
                        self.buf = self.buf[-8:]      # 只留尾巴，防止标记被截断
                    break
                if i > 0:
                    self.buf = self.buf[i:]           # 丢掉标记前的垃圾
                j = self.buf.find(b"\n")
                k = self.buf.find(b"$D1,", 5)
                if k > 0 and (j < 0 or k < j):
                    seg = self.buf[:k]                # 被二进制截断：仍尝试解析到下一个标记
                    self.buf = self.buf[k:]
                elif j >= 0:
                    seg = self.buf[:j]
                    self.buf = self.buf[j + 1:]
                else:
                    break                             # 还没收完，等下一次
                d = parse_line(seg.decode("ascii", "replace"))
                if d:
                    self.last = d
                    for k2 in ("m1", "m2", "m3", "m4"):
                        self.hist[k2].append(d[k2])
                    if self.csv_writer:
                        d["t"] = round(time.time() - self.t0, 3)
                        self.csv_writer.writerow([d["t"]] + [d[k2] for k2 in FIELDS])
            if len(self.buf) > 4096:
                self.buf = b""

    # ---------------- CSV ----------------
    def toggle_csv(self):
        if self.csv_writer:
            try:
                self.csv_file.close()
            except Exception:
                pass
            self.csv_file = None
            self.csv_writer = None
            self.status.set("CSV 已停止")
            return
        path = filedialog.asksaveasfilename(
            defaultextension=".csv", initialfile="gcs_log.csv",
            filetypes=[("CSV", "*.csv")])
        if not path:
            return
        self.csv_file = open(path, "w", newline="", encoding="utf-8")
        self.csv_writer = csv.writer(self.csv_file)
        self.csv_writer.writerow(["t"] + FIELDS)
        self.status.set("记录到 " + os.path.basename(path))

    # ---------------- 发送 ----------------
    def send_cmd(self):
        txt = self.cmd_var.get().strip()
        if not txt:
            return
        if self.ser:
            self.ser.write(txt + "\r\n")
            self.cmd_var.set("")
        else:
            self.status.set("演示模式不能发命令")

    # ---------------- 刷新 ----------------
    def _tick(self):
        d = self.last
        if self.replay:
            self._seek_guard = True
            self.replay_scale.set(self.replay.position() * 1000.0)
            self._seek_guard = False
        if d:
            for k, v in self.vars.items():
                if k == "state":
                    v.set("ARMED" if d[k] else "DISARM")
                else:
                    v.set(str(d[k]))
            self._draw_attitude(d)
            self._draw_bars(d)
            self._draw_scope()
            self.att_text.set("横滚 %+d°   俯仰 %+d°   %s" % (
                d["roll"], d["pitch"], "已解锁" if d["state"] else "上锁"))
        self.root.after(50, self._tick)

    def _draw_attitude(self, d):
        c = self.att
        c.delete("all")
        W = int(c["width"])
        H = int(c["height"])
        cx, cy, R = W // 2, H // 2, min(W, H) // 2 - 10

        # 天空
        c.create_oval(cx - R, cy - R, cx + R, cy + R, fill="#2a6fb0", outline="#888")
        # 地面（按俯仰平移 + 按横滚旋转）
        pitch = max(-60, min(60, d["pitch"]))
        roll = d["roll"] % 360
        dy = pitch * (R / 45.0)
        ang = math.radians(-roll)
        # 地平线两端（足够长，再用圆裁剪点集）
        L = R * 2.2
        hx, hy = -math.sin(ang), math.cos(ang)      # 地平线方向
        x1, y1 = cx - hx * L, cy - hy * L + dy
        x2, y2 = cx + hx * L, cy + hy * L + dy
        # 取"线下"的半圆点集
        pts = [x1, y1, x2, y2]
        base = math.atan2(y2 - cy, x2 - cx)
        for i in range(41):
            a = base + math.pi * i / 40.0
            pts += [cx + R * math.cos(a), cy + R * math.sin(a)]
        c.create_polygon(pts, fill="#6b4b2a", outline="")
        # 地平线
        c.create_line(x1, y1, x2, y2, fill="#f0f0f0", width=2)

        # 中心飞机符号
        c.create_line(cx - 40, cy, cx - 12, cy, fill="#ffd24a", width=3)
        c.create_line(cx + 12, cy, cx + 40, cy, fill="#ffd24a", width=3)
        c.create_line(cx, cy - 6, cx, cy + 6, fill="#ffd24a", width=3)
        c.create_oval(cx - 3, cy - 3, cx + 3, cy + 3, outline="#ffd24a")

        # 横滚刻度
        for a in (-60, -30, 0, 30, 60):
            ra = math.radians(a - 90 + roll)
            xa = cx + (R - 6) * math.cos(ra)
            ya = cy + (R - 6) * math.sin(ra)
            c.create_line(cx + (R - 14) * math.cos(ra), cy + (R - 14) * math.sin(ra),
                          xa, ya, fill="#dddddd")

    def _draw_bars(self, d):
        for i, cv in enumerate(self.bars):
            cv.delete("all")
            W = int(cv["width"])
            H = int(cv["height"])
            v = max(0, min(1000, d["m%d" % (i + 1)]))
            w = int(W * v / 1000.0)
            color = "#3ba55d" if v < 700 else ("#e0a63a" if v < 900 else "#d9534f")
            cv.create_rectangle(0, 0, w, H, fill=color, outline="")
            cv.create_text(4, H // 2, anchor="w", fill="#eaeaea", text=str(v),
                           font=("Consolas", 9))

    def _draw_scope(self):
        c = self.scope
        c.delete("all")
        W = int(c["width"]) or 1
        H = int(c["height"]) or 1
        c.create_line(0, H - 1, W, H - 1, fill="#333")
        colors = {"m1": "#4fc3f7", "m2": "#81c784", "m3": "#ffb74d", "m4": "#e57373"}
        n = self.SCOPE_N
        for k, col in colors.items():
            if not self.show[k]:
                continue
            pts = []
            data = list(self.hist[k])
            for i, v in enumerate(data):
                x = W * i / float(n - 1)
                y = H - 4 - (H - 12) * max(0, min(1000, v)) / 1000.0
                pts += [x, y]
            if len(pts) >= 4:
                c.create_line(pts, fill=col, width=1)
        c.create_text(6, 8, anchor="w", text="电机输出 0~1000‰（最近 30 s）",
                      fill="#777", font=("Consolas", 9))


def main():
    argv = sys.argv[1:]
    demo = "--demo" in argv
    replay = None
    port = None
    i = 0
    while i < len(argv):
        a = argv[i]
        if a == "--replay" and i + 1 < len(argv):
            replay = argv[i + 1]
            i += 2
            continue
        if a.upper().startswith("COM"):
            port = a
        i += 1
    root = tk.Tk()
    Gcs(root, port=port, demo=demo, replay=replay)
    root.mainloop()


if __name__ == "__main__":
    main()

