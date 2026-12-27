"""The patient network start (sdk/netjoin) on a PC, against a scripted IOS and
libogc and a fake clock (tests/host/netjoin_host): an address after 24 s, none
in 60 s, a link that drops and comes back, every IOS call that never answers
(told after 30 s, 60 for WiiConnect24's start-up; no call
made after it, freed by a late answer), a stop at
any moment, someone else's net_init(), the last start's handle (closed, but
not after an IOS reload), each step's errors, and netjoin_lost(). No call of
netjoin_status() takes over 6 ms. What a second start-up does in the real IOS
is for tests/wii/wii_netprobe.py."""

import pathlib
import sys
import unittest

root = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(root / "tests" / "lib"))
import hostcc  # noqa: E402

CASES = ["address_after", "no_address", "link_drop", "silent", "stop", "other", "again", "lost", "errors"]


@hostcc.requires_cc
class NetjoinTest(unittest.TestCase):
    def test_cases(self):
        exe = hostcc.build("netjoin", ["-std=c99", "-O1", "-Wall", "-Wextra", "-Werror", "-D_CRT_SECURE_NO_WARNINGS",
                                       "-I", root / "tests/host/netlog_host/include",
                                       "-I", root / "tests/host/ogc_common", "-I", root / "sdk/netjoin",
                                       root / "tests/host/netjoin_host/test.c"])
        r = hostcc.run(self, [exe], ok=False, capture_output=True, text=True, timeout=30)
        self.assertEqual((r.returncode, r.stdout.splitlines()), (0, [f"ok {c}" for c in CASES]), r.stderr)


if __name__ == "__main__":
    unittest.main()
