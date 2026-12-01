"""电池电压上报帧（UART TYPE=0x03）的协议自检。

    python -m unittest discover -s tests -v

不接硬件，验证：
  - 6 字节 payload 的打包/解包
  - UART 帧分帧、CRC 错误处理、丢字节后重新同步
  - nRF51 10 位 ADC -> 电池 mV 的换算与固件一致
"""

import os
import sys
import unittest

_ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
if _ROOT not in sys.path:
    sys.path.insert(0, _ROOT)

from tools.proto import (
    BATT_F_CRIT,
    BATT_F_LOW,
    BATT_F_VALID,
    BattFrame,
    UART_TYPE_BATT,
    UartParser,
    batt_mv_from_adc,
    uart_pack,
)


class BattProtocolTest(unittest.TestCase):
    def test_payload_roundtrip(self):
        f = BattFrame(mv=3980, adc_raw=565, pct=78,
                      flags=BATT_F_VALID | BATT_F_LOW)
        back = BattFrame.unpack(f.pack())
        self.assertEqual(back.mv, 3980)
        self.assertEqual(back.adc_raw, 565)
        self.assertEqual(back.pct, 78)
        self.assertEqual(back.flags, BATT_F_VALID | BATT_F_LOW)

    def test_uart_frame(self):
        raw = uart_pack(UART_TYPE_BATT,
                        BattFrame(mv=4200, adc_raw=597, pct=100,
                                  flags=BATT_F_VALID).pack())
        self.assertEqual(len(raw), 11)          # 2 帧头 + 2 头 + 6 + 1 CRC
        got = UartParser().feed(raw)
        self.assertEqual(len(got), 1)
        ftype, payload = got[0]
        self.assertEqual(ftype, UART_TYPE_BATT)
        self.assertEqual(BattFrame.unpack(payload).mv, 4200)

    def test_resync_after_garbage(self):
        raw = uart_pack(UART_TYPE_BATT,
                        BattFrame(mv=3700, adc_raw=526, pct=50,
                                  flags=BATT_F_VALID).pack())
        p = UartParser()
        got = p.feed(b"\x11\x22\xAA\x00garbage" + raw)
        self.assertEqual(len(got), 1)
        self.assertEqual(BattFrame.unpack(got[0][1]).mv, 3700)

    def test_crc_error_rejected(self):
        raw = bytearray(uart_pack(UART_TYPE_BATT,
                                  BattFrame(mv=3600, adc_raw=512, pct=40).pack()))
        raw[-1] ^= 0xFF
        p = UartParser()
        self.assertEqual(p.feed(bytes(raw)), [])
        self.assertGreaterEqual(p.bad, 1)

    def test_adc_conversion(self):
        self.assertEqual(batt_mv_from_adc(0), 0)
        self.assertEqual(batt_mv_from_adc(1023), 7200)
        # 4.2V 电池 -> 分压 2.1V -> 约 597 LSB
        self.assertAlmostEqual(batt_mv_from_adc(597), 4202, delta=8)
        # 3.5V 电池 -> 分压 1.75V -> 约 497 LSB
        self.assertAlmostEqual(batt_mv_from_adc(497), 3496, delta=8)

    def test_flag_values_match_firmware(self):
        self.assertEqual(BATT_F_VALID, 0x01)
        self.assertEqual(BATT_F_LOW, 0x02)
        self.assertEqual(BATT_F_CRIT, 0x04)


if __name__ == "__main__":
    unittest.main()
