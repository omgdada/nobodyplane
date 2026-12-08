import os
import sys
import tempfile
import unittest

sys.path.insert(0, os.path.join(os.path.dirname(__file__), "..", "tools"))

import replay_core  # noqa: E402


HEADER = ("t,roll,pitch,yawrate,gyro_r,gyro_p,pid_r,pid_p,pid_y,"
          "m1,m2,m3,m4,flags\n")


def write_csv(path, rows):
    with open(path, "w", newline="", encoding="utf-8") as f:
        f.write(HEADER)
        for r in rows:
            f.write(",".join(str(v) for v in r) + "\n")


class TestReplayCore(unittest.TestCase):
    def test_load_and_seek(self):
        rows = [
            (0.000, 1, -2, 3, 4, 5, 6, 7, 8, 10, 20, 30, 40, 1),
            (0.004, 2, -3, 4, 5, 6, 7, 8, 9, 11, 21, 31, 41, 1),
            (0.008, 3, -4, 5, 6, 7, 8, 9, 10, 12, 22, 32, 42, 1),
        ]
        with tempfile.TemporaryDirectory() as d:
            p = os.path.join(d, "bb.csv")
            write_csv(p, rows)
            data = replay_core.load_blackbox(p)
        self.assertEqual(len(data), 3)
        self.assertAlmostEqual(replay_core.duration(data), 0.008, places=9)

        row, idx = replay_core.frame_at(data, 0.005)
        self.assertEqual(idx, 1)
        self.assertEqual(row["roll"], 2)

        row, idx = replay_core.frame_at(data, 0.100)
        self.assertEqual(idx, 2)
        self.assertEqual(row["roll"], 3)

    def test_to_d1_fields(self):
        row = {"t": 0.0, "roll": 5, "pitch": -6, "yawrate": 7,
               "gyro_r": 8, "gyro_p": 9, "pid_r": 10, "pid_p": 11,
               "pid_y": 12, "m1": 100, "m2": 200, "m3": 300, "m4": 400,
               "flags": 0x09}
        line = replay_core.to_d1(row, 42)
        self.assertTrue(line.startswith("$D1,"))
        parts = line.strip()[4:].split(",")
        self.assertEqual(len(parts), 16)
        # thr, state, roll, pitch, gx, gy, gz, pid_r, pid_p, pid_y, m1..m4, batt, loops
        self.assertEqual(parts[0], "0")       # thr unknown
        self.assertEqual(parts[1], "1")       # ARMED
        self.assertEqual(parts[2], "5")
        self.assertEqual(parts[7], "10")
        self.assertEqual(parts[10], "100")
        self.assertEqual(parts[14], "0")      # batt unknown
        self.assertEqual(parts[15], "42")

    def test_bad_columns(self):
        with tempfile.TemporaryDirectory() as d:
            p = os.path.join(d, "bad.csv")
            with open(p, "w", encoding="utf-8") as f:
                f.write("t,roll\n0,1\n")
            with self.assertRaises(ValueError):
                replay_core.load_blackbox(p)

    def test_empty_file(self):
        with tempfile.TemporaryDirectory() as d:
            p = os.path.join(d, "empty.csv")
            with open(p, "w", encoding="utf-8") as f:
                f.write(HEADER)
            with self.assertRaises(ValueError):
                replay_core.load_blackbox(p)


if __name__ == "__main__":
    unittest.main()
