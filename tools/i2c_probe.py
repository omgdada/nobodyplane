# -*- coding: utf-8 -*-
"""直接操纵 I2C1 寄存器做单次探测 / 全地址扫描。

为什么需要它：固件里的扫描是开机时一次性跑的，速度/地址都写死了。
这个脚本可以在**不改固件**的前提下，用任意低速、任意地址重试，
并把 SR1 的 SB / ADDR / AF 读出来，判断是"没发出去"还是"发了但 NACK"。

用法：
    python tools\\i2c_probe.py                     # 100kHz，试 0x68/0x69
    python tools\\i2c_probe.py --ccr 3000          # 8kHz 慢速重试
    python tools\\i2c_probe.py --addr 0x0C         # 指定地址
    python tools\\i2c_probe.py --scan --ccr 3000   # **8kHz 下扫 0x08~0x77**
"""
import sys
import time

from pyocd.core.helpers import ConnectHelper

I2C1 = 0x40005400
CR1 = I2C1 + 0x00
CR2 = I2C1 + 0x04
DR = I2C1 + 0x10
SR1 = I2C1 + 0x14
SR2 = I2C1 + 0x18
CCR = I2C1 + 0x1C
TRISE = I2C1 + 0x20

BIT_PE = 1 << 0
BIT_START = 1 << 8
BIT_STOP = 1 << 9
BIT_ACK = 1 << 10

SR1_SB = 1 << 0
SR1_ADDR = 1 << 1
SR1_AF = 1 << 10


def probe(t, a7, polls=60):
    """返回 'ACK' / 'NACK' / 'NO-SB' / 'BUSY'"""
    rd = lambda a: int.from_bytes(t.read_memory_block8(a, 4), 'little')
    wr = lambda a, v: t.write_memory_block8(a, (v & 0xFFFFFFFF).to_bytes(4, 'little'))

    if rd(SR2) & 0x02:                       # BUSY
        return 'BUSY'

    wr(CR1, rd(CR1) | BIT_START)
    sb = False
    for _ in range(polls):
        if rd(SR1) & SR1_SB:
            sb = True
            break
    if not sb:
        return 'NO-SB'

    wr(DR, (a7 << 1) & 0xFF)

    res = 'NONE'
    for _ in range(polls):
        sr1 = rd(SR1)
        if sr1 & SR1_ADDR:
            res = 'ACK'
            break
        if sr1 & SR1_AF:
            res = 'NACK'
            break

    if res == 'ACK':
        rd(SR2)                              # 清 ADDR
    else:
        wr(SR1, ~SR1_AF & 0xFFFFFFFF)        # 清 AF
    wr(CR1, rd(CR1) | BIT_STOP)
    time.sleep(0.002)
    return res


def main():
    ccr, trise = 240, 49
    addrs = [0x68, 0x69]
    scan = False
    reads = []
    polls = 60
    args = sys.argv[1:]
    i = 0
    while i < len(args):
        a = args[i]
        if a == '--ccr':
            ccr = int(args[i + 1]); i += 2
        elif a == '--trise':
            trise = int(args[i + 1]); i += 2
        elif a == '--addr':
            addrs = [int(args[i + 1], 0)]; i += 2
        elif a == '--polls':
            polls = int(args[i + 1]); i += 2
        elif a == '--read':
            spec = args[i + 1]; i += 2
            d, r, n = [int(x, 0) for x in spec.split(':')]
            reads.append((d, r, n))
        elif a == '--scan':
            scan = True; i += 1
        else:
            i += 1

    session = ConnectHelper.session_with_chosen_probe(
        target_override='stm32f411ce', blocking=False, return_first=True,
        options={'auto_unlock': True})
    if session is None:
        print('找不到探针')
        return 1

    with session:
        t = session.board.target
        t.resume()
        rd = lambda a: int.from_bytes(t.read_memory_block8(a, 4), 'little')
        wr = lambda a, v: t.write_memory_block8(a, (v & 0xFFFFFFFF).to_bytes(4, 'little'))

        old_cr2, old_ccr, old_trise = rd(CR2), rd(CCR), rd(TRISE)
        wr(CR2, 48)
        wr(CCR, ccr)
        wr(TRISE, trise)
        wr(CR1, rd(CR1) | BIT_PE | BIT_ACK)
        time.sleep(0.01)

        print('=== I2C1 探测  CCR=%d (约 %.1f kHz) ===' % (ccr, 48000.0 / (2.0 * ccr)))

        if scan:
            addrs = list(range(0x08, 0x78))

        found = []
        for a7 in addrs:
            r = probe(t, a7, polls)
            if r == 'ACK':
                found.append(a7)
                print('  0x%02X: **ACK**  <-- 有器件！' % a7)
            elif not scan:
                print('  0x%02X: %s' % (a7, r))
            if scan and (a7 % 0x10 == 0x0F):
                print('  ... 扫到 0x%02X' % a7)

        wr(CCR, old_ccr)
        wr(TRISE, old_trise)
        wr(CR2, old_cr2)

        print()
        if found:
            print('找到 %d 个器件：%s' % (len(found), ', '.join('0x%02X' % x for x in found)))
        else:
            print('全部 NACK —— 总线上没有任何从机')
        return 0


if __name__ == '__main__':
    sys.exit(main())
