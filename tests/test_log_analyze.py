import os
import sys
import unittest

sys.path.insert(0, os.path.join(os.path.dirname(__file__), "..", "tools"))

import log_analyze  # noqa: E402


class TestClassifyGate(unittest.TestCase):
    def test_small_yawrate_pp_is_stable(self):
        label, advice, sev = log_analyze.classify(
            0.5, 1.0, 0.23, pp_min=5.0)
        self.assertEqual(sev, "ok")

    def test_real_low_freq_still_flagged(self):
        label, advice, sev = log_analyze.classify(
            0.5, 6.0, 1.0, pp_min=5.0)
        self.assertEqual(sev, "low")

    def test_real_high_freq_still_flagged(self):
        label, advice, sev = log_analyze.classify(
            8.0, 3.0, 1.0, pp_min=2.0)
        self.assertEqual(sev, "high")

    def test_axis_thresholds(self):
        self.assertEqual(log_analyze.PP_MIN["roll"], 2.0)
        self.assertEqual(log_analyze.PP_MIN["pitch"], 2.0)
        self.assertEqual(log_analyze.PP_MIN["yawrate"], 5.0)


if __name__ == "__main__":
    unittest.main()
