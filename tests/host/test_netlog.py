"""The network log header (sdk/hbc_netlog) on a PC, against stub libogc
headers and a scripted fake network (tests/host/netlog_host): the block's
check, fill and validity, sends in 1024-byte pieces with partial sends looped, no-room and
out-of-memory results waited out, a 2 s stall or a hard error ending the log
(the rest dropped, the error kept), the agent's mute switch, a connect that
is in progress, refused or never answered, the drain at close, and init
again after the stream broke or closed (no recursion, one exit handler,
the old error cleared).

The fake clock moves only when the code waits, so the 2 s and 1.5 s limits
are checked without waiting. Real sockets, IOS's own blocking and the
low-memory block are for tests/dolphin and tests/wii."""

import os
import pathlib
import shutil
import subprocess
import tempfile
import unittest

root = pathlib.Path(__file__).resolve().parents[2]
CC = os.environ.get("CC") or shutil.which("clang") or shutil.which("gcc") or shutil.which("cc")
host = root / "tests/host/netlog_host"

CASES = ["check", "valid_fill", "no_block", "chunks", "partial", "retry", "stall", "hard_error", "connect",
         "connect_timeout", "connect_refused", "close", "close_linger", "reinit_after_break",
         "reinit_after_close"]
AGENT_CASES = ["mute", "chunks"]   # built with the agent's hbc_agent_log_muted


@unittest.skipUnless(CC, "no C compiler")
class NetlogTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.tmp = tempfile.TemporaryDirectory()
        tmp = cls.tmp.name
        cls.exe = {}
        for name, extra in (("plain", []), ("agent", ["-DNETLOG_TEST_AGENT"])):
            exe = pathlib.Path(tmp, f"netlog_{name}" + (".exe" if os.name == "nt" else ""))
            subprocess.run([CC, "-std=c99", "-O1", "-Wall", "-Wextra", "-Werror",
                            "-D_CRT_SECURE_NO_WARNINGS", *extra, "-I", str(host / "include"),
                            "-I", str(root / "sdk/hbc_netlog"), str(host / "test.c"), "-o", str(exe)],
                           check=True, env=dict(os.environ, TMP=tmp, TEMP=tmp, TMPDIR=tmp))
            cls.exe[name] = exe

    @classmethod
    def tearDownClass(cls):
        cls.tmp.cleanup()

    def run_case(self, build, case):
        r = subprocess.run([str(self.exe[build]), case], capture_output=True, text=True, timeout=30)
        self.assertEqual((r.returncode, r.stdout.strip()), (0, "ok"),
                         f"{build} {case}: {r.stdout.strip()} {r.stderr.strip()}")

    def test_cases(self):
        for case in CASES:
            with self.subTest(case=case):
                self.run_case("plain", case)

    def test_with_agent(self):
        for case in AGENT_CASES:
            with self.subTest(case=case):
                self.run_case("agent", case)


if __name__ == "__main__":
    unittest.main()
