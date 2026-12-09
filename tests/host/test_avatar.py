"""HBC's avatar (channel/channelapp/source/avatar.c) on the PC, through
tests/host/avatar_host: avatar.c itself with a fake clock, a body built by
hand (the Mii Channel's animation names, lengths and loop flags) and effects
that print their names, frame by frame as HBC's loop calls avatar_frame:

- each animation plays at the Mii Channel's rate for the Mii's height
  (Walk 1.45 x mii_anim_speed, Run 2.2 x: a Mii by itself), the rest at 1;
- each cue's effect comes once, in the frame that passes it, at that rate,
  and none again when Run is begun over (mii_anim_cues_from);
- the face is the one mii_anim_face gives (talking, eyes shut, blinking);
- the effects: zzz while napping, stopped after; talk's balloon at once and
  then every 100 to 200 frames; a poof for another Mii; only the head's on
  the playground's icon;
- an animation playing when the avatar's clock starts over (every hour)
  plays on.

What only a screen shows (how it looks at these rates) is in docs/review.md's
open items."""

import os
import pathlib
import subprocess
import sys
import tempfile
import unittest

root = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(root / "tests" / "lib"))
import testenv  # noqa: E402,F401  tools/ and every test layer on sys.path
import test_cdblog  # noqa: E402

CC = test_cdblog.CC
MII = root / "sdk/mii"
HOST = root / "tests/host/avatar_host"

# sdk/mii's cue table (tests/host/test_miidraw.py's test_anim_cues): the
# frames each animation starts an effect at. Run's steps are HBC's run smoke.
CUES = {"bodyRun": [(15 + 20 * k, "Nc_run_smoke01") for k in range(10)],
        "bodySlap_00": [(29, "Nc_slapsmoke01"), (58, "Nc_slapsmoke01"), (79, "Nc_slapsmoke02")],
        "bodyGetDown": [(5, "Nc_slapsmoke01")],
        "bodySlip_00": [(27, "Nc_bodyslip01")],
        "bodysnart_01": [(13, "Nc_sneeze01")]}
EXPR_NORMAL, EXPR_SMILE, EXPR_BLINK, EXPR_OPEN_MOUTH = 0, 1, 5, 6
FACE_BLINKING, FACE_TALKING, FACE_EYES_SHUT = 2, 3, 4


def speed(height):
    """The channel's speed for a height (mii_anim_speed)."""
    return 0.6 / (0.5 + 0.77 * height / 128)


def segments(out):
    """The "seg" lines with the "fx" lines before each: [(name, shown, from,
    to, [(pose frame, effect, on the head)], [stopped])]."""
    segs, fx, stops = [], [], []
    for line in out.splitlines():
        w = line.split()
        if w[0] == "fx":
            fx.append((float(w[3]), w[4], w[-1] == "head"))
        elif w[0] == "stop":
            stops.append(w[2])
        elif w[0] == "seg":
            segs.append((w[1], w[2], float(w[3]), float(w[4]), fx, stops))
            fx, stops = [], []
    return segs


@unittest.skipUnless(CC, "no C compiler")
class AvatarTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.tmp = tempfile.TemporaryDirectory()
        cls.exe = pathlib.Path(cls.tmp.name, "avatar_host.exe" if os.name == "nt" else "avatar_host")
        subprocess.run([CC, "-std=gnu99", "-O1", "-Wall", "-Wextra", "-Werror", "-D_CRT_SECURE_NO_WARNINGS",
                        "-D_USE_MATH_DEFINES", "-DMII_NO_OGC", "-I", str(HOST / "include"), "-I", str(MII),
                        str(HOST / "main.c"), str(MII / "mii.c"), str(MII / "miidraw.c"), str(MII / "miibody.c"),
                        str(MII / "miifx.c"), "-o", str(cls.exe)] + ([] if os.name == "nt" else ["-lm"]),
                       check=True, env=dict(os.environ, TMP=cls.tmp.name, TEMP=cls.tmp.name))

    @classmethod
    def tearDownClass(cls):
        cls.tmp.cleanup()

    def run_host(self, *args):
        r = subprocess.run([str(self.exe), *map(str, args)], capture_output=True, text=True, timeout=60)
        self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
        return r.stdout

    def test_rates(self):
        # The frames each animation moves a frame (60 a second) over a
        # second, at two heights: Walk 1.45 and Run 2.2 times the height's
        # speed (2.2: slow_run, a Mii by itself; 4.0 is for crowds), the
        # Mii's own Wait, Greeting and Talk at 1.
        for height in (64, 127):
            out = self.run_host("rates", height)
            got = {w[1]: (w[2], float(w[3])) for w in map(str.split, out.splitlines()) if w[0] == "rate"}
            s = speed(height)
            want = {"own": 1, "bodyWait": 1, "bodyWalk": 1.45 * s, "bodyRun": 2.2 * s, "bodyGreeting": 1,
                    "bodyTalk": 1}
            self.assertEqual(set(got), set(want), out)
            for name, rate in want.items():
                self.assertEqual(got[name][0], "bodyWait" if name == "own" else name, out)
                self.assertAlmostEqual(got[name][1], rate, 3, (height, name, out))

    def check_cues(self, seg, rate):
        # Each cue from the segment's first frame to its last, once, in the
        # frame that passed it (up to a frame's step of the animation past it).
        name, shown, start, end, fx = seg[:5]
        self.assertEqual(shown, name)
        want = [c for c in CUES.get(name, []) if start <= c[0] < end]
        got = [(f, e) for f, e, head in fx]
        self.assertEqual([e for f, e in got], [e for c, e in want], seg)
        step = rate * 17 / 1000 * 60   # the longest frame, 17 ms
        for (f, e), (c, _) in zip(got, want):
            self.assertTrue(-0.01 < f - c <= step + 0.01, (name, f, c, seg))

    def test_cues(self):
        # Run at height 64 (2.2 x 0.678 frames a frame) for 90 frames: its
        # steps at 15, 35, ... 115. Begun over at frame 132: from 0 again,
        # 15, 35, 55, with none of the lap before; begun over at 28, in its
        # first lap: 15 and 35 once more and nothing at once (2026-12-08
        # audit F1: 59eac4e's lap back, 28 - 40, wrapped onto 35, a stray
        # run smoke as it began). The one-shots at 1: each slap's smoke,
        # the getting down's, the slip's, the sneeze's (on the head).
        segs = segments(self.run_host("cues", 64))
        self.assertEqual([s[0] for s in segs], ["bodyRun"] * 4 + ["bodySlap_00", "bodyGetDown", "bodySlip_00",
                                                                  "bodysnart_01", "bodyCatnap_00", "bodyWalk",
                                                                  "bodyTalk", "bodyRun"])
        run = 2.2 * speed(64)
        for seg in segs:
            if seg[0] in CUES:
                self.check_cues(seg, run if seg[0] == "bodyRun" else 1)
        self.assertEqual([s[2] for s in segs[:4]], [0, 0, 0, 0])   # begun over each time
        self.assertGreater(segs[0][3], 110)
        self.assertTrue(15 < segs[2][3] < 35, segs[2])
        self.assertEqual([len(s[4]) for s in segs[:4]], [6, 3, 1, 2])
        self.assertTrue(segs[7][4][0][2], "the sneeze is on the head")
        # zzz with the nap, on the head, and stopped as Walk starts; talk's
        # balloon at once, then every 100 to 200 of its frames.
        nap, walk, talk = segs[8], segs[9], segs[10]
        self.assertEqual(nap[4], [(0.0, "Nc_zzz01", True)])
        self.assertEqual(walk[5], ["Nc_zzz01"])
        self.assertEqual(walk[4], [])
        frames = [f for f, e, head in talk[4]]
        self.assertTrue(all(e == "Nc_talk01" and head for f, e, head in talk[4]), talk)
        self.assertEqual(frames[0], 0)
        self.assertGreaterEqual(len(frames), 3, talk)
        for a, b in zip(frames, frames[1:]):
            self.assertTrue(100 < b - a <= 201.1, talk)

    def test_face(self):
        # The face's mode while each animation shows is mii_anim_face's:
        # talking (the mouth opens) for Talk, eyes shut asleep and
        # sneezing (every frame Blink), blinking for the rest (Normal,
        # HBC's smiles, a blink now and then; never the open mouth).
        out = self.run_host("face")
        got = {w[1]: (int(w[2]), list(map(int, w[3:]))) for w in map(str.split, out.splitlines()) if w[0] == "face"}
        for name in ("bodyWait", "bodySlap_00", "bodyWalk"):
            modes, n = got[name]
            self.assertEqual(modes, 1 << FACE_BLINKING, (name, out))
            self.assertEqual(n[EXPR_OPEN_MOUTH], 0, (name, out))
            self.assertEqual(sum(n), n[EXPR_NORMAL] + n[EXPR_SMILE] + n[EXPR_BLINK], (name, out))
        modes, n = got["bodyTalk"]
        self.assertEqual(modes, 1 << FACE_TALKING, out)
        self.assertGreater(n[EXPR_OPEN_MOUTH], 20, out)
        self.assertGreater(n[EXPR_NORMAL] + n[EXPR_SMILE], 20, out)
        for name in ("bodyCatnap_00", "bodysnart_01"):
            modes, n = got[name]
            self.assertEqual(modes, 1 << FACE_EYES_SHUT, (name, out))
            self.assertEqual(sum(n), n[EXPR_BLINK], (name, out))
            self.assertGreater(n[EXPR_BLINK], 30, (name, out))

    def test_hour(self):
        # Every hour the avatar's clock starts over. Before 1.16.7 an
        # animation the PC (or the playground: carried, landing) asked for
        # kept its start on the old clock: after the restart it was before
        # its start, and it stood at frame 0 until the next ask.
        out = self.run_host("hour")
        line = [w for w in map(str.split, out.splitlines()) if w[0] == "hour:"][0]
        self.assertEqual(line[3], "bodyRun", out)
        self.assertLess(float(line[2].rstrip(",")), 1, out)   # the clock started over
        self.assertAlmostEqual(float(line[4]), 2.2 * speed(64), 3, out)
        self.assertAlmostEqual(float(line[6]), 2.2 * speed(64), 3, out)

    def test_poof(self):
        # Another Mii chosen in the picker: the next frame shows it, in the
        # Mii Channel's dust (its two slap smokes and the slip's, at its
        # feet); the first Mii at start comes without.
        out = self.run_host("poof")
        lines = out.splitlines()
        shown = [ln.split()[1] for ln in lines if ln.startswith("shown ")]
        self.assertEqual(shown, ["8000000100000000", "8000000200000000"], out)
        fx = [ln.split() for ln in lines if ln.startswith("fx ")]
        self.assertEqual([w[4] for w in fx], ["Nc_slapsmoke01", "Nc_slapsmoke02", "Nc_bodyslip01"], out)
        self.assertEqual(len({w[1] for w in fx}), 1, out)   # together
        self.assertTrue(all(len(w) == 5 for w in fx), out)  # not on the head
        # In the frame that loads it (the loader runs at once here).
        self.assertEqual(lines.index("Avatar: Two (slot 1)") + 1, lines.index(" ".join(fx[0])), out)
        self.assertEqual(fx[0][1], "32", out)   # 31 frames, avatar_choose, the next frame

    def test_icon(self):
        # The playground's icon (the head alone): the effects on the head
        # (the sneeze, zzz, talk's balloon), none on the ground (no slap
        # smoke, no run smoke).
        segs = segments(self.run_host("icon"))
        got = {s[0]: [(e, head) for f, e, head in s[4]] for s in segs}
        self.assertEqual(got, {"bodysnart_01": [("Nc_sneeze01", True)], "bodySlap_00": [], "bodyRun": [],
                               "bodyCatnap_00": [("Nc_zzz01", True)], "bodyTalk": [("Nc_talk01", True)]})


if __name__ == "__main__":
    unittest.main()
