"""HBC's sprites (channel/channelapp/source/gfx.c) on the PC, through
tests/host/gfx_host: gfx.c itself against the recording GX
(tests/host/miigx_host) draws a badged app tile's sprites in the order
widgets.c queues them (the button, the Updated light, the pill, its text, a
gradient), then a GFXE_DRAW entity that leaves GX as sdk/mii's effects do,
and a sprite after it.

Each sprite that writes depth must drop its clear texels first: an alpha
test that passes only alpha above 0, with the Z test after texturing
(GX_SetZCompLoc false), or a picture's clear corners write its depth and
hide what is queued after it further back. That was the grey square around
the Updated pill up to HBC 1.16.9: queued after the pill, the Updated light
failed the depth test in the pill's clear corners, so the button showed
there without it (seen on the bench Wii, 2026-12-09)."""

import os
import pathlib
import subprocess
import sys
import unittest

root = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(root / "tests" / "lib"))
import testenv  # noqa: E402,F401  tools/ and every test layer on sys.path
import hostcc  # noqa: E402

HOST = root / "tests/host/gfx_host"
REC = root / "tests/host/miigx_host"
SRC = root / "channel/channelapp/source"
GX_GREATER, GX_ALWAYS, GX_AOP_AND = 4, 7, 0
SPRITES = ["button", "light", "pill", "glyph", "gradient", "after"]


@hostcc.requires_cc
class GfxDepthTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        exe = hostcc.build("gfx_host", [
            "-std=gnu99", "-O1", "-Wall", "-Wextra", "-Werror",
            "-D_CRT_SECURE_NO_WARNINGS", "-D_CRT_NONSTDC_NO_DEPRECATE", "-D_USE_MATH_DEFINES",
            "-I", HOST / "include", "-I", REC / "include", "-I", root / "tests/host/ogc_common", "-I", REC,
            "-I", SRC, SRC / "gfx.c", REC / "gxrec.c", HOST / "main.c",
            *([] if os.name == "nt" else ["-lm"])])
        r = subprocess.run([str(exe)], capture_output=True, text=True, timeout=60)
        cls.out = r.stdout + r.stderr
        cls.code = r.returncode
        cls.draws = {}
        for line in r.stdout.splitlines():
            w = line.split()
            if w[0] == "draw":
                f = dict(kv.split("=") for kv in w[2:])
                cls.draws[w[1]] = {k: [int(n) for n in v.split(",")] for k, v in f.items()}

    def test_runs(self):
        self.assertEqual(self.code, 0, self.out)
        self.assertEqual(set(self.draws), set(SPRITES) | {"own"}, self.out)

    def test_clear_texels_write_no_depth(self):
        for name in SPRITES:
            with self.subTest(name):
                d = self.draws[name]
                enable, _, update = d["zmode"]
                self.assertTrue(enable and update, f"{name} writes depth: {d}")
                self.assertEqual(d["zcomploc"], [0], f"{name}: Z after texturing, so the alpha test gates it: {d}")
                self.assertEqual(d["acmp"], [GX_GREATER, 0, GX_AOP_AND, GX_ALWAYS, 0],
                                 f"{name}: only alpha above 0 passes: {d}")

    def test_own_drawing_keeps_its_state(self):
        # A GFXE_DRAW entity draws with what it set; gfx.c puts HBC's back after it ("after").
        self.assertEqual(self.draws["own"]["zcomploc"], [1], self.out)
        self.assertEqual(self.draws["own"]["acmp"][0], GX_ALWAYS, self.out)


if __name__ == "__main__":
    unittest.main()
