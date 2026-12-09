#!/usr/bin/env python3
"""tests/lib/wii_checks.py: ensure_hbc skips the send for the running build,
send_app survives a send that times out, production Wiis are refused."""

import os
import pathlib
import sys
import unittest
from unittest import mock

root = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(root / "tests" / "lib"))
import testenv  # noqa: E402,F401
import hbc  # noqa: E402
import wii_checks  # noqa: E402

TAG = "1.2.3+4.gabcdef0"


class EnsureHbc(unittest.TestCase):
    def test_running_build_is_not_sent(self):
        with mock.patch.object(hbc, "version", return_value=TAG), \
             mock.patch.object(hbc, "send") as send:
            self.assertEqual(wii_checks.ensure_hbc("w", expected=TAG, say=lambda *_: None), "reused")
            send.assert_not_called()

    def test_fresh_dirty_and_other_builds_are_sent(self):
        for expected, running, fresh in ((TAG, TAG, True), (TAG + ".dirty", TAG + ".dirty", False),
                                         (TAG, "1.2.3+3.g1111111", False), (TAG, "1.0 agent", False)):
            with mock.patch.object(hbc, "version", return_value=running), \
                 mock.patch.object(hbc, "send") as send, \
                 mock.patch.object(hbc, "relaunch_wait") as wait, \
                 mock.patch.object(wii_checks.shutil, "copy"):
                self.assertEqual(wii_checks.ensure_hbc("w", expected=expected, fresh=fresh,
                                                       say=lambda *_: None), "sent")
                send.assert_called_once()
                wait.assert_called_once_with("w", expected)

    def test_no_answer_is_sent(self):
        with mock.patch.object(hbc, "version", side_effect=OSError("down")), \
             mock.patch.object(hbc, "send") as send, \
             mock.patch.object(hbc, "relaunch_wait"), \
             mock.patch.object(wii_checks.shutil, "copy"):
            self.assertEqual(wii_checks.ensure_hbc("w", expected=TAG, say=lambda *_: None), "sent")
            send.assert_called_once()


class SendApp(unittest.TestCase):
    def run_send(self, send_effects, version):
        with mock.patch.object(hbc, "send", side_effect=send_effects) as send, \
             mock.patch.object(hbc, "version", **version), \
             mock.patch.object(wii_checks.time, "sleep"):
            wii_checks.send_app("w", "x.dol", [], say=lambda *_: None)
            return send.call_count

    def test_timeout_then_silence_means_loaded(self):
        self.assertEqual(self.run_send([TimeoutError()], {"side_effect": OSError("down")}), 1)

    def test_timeout_then_agent_means_loaded(self):
        self.assertEqual(self.run_send([TimeoutError()], {"return_value": "1.2.3 agent"}), 1)

    def test_timeout_with_hbc_still_up_sends_again(self):
        self.assertEqual(self.run_send([TimeoutError(), None], {"return_value": TAG}), 2)

    def test_gives_up_after_the_retries(self):
        with self.assertRaises(TimeoutError):
            self.run_send([TimeoutError()] * 3, {"return_value": TAG})


def bench_env(**env):
    """os.environ with only these of WII_BENCH_WII and WII_PROTECTED set."""
    clean = {k: v for k, v in os.environ.items() if k not in ("WII_BENCH_WII", "WII_PROTECTED")}
    return mock.patch.dict(os.environ, {**clean, **env}, clear=True)


class Production(unittest.TestCase):
    def test_each_rule_refuses_with_the_reason(self):
        # One rule per case; each exits with its own console in the message, before any send.
        for rule, env, wii in (("queue name prod", {"WII_BENCH_WII": "prod"}, "10.0.0.1"),
                               ("prod's address", {}, "192.168.8.200"),
                               ("protected name", {"WII_BENCH_WII": "LRWii", "WII_PROTECTED": "x, lrwii"}, "10.0.0.2"),
                               ("protected address", {"WII_PROTECTED": "10.0.0.9"}, "10.0.0.9")):
            with self.subTest(rule), bench_env(**env):
                with self.assertRaises(SystemExit) as cm:
                    wii_checks.refuse_production(wii)
                self.assertEqual(cm.exception.code, f"refusing {wii}: a production Wii (it writes the Wii's NAND or SD card)")
        with bench_env(WII_BENCH_WII="prod"), self.assertRaises(SystemExit) as cm:
            wii_checks.refuse_production("w", why="it pulls the USB drive")
        self.assertEqual(cm.exception.code, "refusing w: a production Wii (it pulls the USB drive)")

    def test_bench_wii_passes(self):
        # lrwii is a dev-group bench Wii here; tests/wii/wii_replug.py keeps its own, stricter list.
        for name, ip in (("devwii", "192.168.8.213"), ("lrwii", "192.168.8.243"), ("", "10.0.0.9")):
            with self.subTest(name), bench_env(WII_BENCH_WII=name, WII_PROTECTED=" , 10.0.0.8"):
                self.assertIsNone(wii_checks.refuse_production(ip))


if __name__ == "__main__":
    unittest.main()
