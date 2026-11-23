"""sdk/lytgx's pane tree (lg_tree.c): where each pane of a layout is.

A layout made by test_wiifmt's encoder (nested panes, a text in UTF-16BE) goes
through the tree for the world positions, rectangles, hit tests and the text
overrides; damaged copies must give an error or a result, never read outside
the buffer (AddressSanitizer where the compiler has it). The drawing half
(lg_gx.c) needs libogc and is checked on a Wii: tests/wii/wii_kbdtest.py.

Set LYTGX_MENU_U8 to the unpacked sofkeybd archive (the Wii Menu's
layout/common/sofkeybd.ash after ASH0, a U8 file) to also check the real
keyboard layouts: the 50 keys in rows of 11, 10, 10, 10 and 9, every hit
rectangle on the 608x456 screen, the toolbar's buttons, and every texture
the layouts name found and 32-byte aligned for GX. The file belongs to
Nintendo and stays outside the repository."""

import os
import pathlib
import random
import subprocess
import sys
import tempfile
import unittest

root = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(root / "tests" / "lib"))
import testenv  # noqa: E402,F401
import test_cdblog  # noqa: E402
import test_wiifmt  # noqa: E402

CC = test_cdblog.CC
SDK = root / "sdk" / "lytgx"
WIIFMT = root / "sdk" / "wiifmt"
MENU_U8 = os.environ.get("LYTGX_MENU_U8")


@unittest.skipUnless(CC, "no C compiler")
class LytgxTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.tmp = tempfile.TemporaryDirectory()
        cls.dir = pathlib.Path(cls.tmp.name)
        cls.exe = cls.dir / "lytgx_host"
        srcs = [str(root / "tests/host/lytgx_host/main.c"), str(SDK / "lg_tree.c")] + \
            [str(p) for p in sorted(WIIFMT.glob("*.c"))]
        base = [CC, "-std=c99", "-O1", "-g", "-Wall", "-Wextra", "-Werror", "-D_CRT_SECURE_NO_WARNINGS",
                "-I", str(SDK), "-I", str(WIIFMT), *srcs, "-o", str(cls.exe)]
        # AddressSanitizer only when the program it makes runs (see test_wiifmt).
        asan = subprocess.run(base[:1] + ["-fsanitize=address"] + base[1:], capture_output=True).returncode == 0
        if not asan or subprocess.run([str(cls.exe)], capture_output=True).returncode != 2:
            subprocess.run(base, check=True)
        cls.arc = cls.dir / "t.u8"
        cls.arc.write_bytes(test_wiifmt.u8({"arc/blyt/t.brlyt": test_wiifmt.brlyt()}))

    @classmethod
    def tearDownClass(cls):
        cls.tmp.cleanup()

    def run_host(self, *args, ok=True):
        r = subprocess.run([str(self.exe), *map(str, args)], capture_output=True, text=True, encoding="utf-8",
                           errors="replace", timeout=60)
        self.assertNotIn("AddressSanitizer", r.stderr)
        if ok:
            self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
        return r.stdout

    def test_world_rects(self):
        # root (centre, 10x10), P_pic at (5, -6) in file units (y up) -> (5, 6) here,
        # its rectangle centred on that; N_group at the root's centre; T_text inside it.
        out = self.run_host("rect", self.arc, "t", "P_pic", "T_text", "B_bound", "none")
        self.assertEqual(out.splitlines(), ["P_pic 0.00 1.00 10.00 10.00", "T_text -5.00 -5.00 10.00 10.00",
                                            "B_bound -5.00 -5.00 10.00 10.00", "none missing"])

    def test_every_pane_in_file_order(self):
        names = [line.split()[2] for line in self.run_host("all", self.arc, "t").splitlines()]
        self.assertEqual(names, ["RootPane", "P_pic", "N_group", "T_text", "B_bound"])

    def test_hit(self):
        self.assertEqual(self.run_host("hit", self.arc, "t", "P_pic", 5, 6).split(), ["1"])
        self.assertEqual(self.run_host("hit", self.arc, "t", "P_pic", 10, 6).split(), ["0"])   # right edge is outside
        self.assertEqual(self.run_host("hit", self.arc, "t", "P_pic", 0, 1).split(), ["1"])
        self.assertEqual(self.run_host("hit", self.arc, "t", "nope", 0, 0).split(), ["-1"])

    def test_text_and_override(self):
        out = subprocess.run([str(self.exe), "text", str(self.arc), "t", "T_text"], capture_output=True, timeout=60)
        self.assertEqual(out.stdout.decode("utf-8").strip(), "Hié")
        # UTF-8 in, the same code points out: 1, 2, 3 and 4 byte characters
        for s in ("abc", "éü", "€→", "\U0001f600x"):
            path = self.dir / "text.txt"
            path.write_bytes(s.encode("utf-8"))
            out = subprocess.run([str(self.exe), "text", str(self.arc), "t", "T_text", str(path)],
                                 capture_output=True, timeout=60)
            self.assertEqual(out.returncode, 0)
            self.assertEqual(out.stdout.decode("utf-8").strip(), s)
        # a pane that is not text has none
        self.assertEqual(self.run_host("text", self.arc, "t", "P_pic").strip(), "")

    def test_damaged_layouts(self):
        rnd = random.Random(7)
        good = test_wiifmt.brlyt()
        for n in range(60):
            data = bytearray(good)
            if n % 3 == 0:
                data = data[:rnd.randrange(16, len(data))]
            else:
                for _ in range(rnd.randrange(1, 6)):
                    data[rnd.randrange(len(data))] = rnd.randrange(256)
            path = self.dir / "dmg.u8"
            path.write_bytes(test_wiifmt.u8({"arc/blyt/t.brlyt": bytes(data)}))
            self.run_host("all", path, "t", ok=False)
            self.run_host("rect", path, "t", "P_pic", ok=False)

    @unittest.skipUnless(MENU_U8 and os.path.exists(MENU_U8), "LYTGX_MENU_U8 not set")
    def test_real_keyboard(self):
        out = self.run_host("rect", MENU_U8, "fs_VK_ascii_keytop_a", *[f"B_key_{i:02d}" for i in range(50)])
        keys = []
        for line in out.splitlines():
            name, x, y, w, h = line.split()
            keys.append((name, float(x), float(y), float(w), float(h)))
        self.assertEqual(len(keys), 50, out)
        # B_key_15 is the 'e' row's 5th key: right under B_key_05 (the digits' 6)
        k = {n: (x, y, w, h) for n, x, y, w, h in keys}
        self.assertGreater(k["B_key_15"][1], k["B_key_05"][1])
        self.assertLess(abs(k["B_key_15"][0] - k["B_key_05"][0]), 40)
        rows = []
        for _, x, y, w, h in sorted(keys, key=lambda t: (round(t[2]), t[1])):
            if not rows or abs(rows[-1][0] - (y + h / 2)) > 6:
                rows.append([y + h / 2, 0])
            rows[-1][1] += 1
        self.assertEqual([c for _, c in rows], [11, 10, 10, 10, 9])

    @unittest.skipUnless(MENU_U8 and os.path.exists(MENU_U8), "LYTGX_MENU_U8 not set")
    def test_real_rects_on_screen(self):
        for lay in ("fs_VK_ascii_keytop_a", "fs_VK_cellPhone_a", "fs_signWindow_a", "fs_VK_toolbar_a",
                    "fs_VK_textBox_a", "fs_VK_bg_a"):
            with self.subTest(lay):
                for line in self.run_host("all", MENU_U8, lay).splitlines():
                    _, kind, name, x, y, w, h, _a = line.split()
                    # bnd1 are the hit rectangles. The phone pad's own art runs off the right edge
                    # (its backspace and enter keys) and the left (the side tabs).
                    if kind == "4":
                        x, y, w, h = map(float, (x, y, w, h))
                        edge = 360 if lay == "fs_VK_cellPhone_a" else 304
                        self.assertGreaterEqual(x, -edge, line)
                        self.assertGreaterEqual(y, -228, line)
                        self.assertLessEqual(x + w, edge, line)
                        self.assertLessEqual(y + h, 228, line)

    @unittest.skipUnless(MENU_U8 and os.path.exists(MENU_U8), "LYTGX_MENU_U8 not set")
    def test_real_toolbar_and_textures(self):
        out = self.run_host("rect", MENU_U8, "fs_VK_toolbar_a", "B_BT_cancel", "B_BT_confirm", "B_kyChng_QWERTY",
                            "B_kyChng_CP")
        self.assertNotIn("missing", out)
        for lay in ("fs_VK_ascii_keytop_a", "fs_VK_cellPhone_a", "fs_signWindow_a", "fs_VK_toolbar_a",
                    "fs_VK_textBox_a", "fs_VK_bg_a"):
            for line in self.run_host("tex", MENU_U8, lay).splitlines():
                self.assertTrue(line.endswith(" ok"), lay + ": " + line)


if __name__ == "__main__":
    unittest.main()
