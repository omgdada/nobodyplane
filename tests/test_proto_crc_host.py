import os
import unittest

import host_util


class ProtoCrcHostTest(unittest.TestCase):
    """编译并运行 tests/host/test_proto_crc.c。"""

    def test_crc_vectors(self):
        cc = host_util.find_cc()
        if not cc:
            self.skipTest("no host C compiler (set HOST_CC or install gcc)")

        sources = [
            os.path.join(host_util.DRONE_APP, "proto_crc.c"),
            os.path.join(host_util.HOST_TESTS, "test_proto_crc.c"),
        ]
        text = host_util.build_and_run(cc, sources, "test_proto_crc")
        self.assertIn("PASS", text)


if __name__ == "__main__":
    unittest.main()
