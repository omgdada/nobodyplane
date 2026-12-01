# -*- coding: utf-8 -*-
"""俯仰角（pitch）实时测试：按屏幕提示掰动机体，看角度是否跟着变。

背景：这块板的 MPU9250 加速度 Y 轴坏了（恒为 2.0g），而固件的 pitch 公式
里用了 ay，导致"加速度模长检查"通不过 → 加速度永远不被采信 → 角度全靠陀螺积分。
但俯仰角其实只用 ax/az 就能算：pitch = atan2(-ax, az)。
本脚本同时打印：
    固件算的 pitch（现在不可信）
    ax/az 直接算的 pitch（如果这个跟着走，说明可以改用这个公式救回来）

用法：
    python tools\\imu_pitch.py            # 默认 20 秒
    python tools\\imu_pitch.py 24
"""
import math
import struct
import sys
import time

from pyocd.core.helpers import ConnectHelper

ADDR_S_IMU = 0x20000810


def f32(u):
    return struct.unpack('<f', struct.pack('<I', u & 0xFFFFFFFF))[0]


def main():
    secs = float(sys.argv[1]) if len(sys.argv) > 1 else 20.0

    session = ConnectHelper.session_with_chosen_probe(
        target_override='stm32f411ce', blocking=False, return_first=True,
        options={'auto_unlock': True})
    if session is None:
        print('找不到探针')
        return 1

    cue = [(0, '静置（先不要动）'), (4, '把机头慢慢下压约 30 度'),
           (8, '把机头慢慢上抬约 30 度'), (12, '回平'),
           (15, '再静止')]

    with session:
        t = session.board.target
        t.resume()
        print('%-6s %-8s %-8s %-7s %-7s %-7s %s'
              % ('t(s)', 'pitch', 'pitchXZ', 'ax', 'az', 'gy', '提示'))
        t0 = time.time()
        ci = 0
        while True:
            el = time.time() - t0
            if el >= secs:
                break
            while ci + 1 < len(cue) and el >= cue[ci + 1][0]:
                ci += 1

            raw = t.read_memory_block8(ADDR_S_IMU, 40)
            v = [f32(int.from_bytes(raw[i * 4:i * 4 + 4], 'little')) for i in range(10)]
            pitch, ax, az, gy = v[1], v[5], v[7], v[3]
            # 只用 ax/az 的俯仰角（假设绕 Y 轴倾斜，重力落在 X-Z 平面）
            pitch_xz = math.degrees(math.atan2(-ax, az)) if az != 0 else 0.0

            print('%-6.1f %-8.1f %-8.1f %-7.3f %-7.3f %-7.1f %s'
                  % (el, pitch, pitch_xz, ax, az, gy, cue[ci][1]))
            time.sleep(0.25)
        return 0


if __name__ == '__main__':
    sys.exit(main())
