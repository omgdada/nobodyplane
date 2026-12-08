import os
import unittest

import host_util


class PidMixerHostTest(unittest.TestCase):
    """编译并运行 tests/host/test_pid_mixer.c。"""

    def test_pid_and_mixer_vectors(self):
        cc = host_util.find_cc()
        if not cc:
            self.skipTest("no host C compiler (set HOST_CC or install gcc)")

        sources = [
            os.path.join(host_util.DRONE_APP, "pid_core.c"),
            os.path.join(host_util.DRONE_APP, "mix_core.c"),
            os.path.join(host_util.HOST_TESTS, "test_pid_mixer.c"),
        ]
        text = host_util.build_and_run(cc, sources, "test_pid_mixer")
        self.assertIn("PASS", text)


if __name__ == "__main__":
    unittest.main()
