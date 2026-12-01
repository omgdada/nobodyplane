"""飞控核心逻辑的 Python 版（后续要逐行翻译成 STM32 的 C 代码）。

这里刻意保持"和 C 代码同构"：
- 固定步长 dt
- 只有简单数学，不用 numpy
- 每个函数都能直接映射成 C 函数

单位约定：
    角度 deg，角速度 deg/s，时间 s，油門 0..1
"""

import math
from collections import deque

from tools.proto import State

G = 9.81


# ---------------------------------------------------------------- 小工具

def clamp(v, lo, hi):
    return lo if v < lo else (hi if v > hi else v)


def lowpass(prev, new, alpha):
    """一阶低通。alpha 越小越平滑。"""
    return prev + alpha * (new - prev)


def acc_to_angle(ax, ay, az):
    """由加速度计重力分量算横滚/俯仰角（度）。静止或匀速时有效。"""
    roll = math.degrees(math.atan2(ay, az))
    pitch = math.degrees(math.atan2(-ax, math.sqrt(ay * ay + az * az)))
    return roll, pitch


# ---------------------------------------------------------------- PID

class PID:
    """带积分限幅和微分低通的 PID。out = Kp*e + Ki*∫e + Kd*de/dt"""

    def __init__(self, kp, ki=0.0, kd=0.0, i_limit=200.0, d_alpha=0.15):
        self.kp, self.ki, self.kd = kp, ki, kd
        self.i_limit = i_limit
        self.d_alpha = d_alpha
        self._i = 0.0
        self._d = 0.0
        self._prev_e = None

    def reset(self):
        self._i = 0.0
        self._d = 0.0
        self._prev_e = None

    def update(self, err, dt):
        self._i = clamp(self._i + err * dt, -self.i_limit, self.i_limit)
        if self._prev_e is None:
            derr = 0.0
        else:
            derr = (err - self._prev_e) / dt if dt > 0 else 0.0
        self._prev_e = err
        self._d = lowpass(self._d, derr, self.d_alpha)
        return self.kp * err + self.ki * self._i + self.kd * self._d


# ---------------------------------------------------------------- 姿态解算

class Attitude:
    """互补滤波：陀螺积分 + 加速度计修正。等价于 C 里的 attitude_update()。"""

    def __init__(self, alpha=0.98):
        self.alpha = alpha
        self.roll = 0.0
        self.pitch = 0.0
        self.roll_rate = 0.0
        self.pitch_rate = 0.0
        self.yaw_rate = 0.0

    def update(self, gyro, acc, dt):
        gx, gy, gz = gyro
        ax, ay, az = acc
        self.roll_rate = gx
        self.pitch_rate = gy
        self.yaw_rate = gz

        mag = math.sqrt(ax * ax + ay * ay + az * az)
        # 加速度计模长接近 1g 才认为是"可信的重力方向"
        trust = mag > 0.7 and mag < 1.3
        r_acc, p_acc = acc_to_angle(ax, ay, az) if trust else (self.roll, self.pitch)

        self.roll = self.alpha * (self.roll + gx * dt) + (1 - self.alpha) * r_acc
        self.pitch = self.alpha * (self.pitch + gy * dt) + (1 - self.alpha) * p_acc

    def reset(self):
        self.roll = self.pitch = 0.0
        self.roll_rate = self.pitch_rate = self.yaw_rate = 0.0


# ---------------------------------------------------------------- 混控

def mix(thr, roll, pitch, yaw):
    """X 型混控，输入 -1..1（油門 0..1），输出 4 路 0..1。

    M1 = thr + pitch + roll - yaw      (前左)
    M2 = thr + pitch - roll + yaw      (前右)
    M3 = thr - pitch + roll + yaw      (后左)
    M4 = thr - pitch - roll - yaw      (后右)

    注意：真实机体上电机转向/桨的正反必须实测，符号错了就是翻跟头。
    """
    return (
        thr + pitch + roll - yaw,
        thr + pitch - roll + yaw,
        thr - pitch + roll + yaw,
        thr - pitch - roll - yaw,
    )


# ---------------------------------------------------------------- 电机

class Motors:
    """有刷电机：PWM → 推力，带一阶惯性。idle 保持 5% 不死转。"""

    IDLE = 0.05
    TAU = 0.03          # 电机响应时间常数 s
    MAX_ACCEL_G = 2.2   # 满油門推重比（1S 有刷典型 1.8~2.5）

    def __init__(self):
        self.out = [0.0, 0.0, 0.0, 0.0]
        self.armed = False

    def set(self, values, dt=0.01):
        alpha = clamp(dt / self.TAU, 0.0, 1.0)
        for i in range(4):
            v = clamp(values[i], self.IDLE, 1.0) if self.armed else 0.0
            self.out[i] = lowpass(self.out[i], v, alpha)

    def stop(self):
        for i in range(4):
            self.out[i] = 0.0

    @property
    def total_thrust(self):
        """返回推重比倍数（1.0 = 刚好悬停）。"""
        return sum(self.out) / 4.0 * self.MAX_ACCEL_G


# ---------------------------------------------------------------- 飞控

class FlightController:
    """整机逻辑：状态机 + 姿态环 + 角速度环 + 混控 + 安全保护。

    对应 C 代码里的 fc_update()。
    """

    # 参数（先保守，实机必须重调）
    ANGLE_MAX = 30.0        # 自稳模式最大倾角
    ANGLE_KP = 6.0          # 角度环 → 目标角速度
    RATE_KP = 0.0035        # 角速度环（deg/s → 油門增量）
    RATE_KI = 0.0008
    RATE_KD = 0.00002
    YAW_KP = 0.002

    # 保护阈值
    LINK_LOST_MS = 200      # 丢包多久进入 FAILSAFE
    LINK_DEAD_MS = 1500     # 丢包多久彻底停桨
    TILT_LIMIT = 60.0       # 超过这个角度判定为翻车
    TILT_HOLD_S = 0.5
    LAND_THR = 0.12         # 低于这个油門视为落地
    LAND_HOLD_S = 3.0       # 持续低油門多久判定已落地（无高度传感器，只能靠时间）
    ARM_HOLD_S = 1.0        # 解锁键长按时间
    ARM_THR_MAX = 0.05      # 解锁时油門必须低于此值

    def __init__(self):
        self.state = State.DISARMED
        self.att = Attitude()
        self.motors = Motors()
        self.pid_r = PID(self.RATE_KP, self.RATE_KI, self.RATE_KD)
        self.pid_p = PID(self.RATE_KP, self.RATE_KI, self.RATE_KD)
        self.pid_y = PID(self.YAW_KP, 0.0, 0.0)

        self._arm_timer = 0.0
        self._tilt_timer = 0.0
        self._land_timer = 0.0
        self._link_lost = 0.0
        self._prev_flags = 0
        self._failsafe_thr = 0.0

        self.tgt_roll = 0.0
        self.tgt_pitch = 0.0
        self.tgt_yaw_rate = 0.0
        self.thr_cmd = 0.0
        self.last_error = ""

        # 摇杆输入（-1..1），由 simulator 每帧写入
        self.stick_roll = 0.0
        self.stick_pitch = 0.0
        self.stick_yaw = 0.0

    # ----- 外部接口

    def update(self, rc, dt, link_ok=True):
        """rc: RCFrame 或 None（无包）。dt: 秒。"""
        self._tick_timers(dt, link_ok)

        flags = rc.flags if rc else 0
        rising = flags & ~self._prev_flags

        # 急停最高优先级，任何时候都生效
        if flags & 0x08:  # F_ESTOP
            self._disarm("急停")
            self._prev_flags = flags
            return

        thr_in = clamp((rc.thr - 1000) / 1000.0, 0.0, 1.0) if rc else 0.0

        self._run_state_machine(rc, flags, rising, thr_in, dt, link_ok)
        self._control(thr_in, flags, dt)

        self.motors.armed = self.state in (State.ARMED, State.FLYING, State.FAILSAFE)
        if not self.motors.armed:
            self.motors.stop()
        self._prev_flags = flags

    # ----- 内部

    def _tick_timers(self, dt, link_ok):
        if link_ok:
            self._link_lost = 0.0
        else:
            self._link_lost += dt
            # 最后一道防线：彻底失联就把桨停掉（宁可掉下来，也不飞走）
            if (self._link_lost * 1000 > self.LINK_DEAD_MS
                    and self.state in (State.ARMED, State.FLYING, State.FAILSAFE)):
                self._disarm("失控超时，停桨")

    def _disarm(self, why):
        if self.state != State.DISARMED:
            self.last_error = why
        self.state = State.DISARMED
        self.motors.stop()
        self.pid_r.reset()
        self.pid_p.reset()
        self.pid_y.reset()

    def _run_state_machine(self, rc, flags, rising, thr_in, dt, link_ok):
        s = self.state

        if s == State.DISARMED:
            if not link_ok:
                return
            if thr_in > self.ARM_THR_MAX:
                return
            if flags & 0x01:  # F_ARM
                self._arm_timer += dt
                if self._arm_timer >= self.ARM_HOLD_S:
                    self.state = State.ARMED
                    self._arm_timer = 0.0
                    self.att.reset()
                    self.pid_r.reset()
                    self.pid_p.reset()
                    self.pid_y.reset()
                    self.last_error = ""
            else:
                self._arm_timer = 0.0

        elif s == State.ARMED:
            if not link_ok and self._link_lost * 1000 > self.LINK_LOST_MS:
                self.state = State.FAILSAFE
                self._land_timer = 0.0
                return
            if thr_in > 0.10:
                self.state = State.FLYING
            elif (flags & 0x01) == 0 and thr_in <= self.ARM_THR_MAX:
                self._disarm("手动上锁")

        elif s == State.FLYING:
            if not link_ok and self._link_lost * 1000 > self.LINK_LOST_MS:
                self.state = State.FAILSAFE
                self._failsafe_thr = thr_in
                return
            if flags & 0x04:  # F_LAND
                self.state = State.FAILSAFE
                self._land_timer = 0.0
                self._failsafe_thr = thr_in
                return
            if thr_in < self.LAND_THR:
                self._land_timer += dt
                if self._land_timer >= self.LAND_HOLD_S:
                    self._disarm("落地")
            else:
                self._land_timer = 0.0

        elif s == State.FAILSAFE:
            if link_ok and thr_in < self.LAND_THR:
                self._land_timer += dt
                if self._land_timer >= self.LAND_HOLD_S:
                    self._disarm("落地")
            elif link_ok and thr_in > 0.10:
                self.state = State.FLYING
                self._land_timer = 0.0

    def _control(self, thr_in, flags, dt):
        mode_manual = bool(flags & 0x10)  # F_MODE

        if self.state in (State.ARMED,):
            # 已解锁但还没起飞：电机怠速，姿态不参与
            self.motors.set((0.05, 0.05, 0.05, 0.05), dt)
            return

        if self.state == State.DISARMED:
            return

        # ---- 指令来源（摇杆值由 simulator 每帧写入 self.stick_*）
        if self.state == State.FAILSAFE:
            # 缓降：保持进入失控时的油门，然后慢慢往下收
            self.thr_cmd = clamp(self.thr_cmd - 0.15 * dt, 0.30, 1.0)
            self.tgt_roll = 0.0
            self.tgt_pitch = 0.0
            self.tgt_yaw_rate = 0.0
        else:
            self.thr_cmd = thr_in
            self.tgt_roll = clamp(self.stick_roll, -1, 1)
            self.tgt_pitch = clamp(self.stick_pitch, -1, 1)
            self.tgt_yaw_rate = clamp(self.stick_yaw, -1, 1) * 120.0

        # ---- 角度环 → 目标角速度
        if mode_manual:
            rate_r = self.tgt_roll * 200.0
            rate_p = self.tgt_pitch * 200.0
        else:
            err_r = self.tgt_roll * self.ANGLE_MAX - self.att.roll
            err_p = self.tgt_pitch * self.ANGLE_MAX - self.att.pitch
            rate_r = clamp(self.ANGLE_KP * err_r, -250, 250)
            rate_p = clamp(self.ANGLE_KP * err_p, -250, 250)

        # ---- 角速度环
        u_r = self.pid_r.update(rate_r - self.att.roll_rate, dt)
        u_p = self.pid_p.update(rate_p - self.att.pitch_rate, dt)
        u_y = self.pid_y.update(self.tgt_yaw_rate - self.att.yaw_rate, dt)

        m = mix(self.thr_cmd + 0.05, u_r, u_p, u_y)
        self.motors.set(m, dt)

    @property
    def health(self):
        h = 0x01 | 0x02 | 0x08  # IMU_OK | RADIO_OK | MOTOR_OK
        if self._link_lost * 1000 > self.LINK_LOST_MS:
            h &= ~0x02
        return h

    def telemetry_thr(self):
        return int(round(self.thr_cmd * 100))
