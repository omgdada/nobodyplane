"""第 0 步：电脑上的虚拟四轴。

键盘当手柄，跑的是和真机同一套逻辑（协议打包 -> 解包 -> 状态机 -> PID -> 混控）。

     python sim/simulator.py

只依赖标准库，Python 3.8 可跑。界面故意用 ASCII，避免 Windows 控制台中文乱码。
"""

import os
import sys

_ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
if _ROOT not in sys.path:
    sys.path.insert(0, _ROOT)

import math
import time
from collections import deque

from tools.proto import (RCFrame, TLMFrame, State, clamp, deadband,
                         F_ARM, F_TAKEOFF, F_LAND, F_ESTOP, F_MODE,
                         H_IMU_OK, H_RADIO_OK, H_MOTOR_OK, uart_pack, UartParser,
                         UART_TYPE_RC, UART_TYPE_TLM)
from sim.flight import FlightController, Motors, G

CLEAR = "\x1b[H\x1b[2J"


# ---------------------------------------------------------------- 物理

class Physics:
    """够用的简化模型：推力只影响高度，电机差动产生角加速度。

    不追求真实，只追求"控制方向对、能观察到振荡和发散"。
    """

    K_ANG = 2500.0     # 电机差动 -> 角加速度 deg/s^2
    DAMP = 6.0         # 角速度阻尼 1/s
    IMU_DELAY = 3      # 传感器/滤波延迟，单位是 10ms 采样。没有这个，调参永远不会振

    def __init__(self):
        self.alt = 0.0
        self.vz = 0.0
        self.roll = 0.0
        self.pitch = 0.0
        self.yaw = 0.0
        self.roll_rate = 0.0
        self.pitch_rate = 0.0
        self.yaw_rate = 0.0
        self._hist = deque(maxlen=self.IMU_DELAY + 1)

    @property
    def flying(self):
        return self.alt > 0.02

    def step(self, motors, dt):
        m = motors.out

        # ---- 垂直（带一点空气阻力，避免无限加速）
        thrust = motors.total_thrust          # 1.0 = 悬停
        az = (thrust - 1.0) * G - 1.0 * self.vz
        if self.alt <= 0.0 and az < 0.0:
            self.alt = 0.0
            self.vz = 0.0
        else:
            self.vz += az * dt
            self.alt += self.vz * dt
            if self.alt < 0.0:
                self.alt = 0.0
                self.vz = 0.0

        # ---- 角运动（和 flight.mix 的符号严格对应）
        dr = ((m[0] + m[2]) - (m[1] + m[3])) * 0.5
        dp = ((m[0] + m[1]) - (m[2] + m[3])) * 0.5
        dy = ((m[1] + m[2]) - (m[0] + m[3])) * 0.5

        self.roll_rate += (self.K_ANG * dr - self.DAMP * self.roll_rate) * dt
        self.pitch_rate += (self.K_ANG * dp - self.DAMP * self.pitch_rate) * dt
        self.yaw_rate += (self.K_ANG * 0.35 * dy - self.DAMP * self.yaw_rate) * dt

        # 落地时摩擦把角速度吃掉
        if not self.flying:
            self.roll = self.pitch = 0.0
            self.roll_rate *= 0.5
            self.pitch_rate *= 0.5
            self.yaw_rate *= 0.9

        self.roll += self.roll_rate * dt
        self.pitch += self.pitch_rate * dt
        self.yaw += self.yaw_rate * dt

    def imu(self):
        """返回 (陀螺仪 deg/s, 加速度计 g)，带一点延迟模拟真实传感器+滤波。"""
        r = math.radians(self.roll)
        p = math.radians(self.pitch)
        ax = -math.sin(p)
        ay = math.sin(r) * math.cos(p)
        az = math.cos(r) * math.cos(p)
        gyro = (self.roll_rate, self.pitch_rate, self.yaw_rate)
        acc = (ax, ay, az)
        self._hist.append((gyro, acc))
        return self._hist[0]


# ---------------------------------------------------------------- 手柄

class KeyboardPad:
    """把键盘按键变成摇杆量。松手即回中（油門除外，油門是保持的）。"""

    THR_RATE = 0.55   # 每秒油門变化量

    def __init__(self):
        self.thr = 0.0
        self.roll = 0.0
        self.pitch = 0.0
        self.yaw = 0.0
        self.arm_switch = False      # 空格 = 解锁开关（按一下切换）
        self.mode_manual = False
        self.link_cut = False
        self.reset_requested = False
        self.events = deque(maxlen=4)

    def _smooth(self, cur, target, dt, rate=8.0):
        return cur + clamp(target - cur, -rate * dt, rate * dt)

    def update(self, dt):
        t_roll = t_pitch = t_yaw = 0.0
        t_thr = self.thr

        while msvcrt_kbhit():
            ch = msvcrt_getwch()
            if ch in ("\x00", "\xe0"):      # 方向键等双字节，丢掉第二个字节
                msvcrt_getwch()
                continue
            if ch == "q" or ch == "\x1b":
                return False
            if ch == "w":
                t_pitch = 1.0
            elif ch == "s":
                t_pitch = -1.0
            elif ch == "a":
                t_roll = -1.0
            elif ch == "d":
                t_roll = 1.0
            elif ch == "j":
                t_yaw = -1.0
            elif ch == "l":
                t_yaw = 1.0
            elif ch == "i":
                t_thr = clamp(t_thr + self.THR_RATE * dt, 0.0, 1.0)
            elif ch == "k":
                t_thr = clamp(t_thr - self.THR_RATE * dt, 0.0, 1.0)
            elif ch == "x":
                self.events.append("!! ESTOP")
                t_thr = 0.0
            elif ch == "m":
                self.mode_manual = not self.mode_manual
                self.events.append("mode = " + ("MANUAL" if self.mode_manual else "STAB"))
            elif ch == "t":
                self.events.append("takeoff")
                t_thr = 0.55
            elif ch == "g":
                self.events.append("land")
                t_thr = 0.0
            elif ch == " ":
                self.arm_switch = not self.arm_switch
                self.events.append("ARM " + ("ON" if self.arm_switch else "OFF"))
                if not self.arm_switch:
                    t_thr = 0.0
            elif ch == "p":
                self.link_cut = not self.link_cut
                self.events.append("link " + ("CUT" if self.link_cut else "OK"))
            elif ch == "r":
                self.reset_requested = True
                self.events.append("reset")

        self.roll = self._smooth(self.roll, t_roll, dt)
        self.pitch = self._smooth(self.pitch, t_pitch, dt)
        self.yaw = self._smooth(self.yaw, t_yaw, dt)
        self.thr = t_thr
        return True


# Windows 下 msvcrt 的薄封装，方便以后换平台
if os.name == "nt":
    import msvcrt

    def msvcrt_kbhit():
        return msvcrt.kbhit()

    def msvcrt_getwch():
        return msvcrt.getwch()

    def msvcrt_key_down(ch):
        # msvcrt 没有"按住"检测，用读到的按键做一次性触发
        return False
else:  # 简单兜底，非 Windows 用 input 阻塞（仅用于跑通测试）
    def msvcrt_kbhit():
        return False

    def msvcrt_getwch():
        return ""

    def msvcrt_key_down(ch):
        return False


# ---------------------------------------------------------------- 显示

def bar(v, width=20, ch="#"):
    n = int(round(clamp(v, 0.0, 1.0) * width))
    return ch * n + "-" * (width - n)


def render(fc, phy, pad, lost, bat_v, fps):
    st = State.name(fc.state)
    link = "LOST" if lost else "OK"
    lines = [
        "",
        "  NOBODYPLANE  -  step 0 simulator",
        "  " + "=" * 62,
        "  STATE %-9s  LINK %-5s  MODE %-6s  %.0f fps" % (
            st, link, "MANUAL" if pad.mode_manual else "STAB", fps),
        "  " + "-" * 62,
        "  ALT   %6.2f m    VZ %+6.2f m/s" % (phy.alt, phy.vz),
        "  ATT   R %+6.1f  P %+6.1f   YR %+6.1f" % (phy.roll, phy.pitch, phy.yaw_rate),
        "  GYRO  R %+6.1f  P %+6.1f   Y %+6.1f" % (
            fc.att.roll_rate, fc.att.pitch_rate, fc.att.yaw_rate),
        "  " + "-" * 62,
        "  MOTOR " + " ".join("[%3.0f%%]" % (m * 100) for m in fc.motors.out),
        "  THR   " + bar(fc.thr_cmd, 24) + " %3.0f%%" % (fc.thr_cmd * 100),
        "  STICK roll %+4.2f  pitch %+4.2f  yaw %+4.2f" % (
            pad.roll, pad.pitch, pad.yaw),
        "  BAT   %.2f V" % bat_v,
        "  " + "-" * 62,
        "  w/s pitch   a/d roll   j/l yaw   i/k throttle",
        "  t takeoff   g land     x ESTOP   m mode      p link loss",
        "  r reset     q quit",
    ]
    if fc.last_error:
        lines.append("  ! " + fc.last_error)
    for e in pad.events:
        lines.append("  > " + e)
    lines.append("  " + "=" * 62)
    return "\n".join(lines)


# ---------------------------------------------------------------- 主循环

def demo():
    """脚本化跑一遍：解锁 -> 起飞 -> 悬停 -> 断链 -> 失控保护。不需要键盘。"""
    fc = FlightController()
    phy = Physics()
    dt = 0.01
    t = 0.0
    seq = 0
    next_print = 0.0

    def phase(t):
        if t < 1.5:
            return 0.0, F_ARM, True       # 解锁（1 秒长按）
        if t < 3.0:
            return 0.52, F_ARM, True      # 起飞爬升
        if t < 4.2:
            return 0.40, F_ARM, True      # 近似悬停
        if t < 5.0:
            return 0.40, F_ARM, False     # 模拟无线中断 0.8 秒
        if t < 6.0:
            return 0.40, F_ARM, True      # 链路恢复，退出失控保护
        if t < 9.0:
            return 0.35, F_ARM, True      # 缓降
        return 0.0, 0, True               # 收油門 3 秒 -> 判定落地并上锁

    print("  time  state      thr   alt    vz     motors")
    while t < 13.5:
        thr, flags, link = phase(t)
        rc = RCFrame(seq=seq, thr=int(1000 + thr * 1000), flags=flags)
        seq = (seq + 1) & 0xFF
        rc = RCFrame.unpack(rc.pack())
        delivered = rc if link else None
        if delivered:
            fc.stick_roll = fc.stick_pitch = fc.stick_yaw = 0.0
        fc.update(delivered, dt, link_ok=delivered is not None)
        phy.step(fc.motors, dt)
        gyro, acc = phy.imu()
        fc.att.update(gyro, acc, dt)

        if t >= next_print:
            print("  %5.2f  %-9s  %4.2f  %5.2f  %+5.2f  %s" % (
                t, State.name(fc.state), fc.thr_cmd, phy.alt, phy.vz,
                " ".join("%3.0f%%" % (m * 100) for m in fc.motors.out)))
            next_print += 0.5
        t += dt


def main():
    if "--demo" in sys.argv:
        demo()
        return

    plain = "--plain" in sys.argv

    fc = FlightController()
    phy = Physics()
    pad = KeyboardPad()

    bat = 4.20
    lost = False
    seq = 0
    dt = 0.01
    last = time.perf_counter()
    clear = "" if plain else CLEAR
    frames = 0
    fps_t = 0.0
    fps = 0.0
    shown = 0

    try:
        while True:
            now = time.perf_counter()
            elapsed = now - last
            if elapsed < dt:
                time.sleep(dt - elapsed)
                continue
            last = now

            if not pad.update(dt):
                break
            lost = pad.link_cut

            if pad.reset_requested:
                pad.reset_requested = False
                fc = FlightController()
                phy = Physics()
                bat = 4.20
                pad.thr = 0.0
                pad.arm_switch = False

            # ---- 造一帧 RC，走一遍真实的打包/解包
            flags = 0
            if pad.arm_switch:
                flags |= F_ARM
            if pad.mode_manual:
                flags |= F_MODE

            rc = RCFrame(
                seq=seq,
                thr=int(1000 + pad.thr * 1000),
                yaw=int(pad.yaw * 500),
                pitch=int(pad.pitch * 500),
                roll=int(pad.roll * 500),
                flags=flags,
                vbat10=int(bat * 10),
            )
            seq = (seq + 1) & 0xFF
            wire = uart_pack(UART_TYPE_RC, rc.pack())

            # 模拟链路：把包丢掉就等于失控
            delivered = None
            if not lost:
                parser = UartParser()
                for ftype, payload in parser.feed(wire):
                    if ftype == UART_TYPE_RC:
                        delivered = RCFrame.unpack(payload)

            # ---- 飞控
            if delivered:
                fc.stick_roll = deadband(delivered.roll) / 500.0
                fc.stick_pitch = deadband(delivered.pitch) / 500.0
                fc.stick_yaw = deadband(delivered.yaw) / 500.0
            fc.update(delivered, dt, link_ok=delivered is not None)

            # ---- 物理与"传感器反馈"
            phy.step(fc.motors, dt)
            gyro, acc = phy.imu()
            fc.att.update(gyro, acc, dt)

            # ---- 电池
            bat -= sum(fc.motors.out) / 4.0 * 0.00008
            if bat < 3.30:
                bat = 3.30

            # ---- 显示
            frames += 1
            fps_t += dt
            shown += 1
            if fps_t >= 0.5:
                fps = frames / fps_t
                frames = 0
                fps_t = 0.0

            if plain:
                # 不清屏，每 0.3 秒滚一次，兼容不支持 ANSI 的终端
                if shown % 30 == 0:
                    sys.stdout.write(render(fc, phy, pad, lost, bat, fps) + "\n")
                    sys.stdout.flush()
            else:
                sys.stdout.write(clear + render(fc, phy, pad, lost, bat, fps) + "\n")
                sys.stdout.flush()
    except KeyboardInterrupt:
        pass
    finally:
        fc.motors.stop()
        sys.stdout.write(CLEAR + "\n  bye. motors stopped.\n")


if __name__ == "__main__":
    main()
