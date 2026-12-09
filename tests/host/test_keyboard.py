"""Build channel/channelapp/source/keyboard.c on the host against a fake USB
(tests/host/keyboard_host) and run its checks: a rollover report keeps the keys
held and is not replayed, a keyboard whose open failed is tried again, a
device that is not a keyboard is opened once, an unplugged device's ID is
forgotten, a read IOS never gave back after shutdown is reported, and a
shutdown during a device's set-up leaves no slot filled and no handle open.
The USB worker thread (kbd_worker) runs on a host thread."""

import pathlib
import sys
import unittest

root = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(root / "tests" / "lib"))
import hostcc  # noqa: E402

HOST = root / "tests/host/keyboard_host"
# Every check test.c makes, in its order: a check that stops being run fails here too.
CHECKS = ["open", "press", "rollover_keeps_keys", "rollover_rearms", "rollover_no_replay", "retry_failed_open",
          "non_keyboard_once", "stale_id_dropped", "worker_ends", "pending_after_shutdown", "none_pending",
          "shutdown_after_open", "shutdown_after_descriptors", "shutdown_after_setprotocol"]


@hostcc.requires_cc
class KeyboardTest(unittest.TestCase):
    def test_keyboard(self):
        exe = hostcc.build("keyboard_test", ["-O2", "-Wall", "-Werror", "-D_CRT_SECURE_NO_WARNINGS",
                                             "-I", HOST / "include", "-I", root / "tests/host/keymap_host/include",
                                             "-I", root / "tests/host/ogc_common",
                                             HOST / "test.c"])
        out = hostcc.run(self, [exe], ok=False, text=True)
        self.assertEqual(out.stdout.splitlines(), [f"ok {name}" for name in CHECKS], out.stderr)
        self.assertEqual(out.returncode, 0, out.stdout)


if __name__ == "__main__":
    unittest.main()
