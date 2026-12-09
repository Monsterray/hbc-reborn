"""Host checks of the replug tests' own logic (tests/lib/replug_checks.py,
tests/wii/wii_replug.py): what counts as a device being gone or present, and
that the attended Wii test runs only as a bench job and never on a
production Wii."""

import os
import pathlib
import subprocess
import sys
import unittest
from unittest import mock

root = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(root / "tests" / "lib"))
import testenv  # noqa: E402,F401  tools/ and every test layer on sys.path
import replug_checks as rc  # noqa: E402
import wii_replug  # noqa: E402


class StateTests(unittest.TestCase):
    def test_active_device_is_present(self):
        st = {"device": "sd", "inserted": ["sd"], "unmountable": {}}
        self.assertTrue(rc.is_present(st, "sd"))
        self.assertFalse(rc.is_gone(st, "sd"))

    def test_extra_device_is_present_when_listed(self):
        st = {"device": "sd", "inserted": ["sd", "usb"]}
        self.assertTrue(rc.is_present(st, "usb"))

    def test_removed_device_is_gone(self):
        st = {"device": None, "inserted": [], "unmountable": {}}
        self.assertTrue(rc.is_gone(st, "sd"))
        self.assertTrue(rc.is_gone(st, "usb"))

    def test_stale_extra_is_not_gone(self):
        # what an unplugged file-request mount used to keep saying
        st = {"device": "sd", "inserted": ["sd", "usb"]}
        self.assertFalse(rc.is_gone(st, "usb"))

    def test_unmountable_drive_is_not_gone(self):
        st = {"device": "sd", "inserted": ["sd"], "unmountable": {"usb": "NTFS volume"}}
        self.assertFalse(rc.is_gone(st, "usb"))

    def test_missing_keys(self):
        self.assertTrue(rc.is_gone({}, "sd"))
        self.assertFalse(rc.is_present({}, "sd"))


OUTSIDE = "refusing: this attended test runs only as a bench job (wiibench.py add --wii devwii ...)"


class WiiTestGuard(unittest.TestCase):
    def main(self, ip, job):
        """wii_replug.main() with only these bench variables set; reaching
        the Wii fails the test instead of asking it anything."""
        env = {k: v for k, v in os.environ.items()
               if k not in ("WII_BENCH_IP", "WII_BENCH_JOB", "HBC_WII")}
        if ip:
            env["WII_BENCH_IP"] = ip
        if job:
            env["WII_BENCH_JOB"] = "test"
        with mock.patch.dict(os.environ, env, clear=True), \
                mock.patch.object(wii_replug.hbc, "status", side_effect=AssertionError("asked the Wii")), \
                self.assertRaises(SystemExit) as refused:
            wii_replug.main()
        return refused.exception.code

    def test_the_script_refuses_on_its_own(self):
        env = {k: v for k, v in os.environ.items()
               if k not in ("WII_BENCH_IP", "WII_BENCH_JOB", "HBC_WII")}
        res = subprocess.run([sys.executable, str(root / "tests/wii/wii_replug.py")], env=env,
                             capture_output=True, text=True, timeout=30)
        self.assertEqual((res.returncode, res.stdout, res.stderr), (1, "", OUTSIDE + "\n"))

    def test_refuses_outside_the_bench(self):
        for ip in (None, "192.0.2.1"):
            self.assertEqual(self.main(ip, job=False), OUTSIDE, ip)

    def test_refuses_production_wiis(self):
        self.assertTrue(wii_replug.PRODUCTION)
        for ip in sorted(wii_replug.PRODUCTION):
            self.assertEqual(self.main(ip, job=True),
                             f"refusing: {ip} is a production Wii; this test pulls its drives")


if __name__ == "__main__":
    unittest.main()
