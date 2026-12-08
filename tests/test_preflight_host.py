import os
import unittest

import host_util


class PreflightHostTest(unittest.TestCase):
    """编译并运行 tests/host/test_preflight.c。"""

    def test_preflight_vectors(self):
        cc = host_util.find_cc()
        if not cc:
            self.skipTest("no host C compiler (set HOST_CC or install gcc)")

        sources = [
            os.path.join(host_util.DRONE_APP, "preflight_core.c"),
            os.path.join(host_util.HOST_TESTS, "test_preflight.c"),
        ]
        text = host_util.build_and_run(cc, sources, "test_preflight")
        self.assertIn("PASS", text)


if __name__ == "__main__":
    unittest.main()
