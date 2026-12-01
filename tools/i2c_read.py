# -*- coding: utf-8 -*-
"""慢速读 I2C 从机的寄存器（用最低速率，配合 SWD 轮询也不丢字节）。

为什么单独写一个：SWD 每次读写约 1ms，而 100kHz I2C 一个字节只要 90us，
跟不上。把 I2C 降到约 6kHz 后，一个字节 1.3ms，再加上从机的时钟拉伸，
就能一个字节一个字节地读出来。

用法：
    python tools\\i2c_read.py 0x69 0x75 1        # 读 WHO_AM_I
    python tools\\i2c_read.py 0x69 0x3B 14       # 读 14 字节原始数据
    python tools\\i2c_read.py 0x69 0x1C 1        # ACCEL_CONFIG
"""
import sys
import time

from pyocd.core.helpers import ConnectHelper

I2C1 = 0x40005400
CR1, CR2, DR, SR1, SR2, CCR, TRISE = (
    I2C1 + 0x00, I2C1 + 0x04, I2C1 + 0x10, I2C1 + 0x14,
    I2C1 + 0x18, I2C1 + 0x1C, I2C1 + 0x20)

PE = 1 << 0
START = 1 << 8
STOP = 1 << 9
ACK = 1 << 10

SB = 1 << 0
ADDR = 1 << 1
BTF = 1 << 2
RXNE = 1 << 6
TXE = 1 << 7
AF = 1 << 10


def main():
    if len(sys.argv) < 4:
        print(__doc__)
        return 1
    dev = int(sys.argv[1], 0)
    reg = int(sys.argv[2], 0)
    n = int(sys.argv[3])

    session = ConnectHelper.session_with_chosen_probe(
        target_override='stm32f411ce', blocking=False, return_first=True,
        options={'auto_unlock': True})
    if session is None:
        print('找不到探针')
        return 1

    with session:
        t = session.board.target
        t.resume()

        def rd(a):
            return int.from_bytes(t.read_memory_block8(a, 4), 'little')

        def wr(a, v):
            t.write_memory_block8(a, (v & 0xFFFFFFFF).to_bytes(4, 'little'))

        def wait(regaddr, flag, setit=True, n=200):
            for _ in range(n):
                v = rd(regaddr)
                if bool(v & flag) == setit:
                    return True
            return False

        old_cr2, old_ccr, old_trise = rd(CR2), rd(CCR), rd(TRISE)

        def i2c_reset_6k():
            """软件复位 I2C 外设并按 6kHz 重新配置——让每次读都从干净状态开始。"""
            wr(CR1, 0x00008001)              # SWRST | PE
            wr(CR1, 0x00000000)              # 清 SWRST
            wr(CR2, 48)
            wr(CCR, 4000)                    # 约 6 kHz
            wr(TRISE, 63)
            wr(CR1, PE | ACK)
            time.sleep(0.005)

        i2c_reset_6k()

        if rd(SR2) & 0x02:
            print('总线 BUSY（SDA 被拽住？）——请先跑 tools\\i2c_recover.py')
            wr(CCR, old_ccr); wr(TRISE, old_trise); wr(CR2, old_cr2)
            return 2

        # 写寄存器地址
        wr(CR1, rd(CR1) | START)
        if not wait(SR1, SB):
            print('START 失败')
            return 3
        wr(DR, (dev << 1) & 0xFF)
        if not wait(SR1, ADDR):
            wr(CR1, rd(CR1) | STOP)
            print('地址 0x%02X 无应答（NACK）' % dev)
            return 4
        rd(SR1); rd(SR2)                     # 清 ADDR
        wr(DR, reg & 0xFF)
        wait(SR1, BTF)

        # 重复起始 + 读
        wr(CR1, rd(CR1) | START)
        wait(SR1, SB)
        wr(DR, ((dev << 1) | 1) & 0xFF)
        if not wait(SR1, ADDR):
            wr(CR1, rd(CR1) | STOP)
            print('读方向无应答')
            return 5
        rd(SR1); rd(SR2)

        out = []
        for i in range(n):
            last = (i == n - 1)
            c = rd(CR1)
            wr(CR1, (c & ~ACK) if last else (c | ACK))
            if not wait(SR1, RXNE):
                print('第 %d 字节超时' % i)
                break
            out.append(rd(DR) & 0xFF)
        wr(CR1, rd(CR1) | STOP)
        for _ in range(50):                 # 等 STOP 真正完成，否则总线会卡 BUSY
            if (rd(SR2) & 0x02) == 0:
                break

        wr(CCR, old_ccr)
        wr(TRISE, old_trise)
        wr(CR2, old_cr2)

        print('dev=0x%02X reg=0x%02X -> %s' % (dev, reg, ' '.join('%02X' % b for b in out)))
        if n == 1 and out:
            print('  十进制: %d' % out[0])
        return 0


if __name__ == '__main__':
    sys.exit(main())
