"""Build tests/host/overlay_preview/preview.c with the host compiler and check that the
overlay's scripted walk through every menu reaches each page and closes."""

import os
import pathlib
import re
import subprocess
import sys
import tempfile
import unittest

root = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(root / "tests" / "lib"))
import hostcc  # noqa: E402


@hostcc.requires_cc
class OverlayUITest(unittest.TestCase):
    def test_scripted_walk(self):
        agent = root / "sdk/hbc_agent"
        exe = hostcc.build("preview", ["-O1", "-Wall", "-Wextra", "-Werror", "-D_CRT_SECURE_NO_WARNINGS",
                                       "-I", agent, root / "tests/host/overlay_preview/preview.c",
                                       agent / "ov_ui.c", agent / "ov_draw.c", *([] if os.name == "nt" else ["-lm"])])
        with tempfile.TemporaryDirectory() as tmp:
            out = subprocess.run([str(exe), tmp], check=True, capture_output=True,
                                 text=True).stdout
        states = dict(re.findall(r"^(\d\d-[\w-]+): (menu .*)$", out, re.M))
        menu = lambda name: int(re.search(r"menu (\d+)", states[name])[1])
        self.assertEqual(menu("02-exit"), 2)          # Exit grew the strip
        self.assertEqual(menu("04-dev-actions"), 1)
        self.assertEqual(menu("06-dev-log"), 1)
        self.assertEqual(menu("07-wiimote"), 3)
        self.assertEqual(menu("12-settings"), 3)
        self.assertIn("act 13 0", out)                # Find on remote 1
        self.assertIn("act 16 0", out)                # Test started
        self.assertIn("act 18 0", out)                # Calibrate started
        self.assertIn("act 6 0", out)                 # Shot
        self.assertIn("toast item: 63 of 63", out)    # a 63-character toast, whole
        self.assertIn("act 31 1", out)                # Reconnect started
        self.assertIn("act 31 0", out)                # and Done
        self.assertRegex(out, r"(?m)^12c-gc-rumble: .* focus 191 ")  # GameCube rumble, the last row
        self.assertIn("act 33 1", out)                # turned on
        self.assertIn("hover 104", out)               # the pointer over WiiMote
        self.assertEqual(menu("16-pointer-press"), 3)  # A with it opened WiiMote
        self.assertIn("closed after HOME: yes", out)


if __name__ == "__main__":
    unittest.main()
