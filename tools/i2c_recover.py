# -*- coding: utf-8 -*-
"""I2C 总线恢复：SDA 被从机拽住不放时的标准救法。

原理：如果从机卡在"读某个字节"的中间状态，它会一直把 SDA 拉低等时钟。
主机只要手动打 9 个 SCL 时钟（让从机把剩下的位吐完），再产生一个 STOP，
从机就会释放 SDA，总线恢复空闲。

本脚本把 PB8(SCL)/PB9(SDA) 临时当普通 GPIO 用，做完后恢复成 AF4 开漏。

用法：
    python tools\\i2c_recover.py
"""
import sys
import time

from pyocd.core.helpers import ConnectHelper

GPIOB = 0x40020400
MODER = GPIOB + 0x00
OTYPER = GPIOB + 0x04
PUPDR = GPIOB + 0x0C
IDR = GPIOB + 0x10
BSRR = GPIOB + 0x18

I2C1 = 0x40005400
CR1 = I2C1 + 0x00
CR2 = I2C1 + 0x04
SR1 = I2C1 + 0x14
SR2 = I2C1 + 0x18
CCR = I2C1 + 0x1C
TRISE = I2C1 + 0x20

SCL = 8
SDA = 9


def main():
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

        def bit8(v):
            return (v >> 8) & 1

        def bit9(v):
            return (v >> 9) & 1

        old_moder = rd(MODER)
        old_otyper = rd(OTYPER)
        old_pupdr = rd(PUPDR)

        # 1) 关掉 I2C 外设，让引脚回到可控状态
        wr(CR1, 0)

        # 2) PB8/PB9 → 普通 GPIO 开漏 + 上拉
        moder = old_moder
        moder &= ~((3 << (SCL * 2)) | (3 << (SDA * 2)))
        moder |= (1 << (SCL * 2)) | (1 << (SDA * 2))          # 输出
        wr(MODER, moder)
        wr(OTYPER, old_otyper | (1 << SCL) | (1 << SDA))       # 开漏
        wr(PUPDR, (old_pupdr & ~((3 << (SCL * 2)) | (3 << (SDA * 2))))
                  | (1 << (SCL * 2)) | (1 << (SDA * 2)))       # 上拉
        time.sleep(0.01)

        print('开始前: SCL=%d SDA=%d' % (bit8(rd(IDR)), bit9(rd(IDR))))

        # 3) 打 9 个时钟。SCL 低 -> 高 -> 低
        for i in range(9):
            wr(BSRR, 1 << (SCL + 16))            # SCL = 0
            time.sleep(0.002)
            wr(BSRR, 1 << SCL)                   # SCL = 1（开漏释放，靠上拉）
            time.sleep(0.002)
            if bit9(rd(IDR)):
                print('  第 %d 个时钟后 SDA 已释放' % (i + 1))
                break

        # 4) 产生 STOP：SCL 高时，SDA 由低变高
        wr(BSRR, 1 << (SCL + 16))                # SCL = 0
        time.sleep(0.002)
        wr(BSRR, 1 << (SDA + 16))                # SDA = 0
        time.sleep(0.002)
        wr(BSRR, 1 << SCL)                       # SCL = 1
        time.sleep(0.002)
        wr(BSRR, 1 << SDA)                       # SDA = 1  → STOP
        time.sleep(0.002)

        print('结束后: SCL=%d SDA=%d' % (bit8(rd(IDR)), bit9(rd(IDR))))

        # 5) 恢复 AF 开漏 + 上拉，软件复位 I2C 外设后重新初始化
        wr(OTYPER, old_otyper)
        wr(MODER, old_moder)
        wr(PUPDR, old_pupdr)
        wr(CR1, 0x00008001)                  # SWRST | PE
        wr(CR1, 0x00000000)                  # 清 SWRST
        wr(CR2, 48)
        wr(CCR, 240)
        wr(TRISE, 49)
        wr(CR1, 0x0401)                      # PE + ACK
        time.sleep(0.01)

        sr2 = rd(SR2)
        print('恢复后: SR2=0x%08X (BUSY=%d)  IDR bit8=%d bit9=%d'
              % (sr2, (sr2 >> 1) & 1, bit8(rd(IDR)), bit9(rd(IDR))))
        return 0


if __name__ == '__main__':
    sys.exit(main())
