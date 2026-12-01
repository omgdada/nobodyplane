# -*- coding: utf-8 -*-
"""监视四路电机输出（g_motor_out），抓"某一路上电就抖一下"这种情况。

用法：
    python tools\\motor_watch.py             # 采样 10 秒
    python tools\\motor_watch.py 20 0.02     # 20 秒，每 20ms 一次

它会打印每路的 最大值/非零次数，用来判断：
    固件到底有没有给那一路下指令（全是 0 → 问题在硬件/干扰）
"""
import sys
import time

from pyocd.core.helpers import ConnectHelper

ADDR_MOTOR_OUT = 0x200008f4
ADDR_TEST_MOTOR = 0x20000948
ADDR_TEST_DUTY = 0x20000944
ADDR_STATE = 0x20000934
ADDR_RC_FRAMES = 0x2000087c


def main():
    secs = float(sys.argv[1]) if len(sys.argv) > 1 else 10.0
    step = float(sys.argv[2]) if len(sys.argv) > 2 else 0.02

    session = ConnectHelper.session_with_chosen_probe(
        target_override='stm32f411ce', blocking=False, return_first=True,
        options={'auto_unlock': True})
    if session is None:
        print('找不到探针')
        return 1

    with session:
        t = session.board.target
        t.resume()

        def rd32(a):
            return int.from_bytes(t.read_memory_block8(a, 4), 'little')

        mx = [0, 0, 0, 0]
        nz = [0, 0, 0, 0]
        samples = 0
        t0 = time.time()
        while (time.time() - t0) < secs:
            raw = t.read_memory_block8(ADDR_MOTOR_OUT, 16)
            for i in range(4):
                v = int.from_bytes(raw[i * 4:i * 4 + 4], 'little')
                if v > mx[i]:
                    mx[i] = v
                if v != 0:
                    nz[i] += 1
            samples += 1
            time.sleep(step)

        print('采样 %d 次 / %.1f 秒' % (samples, secs))
        print('state=%d  test_motor=%d test_duty=%d  rc_frames=%d'
              % (rd32(ADDR_STATE), rd32(ADDR_TEST_MOTOR),
                 rd32(ADDR_TEST_DUTY), rd32(ADDR_RC_FRAMES)))
        print('%-6s %-10s %s' % ('电机', '最大值', '非零次数'))
        for i in range(4):
            print('M%-5d %-10d %d' % (i + 1, mx[i], nz[i]))
        return 0


if __name__ == '__main__':
    sys.exit(main())
