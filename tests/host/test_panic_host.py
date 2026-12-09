"""Build tests/host/panic_host/test.c on the host: the crash screen's plain logic
(channel/channelapp/source/panic_core.h: where a stack walk may read, the
backtrace, the cause text, the crash block `hbc.py crash` reads) and the
stub's IPC wait (channel/channelapp/stub/ipc_wait.h: a limit, late replies
taken). What this cannot show: the screen itself and a real IOS (docs/history/1.15.md,
1.15.0)."""

import pathlib
import subprocess
import sys
import unittest

root = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(root / "tests" / "lib"))
import hostcc  # noqa: E402


@hostcc.requires_cc
class PanicHostTest(unittest.TestCase):
    def test_logic(self):
        exe = hostcc.build("panic_test", ["-O1", "-Wall", "-Werror", "-Wno-unused-function",
                                          "-D_CRT_SECURE_NO_WARNINGS", "-I", root / "tests/host/way_out_host/include",
                                          "-I", root / "tests/host/ogc_common",
                                          root / "tests/host/panic_host/test.c"])
        run = subprocess.run([str(exe)], capture_output=True, text=True, timeout=60)
        self.assertEqual(run.returncode, 0, run.stdout + run.stderr)
        self.assertIn("all panic scenarios passed", run.stdout)


if __name__ == "__main__":
    unittest.main()
