"""Build sdk/hbc_agent/way_out.c on the host and run it against a model of
the Wii's IPC registers (tests/host/way_out_host/test.c), after Dolphin's
WiiIPC: an IOS that acks every close launches HBC through ES (the stub's
title, then OHBC, then LULZ), and takes the reload stub only when ES refuses
every title at once; an ack, reply or request libogc left pending is drained
first; a launch that does not go ahead (ES does not open, no view count, no
ack) resets the Wii through STM while IOS still acks, then through HW_RESETS
with AHBPROT open (never on a vWii); an IOS that acks nothing, or acks and
answers nothing, resets through HW_RESETS; and with a reset in the last 10
minutes, or nothing working, it falls back on the stub. When a reset
libogc tried returns (hbc_leave()), only the resets: STM, then HW_RESETS,
with no closes and no /dev/es. With every request
slot held by IOS nothing more is sent. HBCS's safety.way_out.hw_reset is
true only with AHBPROT open and not on a vWii. The model checks each ES
ioctlv's vectors and STM's hot reset, keeps PPCCTRL's IY bits (a write that
changes them fails) and raises the IPC interrupt per Y and IY bit as Dolphin
does, and fails on any write to a register it does not know, and on any
0x0d8xxxxx register but HW_AHBPROT read or written with AHBPROT closed. The
C prints its number of checks, and every one must pass. What this cannot
show: how a real IOS wedges, and what a reset does on a real Wii (see
docs/devnet.md, "The way out")."""

import os
import pathlib
import re
import shutil
import subprocess
import tempfile
import unittest

root = pathlib.Path(__file__).resolve().parents[2]
CC = os.environ.get("CC") or shutil.which("clang") or shutil.which("gcc") or shutil.which("cc")


@unittest.skipUnless(CC, "no C compiler")
class WayOutTest(unittest.TestCase):
    def test_scenarios(self):
        host = root / "tests/host/way_out_host"
        with tempfile.TemporaryDirectory() as tmp:
            exe = pathlib.Path(tmp, "way_out_test.exe" if os.name == "nt" else "way_out_test")
            subprocess.run([CC, "-O1", "-Wall", "-Werror", "-Wno-unused-function",
                            "-Wno-initializer-overrides",   # WANT(): defaults, then the scenario's
                            "-D_CRT_SECURE_NO_WARNINGS", "-I", str(host / "include"),
                            str(host / "test.c"), "-o", str(exe)],
                           check=True, env=dict(os.environ, TMP=tmp, TEMP=tmp, TMPDIR=tmp))
            run = subprocess.run([str(exe)], capture_output=True, text=True, timeout=120)
        self.assertEqual(run.returncode, 0, run.stdout + run.stderr)
        total = re.search(r"^(\d+) checks: all way-out scenarios passed$", run.stdout, re.M)
        self.assertTrue(total, run.stdout)
        self.assertEqual(run.stdout.count("  PASS:"), int(total.group(1)), run.stdout)


if __name__ == "__main__":
    unittest.main()
