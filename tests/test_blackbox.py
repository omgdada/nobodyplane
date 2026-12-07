import os
import struct
import sys
import tempfile
import unittest

sys.path.insert(0, os.path.join(os.path.dirname(__file__), "..", "tools"))

import blackbox  # noqa: E402


class TestBlackboxLayout(unittest.TestCase):
    def test_record_layout(self):
        self.assertEqual(struct.calcsize(blackbox.REC_FMT), 24)
        self.assertEqual(struct.calcsize(blackbox.HDR_FMT), 82)
        self.assertEqual(blackbox.HDR_SIZE, 84)

    def test_decode_record(self):
        buf = struct.pack(
            blackbox.REC_FMT,
            123, 1, -2, 3, 4, -5, 6, -7, 8,
            10, 20, 30, 40, 0x21, 0)
        recs = blackbox.decode_records(buf, 1)
        self.assertEqual(len(recs), 1)
        r = recs[0]
        self.assertAlmostEqual(r["t"], 0.123, places=9)
        self.assertEqual(r["gyro_r"], 1)
        self.assertEqual(r["gyro_p"], -2)
        self.assertEqual(r["gyro_y"], 3)
        self.assertEqual(r["angle_r"], 4)
        self.assertEqual(r["angle_p"], -5)
        self.assertEqual(r["pid_r"], 6)
        self.assertEqual(r["pid_p"], -7)
        self.assertEqual(r["pid_y"], 8)
        self.assertEqual([r["m1"], r["m2"], r["m3"], r["m4"]],
                         [10, 20, 30, 40])
        self.assertEqual(r["flags"], 0x21)


class TestBlackboxHeader(unittest.TestCase):
    def test_decode_header(self):
        hdr = blackbox.decode_header(blackbox.make_test_header())
        self.assertEqual(hdr["magic"], 0x3142424E)
        self.assertEqual(hdr["version"], 1)
        self.assertEqual(hdr["count"], 3)
        self.assertEqual(hdr["capacity"], 2500)
        self.assertAlmostEqual(hdr["kp"], 2.0, places=6)
        self.assertAlmostEqual(hdr["kd"], 0.02, places=6)
        self.assertEqual(hdr["maxout"], 400)
        self.assertEqual(hdr["stab"], 1)
        self.assertEqual(hdr["pid_mask"], 7)

    def test_decode_header_rejects_bad_magic(self):
        hdr = bytearray(blackbox.make_test_header())
        hdr[0] ^= 0xFF
        with self.assertRaises(ValueError):
            blackbox.decode_header(bytes(hdr))

    def test_decode_header_rejects_bad_version(self):
        raw = bytearray(blackbox.make_test_header())
        struct.pack_into("<H", raw, 4, 2)
        with self.assertRaises(ValueError):
            blackbox.decode_header(bytes(raw))

    def test_decode_header_rejects_bad_rec_size(self):
        raw = bytearray(blackbox.make_test_header())
        struct.pack_into("<H", raw, 6, 32)
        with self.assertRaises(ValueError):
            blackbox.decode_header(bytes(raw))

    def test_decode_header_rejects_bad_rate(self):
        raw = bytearray(blackbox.make_test_header())
        struct.pack_into("<H", raw, 8, 500)
        with self.assertRaises(ValueError):
            blackbox.decode_header(bytes(raw))

    def test_decode_header_rejects_count_over_capacity(self):
        raw = bytearray(blackbox.make_test_header())
        struct.pack_into("<H", raw, 12, 3000)   # count > capacity
        with self.assertRaises(ValueError):
            blackbox.decode_header(bytes(raw))


class TestBlackboxSafety(unittest.TestCase):
    def test_ensure_disarmed_allows_zero(self):
        blackbox.ensure_disarmed(0)

    def test_ensure_disarmed_refuses_armed(self):
        with self.assertRaises(RuntimeError):
            blackbox.ensure_disarmed(1)


class TestBlackboxOptions(unittest.TestCase):
    def test_connect_mode_is_attach(self):
        opts = blackbox.session_options(500000)
        self.assertEqual(opts["connect_mode"], "attach")
        self.assertEqual(opts["frequency"], 500000)
        self.assertTrue(opts["auto_unlock"])


class TestBlackboxCsv(unittest.TestCase):
    def test_csv_columns(self):
        hdr = blackbox.decode_header(blackbox.make_test_header())
        recs = blackbox.decode_records(
            struct.pack(blackbox.REC_FMT,
                        123, 1, -2, 3, 4, -5, 6, -7, 8,
                        10, 20, 30, 40, 0x01, 0), 1)
        with tempfile.TemporaryDirectory() as d:
            path = os.path.join(d, "bb.csv")
            blackbox.write_csv(path, hdr, recs)
            with open(path, "r", encoding="utf-8") as f:
                lines = f.read().splitlines()
        self.assertEqual(
            lines[0],
            "t,roll,pitch,yawrate,gyro_r,gyro_p,pid_r,pid_p,pid_y,"
            "m1,m2,m3,m4,flags")
        self.assertTrue(lines[1].startswith("0.123,"))
        # log_analyze.py 依赖的列名必须存在
        cols = lines[0].split(",")
        for need in ("t", "roll", "pitch", "yawrate"):
            self.assertIn(need, cols)

    def test_csv_is_readable_by_log_analyze(self):
        import log_analyze
        hdr = blackbox.decode_header(blackbox.make_test_header())
        recs = blackbox.decode_records(
            struct.pack(blackbox.REC_FMT,
                        123, 1, -2, 3, 4, -5, 6, -7, 8,
                        10, 20, 30, 40, 0x01, 0), 1)
        with tempfile.TemporaryDirectory() as d:
            path = os.path.join(d, "bb.csv")
            blackbox.write_csv(path, hdr, recs)
            rows = log_analyze.load_csv(path)
        self.assertEqual(len(rows), 1)
        self.assertEqual(rows[0]["roll"], 4)
        self.assertEqual(rows[0]["pitch"], -5)
        self.assertEqual(rows[0]["yawrate"], 3)


if __name__ == "__main__":
    unittest.main()
