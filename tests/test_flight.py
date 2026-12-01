"""无头闭环测试：不接硬件也能验证状态机、混控和失控保护。

    python -m unittest discover -s tests -v
"""

import os
import sys
import unittest

_ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
if _ROOT not in sys.path:
    sys.path.insert(0, _ROOT)

from tools.proto import RCFrame, State, F_ARM, F_ESTOP, F_LAND
from sim.flight import FlightController
from sim.simulator import Physics

DT = 0.01


class Rig:
    """把飞控和物理模型按真机的顺序跑起来。"""

    def __init__(self):
        self.fc = FlightController()
        self.phy = Physics()
        self.t = 0.0
        self.seq = 0

    def step(self, thr, flags=0, link=True, roll=0, pitch=0, yaw=0):
        rc = RCFrame(seq=self.seq, thr=int(1000 + thr * 1000),
                     roll=roll, pitch=pitch, yaw=yaw, flags=flags)
        self.seq = (self.seq + 1) & 0xFF
        rc = RCFrame.unpack(rc.pack())      # 走一遍真实的编解码

        delivered = rc if link else None
        if delivered:
            self.fc.stick_roll = delivered.roll / 500.0
            self.fc.stick_pitch = delivered.pitch / 500.0
            self.fc.stick_yaw = delivered.yaw / 500.0
        self.fc.update(delivered, DT, link_ok=delivered is not None)

        self.phy.step(self.fc.motors, DT)
        gyro, acc = self.phy.imu()
        self.fc.att.update(gyro, acc, DT)
        self.t += DT

    def run(self, seconds, thr, flags=0, link=True, **kw):
        for _ in range(int(seconds / DT)):
            self.step(thr, flags, link, **kw)


class TestProto(unittest.TestCase):
    def test_crc16_reference(self):
        from tools.proto import crc16_ccitt
        self.assertEqual(crc16_ccitt(b"123456789"), 0x29B1)

    def test_roundtrip(self):
        rc = RCFrame(seq=200, thr=1750, yaw=-123, pitch=456, roll=-456,
                     flags=F_ARM | F_LAND, vbat10=39)
        back = RCFrame.unpack(rc.pack())
        self.assertEqual((back.seq, back.thr, back.yaw), (200, 1750, -123))
        self.assertEqual((back.pitch, back.roll, back.flags), (456, -456, F_ARM | F_LAND))

    def test_bad_crc_rejected(self):
        raw = bytearray(RCFrame(thr=1500).pack())
        raw[3] ^= 0xFF
        with self.assertRaises(ValueError):
            RCFrame.unpack(bytes(raw))

    def test_uart_resync(self):
        from tools.proto import UartParser, uart_pack, UART_TYPE_RC
        p = UartParser()
        stream = b"\x01\x02\xaa" + uart_pack(UART_TYPE_RC, RCFrame(thr=1200).pack())
        frames = p.feed(stream)
        self.assertEqual(len(frames), 1)
        self.assertEqual(frames[0][0], UART_TYPE_RC)


class TestArming(unittest.TestCase):
    def test_cannot_arm_with_throttle_up(self):
        rig = Rig()
        rig.run(2.0, thr=0.5, flags=F_ARM)
        self.assertEqual(rig.fc.state, State.DISARMED)

    def test_arm_requires_one_second(self):
        rig = Rig()
        rig.run(0.5, thr=0.0, flags=F_ARM)
        self.assertEqual(rig.fc.state, State.DISARMED)
        rig.run(0.7, thr=0.0, flags=F_ARM)
        self.assertEqual(rig.fc.state, State.ARMED)

    def test_arm_needs_link(self):
        rig = Rig()
        rig.run(2.0, thr=0.0, flags=F_ARM, link=False)
        self.assertEqual(rig.fc.state, State.DISARMED)


class TestFlight(unittest.TestCase):
    def armed_rig(self):
        rig = Rig()
        rig.run(1.5, thr=0.0, flags=F_ARM)
        self.assertEqual(rig.fc.state, State.ARMED)
        return rig

    def test_throttle_starts_flight_and_climbs(self):
        rig = self.armed_rig()
        rig.run(2.0, thr=0.6, flags=F_ARM)
        self.assertEqual(rig.fc.state, State.FLYING)
        self.assertGreater(rig.phy.alt, 0.2)

    def test_hover_is_roughly_stable(self):
        """悬停油門：高度不应发散，姿态不应翻。"""
        rig = self.armed_rig()
        rig.run(3.0, thr=0.40, flags=F_ARM)
        alts = []
        for _ in range(int(4.0 / DT)):
            rig.step(0.40, F_ARM)
            alts.append(rig.phy.alt)
        self.assertLess(max(alts) - min(alts), 2.0, "高度振荡过大")
        self.assertLess(abs(rig.phy.roll), 20.0)
        self.assertLess(abs(rig.phy.pitch), 20.0)

    def test_estop_stops_motors_immediately(self):
        rig = self.armed_rig()
        rig.run(1.0, thr=0.6, flags=F_ARM)
        rig.step(0.6, F_ARM | F_ESTOP)
        self.assertEqual(rig.fc.state, State.DISARMED)
        self.assertEqual(sum(rig.fc.motors.out), 0.0)

    def test_link_loss_enters_failsafe(self):
        rig = self.armed_rig()
        rig.run(1.5, thr=0.55, flags=F_ARM)
        self.assertEqual(rig.fc.state, State.FLYING)
        rig.run(0.3, thr=0.55, flags=F_ARM, link=False)
        self.assertEqual(rig.fc.state, State.FAILSAFE)

    def test_failsafe_descends_and_disarms(self):
        rig = self.armed_rig()
        rig.run(1.5, thr=0.55, flags=F_ARM)
        rig.run(8.0, thr=0.0, flags=0, link=False)
        self.assertIn(rig.fc.state, (State.DISARMED, State.FAILSAFE))
        self.assertLess(rig.phy.alt, 0.5, "失控后应该降下来")

    def test_land_command_disarms(self):
        rig = self.armed_rig()
        rig.run(1.5, thr=0.55, flags=F_ARM)
        rig.run(1.2, thr=0.0, flags=F_ARM | F_LAND)
        rig.run(3.0, thr=0.0, flags=0)
        self.assertEqual(rig.fc.state, State.DISARMED)
        self.assertEqual(sum(rig.fc.motors.out), 0.0)


class TestMixer(unittest.TestCase):
    def test_roll_only_differs_sideways(self):
        from sim.flight import mix
        m = mix(0.5, 0.1, 0.0, 0.0)
        self.assertAlmostEqual(m[0], 0.6)
        self.assertAlmostEqual(m[1], 0.4)
        self.assertAlmostEqual(m[2], 0.6)
        self.assertAlmostEqual(m[3], 0.4)

    def test_all_equal_when_sticks_centered(self):
        from sim.flight import mix
        m = mix(0.5, 0.0, 0.0, 0.0)
        self.assertEqual(len(set(round(v, 6) for v in m)), 1)


if __name__ == "__main__":
    unittest.main()
