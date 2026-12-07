"""Build HBC's controls.c on the host against stub libogc headers
(tests/host/controls_host) and check its rumble pulse: controls_rumble
starts the pointing remote's motor unless HOME > Controller settings turned
that remote's rumble off, and with Controller settings > GameCube rumble on
the motor of the GameCube controller that last pressed a button (never a
WaveBird's, never one unplugged); 0 stops both, once, and controls_deinit
stops a running one. It returns whether a motor started, which view_rumble
and the keyboard status's "rumbles" count (issue 32)."""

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
class ControlsRumbleTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        host = root / "tests/host/controls_host"
        with tempfile.TemporaryDirectory() as tmp:
            exe = pathlib.Path(tmp, "controls.exe" if os.name == "nt" else "controls")
            subprocess.run([CC, "-O1", "-Wall", "-Wextra", "-Werror", "-D_CRT_SECURE_NO_WARNINGS",
                            "-D_USE_MATH_DEFINES", "-I", str(host / "include"), str(host / "test.c"),
                            "-o", str(exe)] + ([] if os.name == "nt" else ["-lm"]),
                           check=True, env=dict(os.environ, TMP=tmp, TEMP=tmp, TMPDIR=tmp))
            out = subprocess.run([str(exe)], check=True, capture_output=True, text=True).stdout
        cls.cases = {name: (started, calls.split())
                     for name, started, calls in re.findall(r"^([\w-]+): (?:started=(\d) )?calls=(.*)$", out, re.M)}

    def case(self, name):
        started, calls = self.cases[name]
        return started == "1", calls

    def test_no_motor_no_pulse(self):
        """Nothing to rumble: no remote pointing, no GameCube pad used. No call, and no pulse counted."""
        self.assertEqual(self.case("nothing"), (False, []))

    def test_pointing_remote(self):
        self.assertEqual(self.case("remote"), (True, ["W1:1"]))
        self.assertEqual(self.case("remote-stop"), (False, ["W1:0"]))

    def test_remote_rumble_off_in_home(self):
        """Rumble, all or WiiMote > Rumble off: the agent would stop the motor, so none is started or counted."""
        self.assertEqual(self.case("remote-rumble-off"), (False, []))

    def test_gamecube_off_by_default(self):
        """GameCube rumble off (the default): a GameCube pad in use is left alone, as before the setting."""
        self.assertEqual(self.case("gc-setting-off"), (False, []))

    def test_gamecube_pad_in_use(self):
        """On: the pad that pressed a button rumbles, the stop is sent once (a hard stop), and only to it."""
        self.assertEqual(self.case("gc-never-pressed"), (False, []))
        self.assertEqual(self.case("gc"), (True, ["G2:1"]))
        self.assertEqual(self.case("gc-stop"), (False, ["G2:2"]))
        self.assertEqual(self.case("gc-stop-again"), (False, []))
        self.assertEqual(self.case("gc-last-used"), (True, ["G3:1"]))

    def test_gamecube_without_a_motor(self):
        """A WaveBird has no motor, and an unplugged pad none either: no call, no pulse counted."""
        self.assertEqual(self.case("gc-wavebird"), (False, []))
        self.assertEqual(self.case("gc-unplugged"), (False, []))

    def test_remote_and_gamecube_together(self):
        self.assertEqual(self.case("both"), (True, ["W0:1", "G2:1"]))
        self.assertEqual(self.case("both-stop"), (False, ["W0:0", "G2:2"]))

    def test_deinit_stops_the_motor(self):
        """Leaving HBC (an app, the System Menu, a shutdown) mid-pulse leaves no motor running."""
        self.assertEqual(self.case("deinit")[1], ["G2:2"])


if __name__ == "__main__":
    unittest.main()
