import os
import shutil
import subprocess
import tempfile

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


def build_and_run(cc, sources, name):
    """编译 sources + tests/host/<name>.c，运行并返回输出；失败抛 AssertionError。"""
    with tempfile.TemporaryDirectory() as tmp:
        exe = os.path.join(tmp, name + ".exe")
        cmd = [cc, "-std=c11", "-Wall", "-Wextra", "-O2",
               "-I", DRONE_APP] + list(sources) + ["-o", exe]
        build = subprocess.run(cmd, stdout=subprocess.PIPE, stderr=subprocess.PIPE)
        out = (build.stdout.decode("utf-8", "replace")
               + build.stderr.decode("utf-8", "replace"))
        if build.returncode != 0:
            raise AssertionError("compile failed:\n" + out)

        run = subprocess.run([exe], stdout=subprocess.PIPE, stderr=subprocess.PIPE)
        text = (run.stdout.decode("utf-8", "replace")
                + run.stderr.decode("utf-8", "replace"))
        if run.returncode != 0:
            raise AssertionError("C test failed:\n" + text)
        return text
