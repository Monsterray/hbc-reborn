"""Build HBC's controls.c on the host against stub libogc headers
(tests/host/controls_host) and check its rumble pulse, which goes to the
controller that moved the focus (Monty's Q30, "mover rumbles"): for the
pointer's focus the pointing remote's motor, never a GameCube pad's; for the
D-pad's the remote whose D-pad (or Classic Controller's) is down or held,
and with HOME > Controller settings > GameCube rumble on the GameCube
controller whose D-pad is (never a WaveBird's, one unplugged, one that only
pressed A or lies plugged in); a controller pressing the D-pad this frame
wins over one only holding it (issue #39). A remote whose rumble Controller settings
turned off is never started; the PC's presses rumble nothing. STOP stops
what started, once, and controls_deinit stops a running one. The pick
(controls_rumble_pick, at the focus change) says whether there is a motor,
which view_rumble and the keyboard status's "rumbles" count (issue 32); the
start (controls_rumble_start, the next frame) goes to the motors picked."""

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
        """Nothing to rumble: no remote pointing, no D-pad down. No call, and no pulse counted."""
        self.assertEqual(self.case("nothing"), (False, []))
        self.assertEqual(self.case("nothing-dpad"), (False, []))

    def test_pointing_remote(self):
        self.assertEqual(self.case("remote"), (True, ["W1:1"]))
        self.assertEqual(self.case("remote-stop"), (False, ["W1:0"]))

    def test_remote_rumble_off_in_home(self):
        """Rumble, all or WiiMote > Rumble off: the agent would stop the motor, so none is started or counted, for
        the pointer's focus and the D-pad's."""
        self.assertEqual(self.case("remote-rumble-off"), (False, []))
        self.assertEqual(self.case("dpad-remote-rumble-off"), (False, []))

    def test_pointer_focus_never_rumbles_a_gamecube_pad(self):
        """The pointer moved the focus: only its remote, though GameCube rumble is on and a pad's D-pad is down."""
        self.assertEqual(self.case("pointer-not-gc"), (True, ["W0:1"]))

    def test_dpad_remote(self):
        """The D-pad moved the focus: the remote whose D-pad is down, pointing or not, and a Classic Controller's
        D-pad the remote it is plugged into; a remote that pressed only A moved nothing."""
        self.assertEqual(self.case("dpad-remote"), (True, ["W2:1"]))
        self.assertEqual(self.case("dpad-remote-stop"), (False, ["W2:0"]))
        self.assertEqual(self.case("dpad-pointing-remote"), (True, ["W0:1"]))
        self.assertEqual(self.case("dpad-classic"), (True, ["W3:1"]))
        self.assertEqual(self.case("dpad-remote-a"), (False, []))

    def test_gamecube_off_by_default(self):
        """GameCube rumble off (the default): a GameCube pad's D-pad moves the focus with no pulse."""
        self.assertEqual(self.case("gc-setting-off"), (False, []))

    def test_gamecube_pad_that_moved_the_focus(self):
        """On: the pad whose D-pad is down rumbles, the stop is sent once (a hard stop), and only to it; once the
        D-pad is let go no pad is the mover, and a pad that pressed A or only lies plugged in never buzzes."""
        self.assertEqual(self.case("gc"), (True, ["G2:1"]))
        self.assertEqual(self.case("gc-stop"), (False, ["G2:2"]))
        self.assertEqual(self.case("gc-stop-again"), (False, []))
        self.assertEqual(self.case("gc-let-go"), (False, []))
        self.assertEqual(self.case("gc-a-only"), (False, []))
        self.assertEqual(self.case("gc-mover-only"), (True, ["G3:1"]))

    def test_gamecube_without_a_motor(self):
        """A WaveBird has no motor, and an unplugged pad none either: no call, no pulse counted."""
        self.assertEqual(self.case("gc-wavebird"), (False, []))
        self.assertEqual(self.case("gc-unplugged"), (False, []))

    def test_remote_and_gamecube_together(self):
        """Both D-pads down in one frame: both moved it."""
        self.assertEqual(self.case("both"), (True, ["W0:1", "G2:1"]))
        self.assertEqual(self.case("both-stop"), (False, ["W0:0", "G2:2"]))

    def test_press_before_hold(self):
        """A thumb resting on one controller's D-pad while another presses it (issue #39): only the one that pressed
        rumbles, remote or GameCube pad; with no press that frame, those holding it (a repeat) do."""
        self.assertEqual(self.case("held-remote-pressed-remote"), (True, ["W2:1"]))
        self.assertEqual(self.case("held-remote-pressed-gc"), (True, ["G2:1"]))
        self.assertEqual(self.case("held-gc-pressed-remote"), (True, ["W1:1"]))
        self.assertEqual(self.case("held-gc-pressed-gc"), (True, ["G3:1"]))
        self.assertEqual(self.case("held-only"), (True, ["W1:1", "G2:1"]))

    def test_pc_press_rumbles_nothing(self):
        """A press from the PC (hbc.py buttons) moves no controller: nothing in the user's hands rumbles."""
        self.assertEqual(self.case("pc-press"), (False, []))

    def test_pick_now_start_next_frame(self):
        """view_rumble picks the motors at the focus change and view_plot starts them the next frame, as the Wii
        Menu's controller code does: the pick calls nothing and says there is a motor, and the start goes to the
        controllers picked though their D-pads were let go in between. The PC's press picks none and starts none."""
        self.assertEqual(self.case("pick"), (True, []))
        self.assertEqual(self.case("pick-start"), (True, ["W1:1", "G2:1"]))
        self.assertEqual(self.case("pick-pc-press"), (False, []))
        self.assertEqual(self.case("pick-pc-press-start"), (False, []))

    def test_deinit_stops_the_motor(self):
        """Leaving HBC (an app, the System Menu, a shutdown) mid-pulse leaves no motor running."""
        self.assertEqual(self.case("deinit")[1], ["G2:2"])


if __name__ == "__main__":
    unittest.main()
