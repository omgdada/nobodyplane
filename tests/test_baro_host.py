# -*- coding: utf-8 -*-
"""把 C 代码的主机端单元测试接进 unittest 统一入口。

为什么这么做：项目原来的 21 个用例只覆盖 Python 原型，C 固件没有任何
"不接硬件就能跑"的验证。BMP280 的补偿公式是纯数学，正好可以在 PC 上
用真实 C 代码验证——测的就是将来烧进飞机的那一份，而不是它的影子实现。

有一台装了 gcc 的机器就跑；没有就 skip（不阻塞别人）。
"""

import os
import shutil
import subprocess
import tempfile
import unittest

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
DRONE_APP = os.path.join(ROOT, "firmware", "drone", "App")
HOST_TESTS = os.path.join(ROOT, "tests", "host")

# 本机已知的 MinGW（PATH 里没有时兜底）
KNOWN_CC = [
    r"D:\BaiduNetdiskDownload\MinGW\bin\gcc.exe",
]


def find_cc():
    """找一个可用的主机 C 编译器，找不到返回 None。"""
    env = os.environ.get("HOST_CC")
    if env and os.path.exists(env):
        return env
    for name in ("gcc", "cc", "clang"):
        found = shutil.which(name)
        if found:
            return found
    for path in KNOWN_CC:
        if os.path.exists(path):
            return path
    return None


class BaroCalcHostTest(unittest.TestCase):
    """编译并运行 tests/host/test_baro.c。"""

    def test_bmp280_compensation_vectors(self):
        cc = find_cc()
        if not cc:
            self.skipTest("no host C compiler (set HOST_CC or install gcc)")

        src = os.path.join(DRONE_APP, "baro_calc.c")
        if not os.path.exists(src):
            self.fail("missing %s" % src)

        with tempfile.TemporaryDirectory() as tmp:
            exe = os.path.join(tmp, "test_baro.exe")
            cmd = [
                cc, "-std=c11", "-Wall", "-Wextra", "-O2",
                "-I", DRONE_APP,
                src,
                os.path.join(HOST_TESTS, "test_baro.c"),
                "-o", exe,
            ]
            build = subprocess.run(cmd, stdout=subprocess.PIPE, stderr=subprocess.PIPE)
            out = build.stdout.decode("utf-8", "replace") + build.stderr.decode("utf-8", "replace")
            self.assertEqual(build.returncode, 0, "compile failed:\n" + out)

            run = subprocess.run([exe], stdout=subprocess.PIPE, stderr=subprocess.PIPE)
            text = run.stdout.decode("utf-8", "replace") + run.stderr.decode("utf-8", "replace")
            self.assertEqual(run.returncode, 0, "C test failed:\n" + text)
            self.assertIn("PASS", text)


if __name__ == "__main__":
    unittest.main()
