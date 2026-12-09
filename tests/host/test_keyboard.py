"""Build channel/channelapp/source/keyboard.c on the host against a fake USB
(tests/host/keyboard_host) and run its checks: a rollover report keeps the keys
held and is not replayed, a keyboard whose open failed is tried again, a
device that is not a keyboard is opened once, an unplugged device's ID is
forgotten, a read IOS never gave back after shutdown is reported, and a
shutdown during a device's set-up leaves no slot filled and no handle open.
The USB worker thread (kbd_worker) runs on a host thread."""

import pathlib
import subprocess
import sys
import unittest

root = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(root / "tests" / "lib"))
import hostcc  # noqa: E402

HOST = root / "tests/host/keyboard_host"


@hostcc.requires_cc
class KeyboardTest(unittest.TestCase):
    def test_keyboard(self):
        exe = hostcc.build("keyboard_test", ["-O2", "-Wall", "-Werror", "-D_CRT_SECURE_NO_WARNINGS",
                                             "-I", HOST / "include", "-I", root / "tests/host/keymap_host/include",
                                             HOST / "test.c"])
        out = subprocess.run([str(exe)], capture_output=True, text=True)
        lines = out.stdout.splitlines()
        self.assertTrue(lines, out.stderr)
        for line in lines:
            with self.subTest(check=line.split(":")[0]):
                self.assertTrue(line.startswith("ok "), line)
        self.assertEqual(out.returncode, 0, out.stdout)


if __name__ == "__main__":
    unittest.main()
