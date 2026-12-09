"""Build HBC's start-up call log (channel/channelapp/source/bootlog.c) on the
host and run tests/host/bootlog_host/test.c against it: a poll repeated before
the first frame takes one row with a repeat count, the calls kept from before
the first frame leave room for later ones, a thread id reused by a new thread
names each call by the thread that made it, and the status JSON ends whole.
What this cannot show: the IPC interrupt racing a thread on a real Wii."""

import pathlib
import subprocess
import sys
import unittest

root = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(root / "tests" / "lib"))
import hostcc  # noqa: E402

DEVNET_H = """#include <gctypes.h>
u32 devnet_boot_ms(void);
void devnet_boot_mark(const char *mark);
void hlog(const char *fmt, ...);
"""


@hostcc.requires_cc
class BootlogTest(unittest.TestCase):
    def test_scenarios(self):
        host = root / "tests/host/bootlog_host"
        source = root / "channel/channelapp/source"
        # bootlog.c beside a stand-in devnet.h, and an empty ../config.h
        tmp = hostcc.sources("bootlog", {"src/bootlog.c": (source / "bootlog.c").read_bytes(),
                                         "src/bootlog.h": (source / "bootlog.h").read_bytes(),
                                         "src/devnet.h": DEVNET_H, "config.h": ""})
        src = tmp / "src"
        exe = hostcc.build("bootlog_test", ["-O1", "-Wall", "-Werror", "-D_CRT_SECURE_NO_WARNINGS",
                                            "-I", host / "include", "-I", root / "tests/host/ogc_common", "-I", src, src / "bootlog.c", host / "test.c"])
        run = subprocess.run([str(exe)], capture_output=True, text=True, timeout=60)
        self.assertEqual(run.returncode, 0, run.stdout + run.stderr)
        self.assertEqual(run.stdout.count("  PASS:"), 10, run.stdout)
        self.assertIn("all bootlog checks passed", run.stdout)


if __name__ == "__main__":
    unittest.main()
