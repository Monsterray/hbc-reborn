"""sdk/kbdui's kbdui_app (kbdui_app.h, ku_app.c), the keyboard in an app in a
few calls, on the host (tests/host/kbdui_app_host, on controls_host's
stand-in libogc headers, kbdui's own calls stubbed): a Wii Remote's buttons,
a Classic Controller's and a GameCube controller's as kbdui's (the rest give
nothing, a Nunchuk's too); the pointer in the layouts' plane; every remote
and pad merged into a frame's input, the pointer from the first remote
pointing; the files open reads from the art folder and the user's paths, and
no keyboard without the art; the setting's word sources; the Wii Menu's
rumble pulse on the remote that moved the focus (the pointing one, or the
one whose D-pad went down this frame over one only holding it; never a
GameCube controller, nothing with the console's rumble off), on from the
next frame for 7/120 s (58 ms) and then off, no new pulse until
KBDUI_APP_RUMBLE_MS (300) from the request, one at 300 ms, one per frame,
and A stopping the motor at once; and the end of a keyboard (the motor
stopped, the memo taken)."""

import os
import pathlib
import re
import shutil
import subprocess
import tempfile
import unittest

root = pathlib.Path(__file__).resolve().parents[2]
CC = os.environ.get("CC") or shutil.which("clang") or shutil.which("gcc") or shutil.which("cc")

# libogc's values (tests/host/controls_host's wpad.h and ogcsys.h) and kbdui's KBDUI_IN_*.
IN = {"A": 0x1, "B": 0x2, "PLUS": 0x4, "MINUS": 0x8, "TWO": 0x10, "UP": 0x20, "DOWN": 0x40, "LEFT": 0x80,
      "RIGHT": 0x100}
REMOTE = {0x0008: "A", 0x0004: "B", 0x1000: "PLUS", 0x0010: "MINUS", 0x0001: "TWO", 0x0800: "UP",
          0x0400: "DOWN", 0x0100: "LEFT", 0x0200: "RIGHT"}   # not 1 (0x0002) or HOME (0x0080)
CLASSIC = {0x10 << 16: "A", 0x40 << 16: "B", 0x400 << 16: "PLUS", 0x200 << 16: "PLUS", 0x1000 << 16: "MINUS",
           0x2000 << 16: "MINUS", 0x20 << 16: "TWO", 0x1 << 16: "UP", 0x4000 << 16: "DOWN",
           0x2 << 16: "LEFT", 0x8000 << 16: "RIGHT"}   # not X, ZL, ZR or HOME
GC = {0x0100: "A", 0x0200: "B", 0x0020: "PLUS", 0x0040: "MINUS", 0x0800: "TWO", 0x0008: "UP",
      0x0004: "DOWN", 0x0001: "LEFT", 0x0002: "RIGHT"}   # not X, Z or START


@unittest.skipUnless(CC, "no C compiler")
class KbduiAppTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        with tempfile.TemporaryDirectory() as tmp:
            exe = pathlib.Path(tmp, "kbdui_app.exe" if os.name == "nt" else "kbdui_app")
            subprocess.run([CC, "-O1", "-Wall", "-Wextra", "-Werror", "-D_CRT_SECURE_NO_WARNINGS",
                            "-I", str(root / "tests/host/controls_host/include"),
                            str(root / "tests/host/kbdui_app_host/test.c"), "-o", str(exe)],
                           check=True, env=dict(os.environ, TMP=tmp, TEMP=tmp, TMPDIR=tmp))
            out = subprocess.run([str(exe)], check=True, capture_output=True, text=True).stdout
        cls.lines = dict(re.findall(r"^([\w -]+?): (.*)$", out, re.M))

    def frame(self, name):
        return dict(re.findall(r"(\w+)=(\S*)", self.lines[name].split(" calls=")[0])), \
            self.lines[name].split("calls=")[1].split()

    def buttons(self, kind, bits, table):
        for bit in bits:
            with self.subTest(kind=kind, bit=hex(bit)):
                want = IN[table[bit]] if bit in table else 0
                self.assertEqual(int(self.lines[f"{kind} {bit:x}"], 16), want)

    def test_remote_buttons(self):
        bits = [1 << i for i in range(32)]
        self.buttons("remote", bits, REMOTE)
        self.buttons("nunchuk", bits, REMOTE)   # Z and C share the Classic's bits: nothing

    def test_classic_controller(self):
        self.buttons("classic", [1 << i for i in range(32)], {**REMOTE, **CLASSIC})

    def test_gamecube_buttons(self):
        self.buttons("gc", [1 << i for i in range(16)], GC)

    def test_pointer_in_the_plane(self):
        self.assertEqual(self.lines["pointer-centre"], "1 0 0")
        self.assertEqual(self.lines["pointer-corner"], "1 -304 228")
        self.assertEqual(self.lines["pointer-wide"], "1 304 -228")   # 16:9: the plane fills the picture

    def test_frame_merges_every_controller(self):
        f, calls = self.frame("merge")
        self.assertEqual(int(f["down"], 16), IN["A"] | IN["B"] | IN["PLUS"])
        self.assertEqual(int(f["held"], 16), IN["A"] | IN["B"] | IN["PLUS"] | IN["TWO"])
        # Remote 2 points three quarters across, a quarter down (vres 640 x 480).
        self.assertEqual((f["pointer"], f["x"], f["y"]), ("1", "152", "-114"))
        self.assertEqual(self.frame("no-pointer")[0]["pointer"], "0")

    def test_open_reads_the_art_folder(self):
        self.assertEqual(self.lines["open"],
                         "r=0 ui=1 files=learned=sd:/app/learned.txt memo=sd:/app/memo.bin from=sd:/old.txt "
                         "dict=sd:/wiimenu/keyboard/dict ash=sd:/wiimenu/keyboard/sofkeybd.ash "
                         "font=sd:/wiimenu/font/wbf1.brfna font2=sd:/wiimenu/font/wbf2.brfna ")

    def test_no_art_no_keyboard(self):
        """The dictionaries and the user's files load all the same; start and frame refuse."""
        self.assertEqual(self.lines["open-no-art"],
                         "r=-1 ui=0 files=learned=- memo=- from=- dict=usb:/art/keyboard/dict "
                         "ash=usb:/art/keyboard/sofkeybd.ash font=usb:/art/font/wbf1.brfna ")
        self.assertEqual(self.lines["start-no-art"], "r=-1 up=0")

    def test_setting(self):
        self.assertEqual(self.lines["setting"], "limit=115 dicts=1 memo=1 learned=1")   # the stub's preset 15

    def test_rumble_goes_to_the_mover(self):
        self.assertEqual(self.frame("pointer-focus")[1], ["W1:1"])
        self.assertEqual(self.frame("dpad-focus")[1], ["W2:1"])
        self.assertEqual(self.frame("gc-dpad-focus")[1], [])
        self.assertEqual(self.frame("rumble-off")[1], [])
        self.assertEqual(self.frame("no-focus")[1], [])

    def test_dpad_press_beats_a_resting_thumb(self):
        """The remote whose D-pad went down this frame rumbles, not one whose D-pad is only held."""
        self.assertEqual(self.frame("dpad-down-wins")[1], ["W2:1"])
        self.assertEqual(self.frame("dpad-held")[1], ["W0:1"])

    def test_pulse_is_the_menus(self):
        """On from the frame after the request until 7/120 s (58 ms), off; no pulse until 300 ms from it."""
        self.assertEqual(self.frame("pulse-request")[1], [])
        self.assertEqual(self.frame("pulse-start")[1], ["W1:1"])
        self.assertEqual(self.frame("pulse-on")[1], ["W1:1"])
        self.assertEqual(self.frame("pulse-off")[1], ["W1:1", "W1:0"])
        self.assertEqual(self.frame("pulse-resting")[1], ["W1:1", "W1:0"])
        self.assertEqual(self.frame("pulse-again")[1], ["W1:1", "W1:0", "W1:1"])
        self.assertEqual(self.frame("pulse-one-per-frame")[1], ["W1:1"])

    def test_a_stops_the_pulse(self):
        self.assertEqual(self.frame("a-pulse")[1], ["W1:1"])
        self.assertEqual(self.frame("a-stops")[1], ["W1:1", "W1:0"])
        self.assertEqual(self.frame("a-stays-off")[1], ["W1:1", "W1:0"])
        self.assertEqual(self.frame("a-early-request")[1], [])
        self.assertEqual(self.frame("a-early")[1], [])

    def test_end_of_a_keyboard(self):
        f, calls = self.frame("gone")
        self.assertEqual((f["up"], calls), ("0", ["W1:1", "W1:0"]))
        self.assertEqual(self.lines["gone-memo"], "7")
        self.assertEqual(self.frame("never-started")[0]["up"], "0")


if __name__ == "__main__":
    unittest.main()
