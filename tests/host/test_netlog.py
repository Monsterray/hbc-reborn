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

import pathlib
import subprocess
import sys
import unittest

root = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(root / "tests" / "lib"))
import hostcc  # noqa: E402

host = root / "tests/host/netlog_host"

CASES = ["check", "valid_fill", "no_block", "chunks", "partial", "retry", "stall", "hard_error", "connect",
         "connect_timeout", "connect_refused", "close", "close_linger", "reinit_after_break",
         "reinit_after_close"]
AGENT_CASES = ["mute", "chunks"]   # built with the agent's hbc_agent_log_muted


@hostcc.requires_cc
class NetlogTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.exe = {name: hostcc.build(f"netlog_{name}", ["-std=c99", "-O1", "-Wall", "-Wextra", "-Werror",
                                                         "-D_CRT_SECURE_NO_WARNINGS", *extra, "-I", host / "include",
                                                         "-I", root / "tests/host/ogc_common", "-I", root / "sdk/hbc_netlog", host / "test.c"])
                   for name, extra in (("plain", []), ("agent", ["-DNETLOG_TEST_AGENT"]))}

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
