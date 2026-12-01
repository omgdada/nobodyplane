# -*- coding: utf-8 -*-
"""连续采样 IMU 输出，用来做"倾斜响应测试"。

用法：
    python tools\\imu_watch.py            # 采样 12 秒，每 0.4 秒一次
    python tools\\imu_watch.py 20 0.3     # 20 秒，每 0.3 秒

判读：
    静止时 roll/pitch 应接近 0，加速度模长应接近 1.00 g
    把机体往前压 → pitch 变正（或按你们的符号约定），左右压 → roll 变
    某个轴卡在 ±2.000 g 不动 → 该轴饱和/损坏
"""
import struct
import sys
import time

from pyocd.core.helpers import ConnectHelper


def f32(u):
    return struct.unpack('<f', struct.pack('<I', u & 0xFFFFFFFF))[0]


def main():
    secs = float(sys.argv[1]) if len(sys.argv) > 1 else 12.0
    step = float(sys.argv[2]) if len(sys.argv) > 2 else 0.4

    session = ConnectHelper.session_with_chosen_probe(
        target_override='stm32f411ce', blocking=False, return_first=True,
        options={'auto_unlock': True})
    if session is None:
        print('找不到探针')
        return 1

    with session:
        t = session.board.target
        t.resume()

        # 这些地址由 tools/fc.py 从 elf 查；这里写死是为了脚本独立运行，
        # 换固件后请用 nm 重新确认（scripts 会打印提示）。
        ADDR_S_IMU = 0x20000810          # struct Imu
        ADDR_OK = 0x20000800             # g_imu_fail

        print('%6s  %8s %8s   %s  %s   %s'
              % ('t(s)', 'roll', 'pitch', 'ax', 'ay', 'az'))
        t0 = time.time()
        while (time.time() - t0) < secs:
            raw = (bytes(t.read_memory_block8(ADDR_S_IMU, 16))
                   + bytes(t.read_memory_block8(ADDR_S_IMU + 16, 16))
                   + bytes(t.read_memory_block8(ADDR_S_IMU + 32, 8)))
            v = [f32(int.from_bytes(raw[i * 4:i * 4 + 4], 'little')) for i in range(10)]
            roll, pitch = v[0], v[1]
            ax, ay, az = v[5], v[6], v[7]
            mag = (ax * ax + ay * ay + az * az) ** 0.5
            print('%6.1f  %8.2f %8.2f   %6.2f %6.2f %6.2f    |a|=%.2fg'
                  % (time.time() - t0, roll, pitch, ax, ay, az, mag))
            time.sleep(step)
        return 0


if __name__ == '__main__':
    sys.exit(main())
