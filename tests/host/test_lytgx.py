"""sdk/lytgx's pane tree (lg_tree.c): where each pane of a layout is.

A layout made by test_wiifmt's encoder (nested panes, a text in UTF-16BE) goes
through the tree for the world positions, rectangles, hit tests and the text
overrides; damaged copies must give an error or a result, never read outside
the buffer (AddressSanitizer where the compiler has it). The drawing half
(lg_gx.c) needs libogc and is checked on a Wii: tests/wii/wii_kbdtest.py.

Set LYTGX_MENU_U8 (the environment or ~/.wii-tools.env, tests/lib/testenv.py)
to the unpacked sofkeybd archive (the Wii Menu's
layout/common/sofkeybd.ash after ASH0, a U8 file) to also check the real
keyboard layouts: the 50 keys in rows of 11, 10, 10, 10 and 9, every hit
rectangle on the 608x456 screen, the toolbar's buttons, and every texture
the layouts name found and 32-byte aligned for GX. The file belongs to
Nintendo and stays outside the repository. Those tests check the file's own
numbers (each docstring says which); the code they run is checked on
synthetic layouts too."""

import pathlib
import random
import struct
import sys
import tempfile
import unittest

root = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(root / "tests" / "lib"))
import testenv  # noqa: E402,F401
import hostcc  # noqa: E402
import test_wiifmt  # noqa: E402

SDK = root / "sdk" / "lytgx"
WIIFMT = root / "sdk" / "wiifmt"
MENU_U8 = testenv.data("LYTGX_MENU_U8")
REAL = testenv.needs("LYTGX_MENU_U8")


def order_brlyt():
    """A layout for the drawing order and the clips: RootPane holding N_area (40 x 10 at the centre), N_box with
    N_w0 and N_w1 (20 x 20, 15 left and right of the centre), N_a to N_f, N_par with N_kid, and N_off (not
    visible) with N_in."""
    pane = test_wiifmt.pane
    down, up = b"pas1" + struct.pack(">I", 8), b"pae1" + struct.pack(">I", 8)
    secs = [b"lyt1" + struct.pack(">IB3xff", 20, 1, 608.0, 456.0),
            pane(b"pan1", "RootPane"), down,
            pane(b"pan1", "N_area", size=(40.0, 10.0)),
            pane(b"pan1", "N_box"), down,
            pane(b"pan1", "N_w0", at=(-15.0, 0.0), size=(20.0, 20.0)),
            pane(b"pan1", "N_w1", at=(15.0, 0.0), size=(20.0, 20.0)), up,
            *[pane(b"pan1", f"N_{c}") for c in "abcdef"],
            pane(b"pan1", "N_par"), down, pane(b"pan1", "N_kid"), up,
            pane(b"pan1", "N_off", flags=0), down, pane(b"pan1", "N_in"), up,
            up]
    out = b"RLYT" + struct.pack(">HHIHH", 0xFEFF, 8, 0, 16, len(secs)) + b"".join(secs)
    return out[:8] + struct.pack(">I", len(out)) + out[12:]


def keys_brlan(frames=10):
    """An animation for test_wiifmt's layout, as test_wiifmt.brlan builds one (pai1, no textures), with two entries:
    P_tmpl, which names no pane (a template, as the Wii's P_key_00 for every letter key): scale X 1 -> 2 and size Y
    10 -> 30 over 10 frames, Hermite curves flat at both ends (1.5 and 20 at frame 5); and T_text: vertex colour
    channels held (one key) at vertex 0 red 0xaa, vertex 1 alpha 0x0f, vertex 2 green 0x99."""
    def tag(name, curves):
        head = name + bytes([len(curves), 0, 0, 0])
        at, offs, body = len(head) + 4 * len(curves), [], b""
        for target, keys in curves:
            offs.append(at + len(body))
            body += bytes([0, target]) + struct.pack(">HHHI", 2 << 8, len(keys), 0, 12)
            body += b"".join(struct.pack(">fff", *k) for k in keys)
        return head + b"".join(struct.pack(">I", o) for o in offs) + body

    def entry(name, tags):
        at, offs, body = 24 + 4 * len(tags), [], b""
        for t in tags:
            offs.append(at + len(body))
            body += t
        return name.encode().ljust(20, b"\0") + bytes([len(tags), 0, 0, 0]) + b"".join(struct.pack(">I", o) for o in offs) + body

    entries = [entry("P_tmpl", [tag(b"RLPA", [(6, [(0.0, 1.0, 0.0), (10.0, 2.0, 0.0)]),
                                              (9, [(0.0, 10.0, 0.0), (10.0, 30.0, 0.0)])])]),
               entry("T_text", [tag(b"RLVC", [(0, [(0.0, 0xaa, 0.0)]), (7, [(0.0, 0x0f, 0.0)]), (9, [(0.0, 0x99, 0.0)])])])]
    head = struct.pack(">HBxHHI", frames, 1, 0, len(entries), 20)
    first, offs = 20 + 4 * len(entries), []
    for e in entries:
        offs.append(first + sum(map(len, entries[:len(offs)])))
    pai = b"pai1" + struct.pack(">I", 8 + len(head) + 4 * len(entries) + sum(map(len, entries))) + head
    pai += b"".join(struct.pack(">I", o) for o in offs) + b"".join(entries)
    out = b"RLAN" + struct.pack(">HHIHH", 0xFEFF, 8, 0, 16, 1) + pai
    return out[:8] + struct.pack(">I", len(out)) + out[12:]


FILE_ORDER = ["RootPane", "N_area", "N_box", "N_w0", "N_w1", "N_a", "N_b", "N_c", "N_d", "N_e", "N_f", "N_par",
              "N_kid"]


@hostcc.requires_cc
class LytgxTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.tmp = tempfile.TemporaryDirectory()
        cls.dir = pathlib.Path(cls.tmp.name)
        srcs = [root / "tests/host/lytgx_host/main.c", SDK / "lg_tree.c", SDK / "lg_anim.c",
                root / "sdk/kbdui/ku_place.c", root / "sdk/kbd/kbd_char.c", *sorted(WIIFMT.glob("*.c"))]
        cls.exe = hostcc.build("lytgx_host", ["-std=c99", "-O1", "-g", "-Wall", "-Wextra", "-Werror",
                                              "-D_CRT_SECURE_NO_WARNINGS", "-I", SDK, "-I", WIIFMT, *srcs],
                               asan=True)
        cls.arc = cls.dir / "t.u8"
        cls.arc.write_bytes(test_wiifmt.u8({"arc/blyt/t.brlyt": test_wiifmt.brlyt(), "arc/anim/a.brlan": test_wiifmt.brlan(),
                                            "arc/anim/keys.brlan": keys_brlan(), "arc/blyt/order.brlyt": order_brlyt()}))

    @classmethod
    def tearDownClass(cls):
        cls.tmp.cleanup()

    def run_host(self, *args, ok=True):
        return hostcc.run(self, [self.exe, *args], ok=ok, text=True, encoding="utf-8", errors="replace").stdout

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

    # ---- the widescreen rule (lg_set_aspect) ----

    STRETCH = 832 / 608   # the root's X scale at 16:9: the 16:9 projection's width over the 4:3 one's

    @staticmethod
    def adjust_layout():
        """Under the root: N_plain at x 100 (not flagged), P_adj at x 100 (flagged, 0x04), and the flagged group
        N_adj at x -100 holding T_in (not flagged, 8 right of it) and P_twice (flagged again); each 100 x 10, the
        last two 40 x 10."""
        pas, pae = b"pas1" + struct.pack(">I", 8), b"pae1" + struct.pack(">I", 8)
        pane = test_wiifmt.pane
        secs = [b"lyt1" + struct.pack(">IB3xff", 20, 1, 608.0, 456.0), pane(b"pan1", "RootPane", size=(608.0, 456.0)), pas,
                pane(b"pan1", "N_plain", at=(100.0, 0.0), size=(100.0, 10.0)),
                pane(b"pan1", "P_adj", flags=5, at=(100.0, 0.0), size=(100.0, 10.0)),
                pane(b"pan1", "N_adj", flags=5, at=(-100.0, 0.0), size=(100.0, 10.0)), pas,
                pane(b"pan1", "T_in", at=(8.0, 0.0), size=(40.0, 10.0)),
                pane(b"pan1", "P_twice", flags=5, size=(40.0, 10.0)), pae, pae]
        out = b"RLYT" + struct.pack(">HHIHH", 0xFEFF, 8, 0, 16, len(secs)) + b"".join(secs)
        return out[:8] + struct.pack(">I", len(out)) + out[12:]

    def adjust_rects(self, *args):
        arc = self.dir / "adjust.u8"
        arc.write_bytes(test_wiifmt.u8({"arc/blyt/adjust.brlyt": self.adjust_layout()}))
        out = self.run_host(*args[:-1], "rect", arc, "adjust", *args[-1])
        return {line.split()[0]: tuple(map(float, line.split()[1:])) for line in out.splitlines()}

    def test_widescreen_rule(self):
        """4:3 is the file. At 16:9 the root is stretched 832 / 608 across: the screen is 832 wide, a plain pane
        and its position stretch; a flagged pane keeps its file width on the screen at its stretched position, and
        so does what is under it (T_in, though its offset in the group is the file's); a flagged pane under a
        flagged pane is narrowed again (P_twice), as in NW4R. Heights never change."""
        names = ["RootPane", "N_plain", "P_adj", "N_adj", "T_in", "P_twice"]
        r = self.adjust_rects(names)
        for name, w in zip(names, (608, 100, 100, 100, 40, 40)):
            self.assertEqual(r[name][2:], (w, 10.0 if name != "RootPane" else 456.0), name)
        r = self.adjust_rects("--16x9", names)
        s = self.STRETCH
        want = {"RootPane": (0, 832), "N_plain": (100 * s, 100 * s), "P_adj": (100 * s, 100),
                "N_adj": (-100 * s, 100), "T_in": (-100 * s + 8, 40), "P_twice": (-100 * s, 40 / s)}
        for name, (cx, w) in want.items():
            self.assertAlmostEqual(r[name][0] + r[name][2] / 2, cx, 2, name)
            self.assertAlmostEqual(r[name][2], w, 2, name)
            self.assertEqual(r[name][3], 456.0 if name == "RootPane" else 10.0, name)

    def test_widescreen_hit(self):
        """Hit tests are on the screen after the rule: P_adj (100 wide at x 136.8) takes x 180 but not 190 at 16:9,
        where N_plain (136.8 wide) takes both."""
        arc = self.dir / "adjust.u8"
        arc.write_bytes(test_wiifmt.u8({"arc/blyt/adjust.brlyt": self.adjust_layout()}))
        for x, adj, plain in ((180, "1", "1"), (190, "0", "1")):
            self.assertEqual(self.run_host("--16x9", "hit", arc, "adjust", "P_adj", x, 0).split(), [adj], x)
            self.assertEqual(self.run_host("--16x9", "hit", arc, "adjust", "N_plain", x, 0).split(), [plain], x)

    @REAL
    def test_real_widescreen_panes(self):
        """The Wii's files at 16:9, on the screen (832 wide): the panes the files flag keep the file's width (the
        number box's frame 504, the toolbar's plates 172 and hit panes, a key's letter's box 40); the key plates
        and the toolbar's back stretch with the screen. File only: which panes the files flag (the rule itself:
        test_widescreen_rule)."""
        def rects(lay, names, wide):
            out = self.run_host(*(["--16x9"] if wide else []), "krect", MENU_U8, lay, *names)
            return {line.split()[0]: tuple(map(float, line.split()[1:])) for line in out.splitlines()}

        s = self.STRETCH
        cases = [("fs_VK_textBox_b", "W_TextBox_00", True), ("fs_VK_toolbar_a", "P_BT_cancel", True),
                 ("fs_VK_toolbar_a", "B_BT_cancel", True), ("fs_VK_ascii_keytop_a", "T_key_11", True),
                 ("fs_VK_ascii_keytop_a", "P_key_11", False), ("fs_VK_toolbar_a", "P_toolbar_back", False),
                 ("fs_VK_textBox_b", "RootPane", False)]
        for lay, name, flagged in cases:
            w4 = rects(lay, [name], False)[name][2]
            w16 = rects(lay, [name], True)[name][2]
            self.assertAlmostEqual(w16, w4 if flagged else w4 * s, 2, name)
        self.assertEqual(rects("fs_VK_textBox_b", ["W_TextBox_00"], True)["W_TextBox_00"][2], 504.0)

    def test_text_and_override(self):
        out = hostcc.run(self, [self.exe, "text", self.arc, "t", "T_text"])
        self.assertEqual(out.stdout.decode("utf-8").strip(), "Hié")
        # UTF-8 in, the same code points out: 1, 2, 3 and 4 byte characters; a bad byte draws as U+FFFD (kbd refuses
        # it: test_kbd's test_utf8_rule)
        for raw, s in [(x.encode("utf-8"), x) for x in ("abc", "éü", "€→", "\U0001f600x")] + [(b"a\xffb", "a�b")]:
            path = self.dir / "text.txt"
            path.write_bytes(raw)
            out = hostcc.run(self, [self.exe, "text", self.arc, "t", "T_text", path])
            self.assertEqual(out.stdout.decode("utf-8").strip(), s)
        # a pane that is not text has none
        self.assertEqual(self.run_host("text", self.arc, "t", "P_pic").strip(), "")

    def test_animation_frames(self):
        def at(frame, only="-"):
            out = self.run_host("anim", self.arc, "t", "a", only, frame, "P_pic", "T_text").splitlines()
            self.assertEqual(out[0], "frames 10")
            # the file is looked up in the archive once per layout (a walk of the whole archive, about 0.57 ms on
            # a Wii; kbdui binds on every focus move): a second bind makes no lookup (issue 35)
            self.assertEqual(out[-1], "anim_finds 1 1")
            return out[1].split(), out[2].split()

        pic, text = at(0)
        # translate X 0 -> 10 and Y 0 -> 0 (a start slope of 2) replace the file's (5, -6); size stays 10x10
        self.assertEqual(pic[1:5], ["-5.00", "-5.00", "10.00", "10.00"])
        self.assertEqual(pic[5:], ["alpha", "0.302", "vis", "1", "vtx", "ff0000ff"])
        pic, _ = at(5)
        self.assertEqual(pic[1:5], ["0.00", "-7.50", "10.00", "10.00"])   # x 5, y up 2.5
        self.assertEqual(pic[8], "0")                                       # the step key: hidden from frame 5
        pic, _ = at(10)
        self.assertEqual(pic[1:3], ["5.00", "-5.00"])
        self.assertEqual(pic[8], "1")
        pic, _ = at(99)                                                     # past the end holds the last values
        self.assertEqual(pic[1:3], ["5.00", "-5.00"])
        # a pane that is not animated is where the file has it; only= keeps the matching entries
        self.assertEqual(at(5, "P_pic")[0][1:3], ["0.00", "-7.50"])
        self.assertIn("error bind", self.run_host("anim", self.arc, "t", "a", "N_group", 0, "P_pic", ok=False))
        self.assertIn("error bind", self.run_host("anim", self.arc, "t", "nope", "-", 0, "P_pic", ok=False))

    def test_template_entry_plays_on_another_pane(self):
        """lg_anim_bind_as: a template's entries (P_tmpl, no such pane) played on P_pic, as kbdui plays P_key_00's
        Focus-IN on every letter key: its scale X and size Y at frame 5 (1.5 and 20: the rectangle 15 x 20 round the
        same centre, (5, 6)); the other panes untouched, T_text's own entry too. Bound by name, a template binds
        nothing, nor does it on a missing pane. The Wii's keys: test_real_animations."""
        def at(frame, only="P_tmpl=P_pic"):
            return self.run_host("anim", self.arc, "t", "keys", only, frame, "P_pic", "N_group", "T_text").splitlines()

        rest = ["frames 10", "P_pic 0.00 1.00 10.00 10.00 alpha 1.000 vis -1 vtx ff0000ff",
                "N_group -5.00 -5.00 10.00 10.00 alpha 1.000 vis -1 vtx 00000000",
                "T_text -5.00 -5.00 10.00 10.00 alpha 1.000 vis -1 vtx 00000000 text 11223344 55667788",
                "anim_finds 1 1"]
        self.assertEqual(at(0), rest)
        self.assertEqual(at(5), rest[:1] + ["P_pic -2.50 -4.00 15.00 20.00 alpha 1.000 vis -1 vtx ff0000ff"] + rest[2:])
        self.assertEqual(at(10)[1], "P_pic -5.00 -9.00 20.00 30.00 alpha 1.000 vis -1 vtx ff0000ff")
        for only in ("P_tmpl", "P_tmpl=nope"):
            self.assertEqual(self.run_host("anim", self.arc, "t", "keys", only, 5, "P_pic", ok=False), "error bind\n", only)

    def test_text_colours_follow_the_vertex_colours(self):
        """A text's two colours (NW4R's TextBox) are its vertex colours' animation: vertices 0 and 1 the top, 2 and 3
        the bottom, channel by channel, the rest the file's (0x11223344, 0x55667788). The Wii Menu's candidate words
        turn red so (test_real_animations)."""
        out = self.run_host("anim", self.arc, "t", "keys", "T_text", 0, "T_text").splitlines()
        self.assertEqual(out[1].split()[-3:], ["text", "aa22330f", "55997788"])

    def test_damaged_layouts(self):
        """Cut and scrambled copies of the layout, through the tree (every pane, one pane's rectangle), in one
        lytgx_host (its batch mode): each an error or a result, never a read outside (hostcc.run fails on an ASan
        report). The first is the whole layout, which must lay out as test_every_pane_in_file_order has it."""
        seed = 7
        rnd = random.Random(seed)
        good = test_wiifmt.brlyt()
        batch = []
        for n in range(61):
            data = bytearray(good)
            if n == 0:
                pass
            elif n % 3 == 0:
                data = data[:rnd.randrange(16, len(data))]
            else:
                for _ in range(rnd.randrange(1, 6)):
                    data[rnd.randrange(len(data))] = rnd.randrange(256)
            path = self.dir / f"dmg{n}.u8"
            path.write_bytes(test_wiifmt.u8({"arc/blyt/t.brlyt": bytes(data)}))
            batch += [f"all\t{path}\tt\n", f"rect\t{path}\tt\tP_pic\n"]
        out = hostcc.run(self, [self.exe, "batch"], input="".join(batch), text=True, encoding="utf-8",
                         errors="replace").stdout.splitlines()
        rcs = [line[5:] for line in out if line.startswith("==rc ")]
        self.assertEqual(len(rcs), len(batch), f"seed {seed}: a layout ended the run")
        for k, rc in enumerate(rcs):
            self.assertIn(rc, ("0", "1"), (seed, batch[k]))
        whole = out[:out.index("==rc 0")]
        self.assertEqual([line.split()[2] for line in whole], ["RootPane", "P_pic", "N_group", "T_text", "B_bound"])

    # ---- material colours through stage 0 (lg_material_colours, lg_material_shade), on a synthetic plate ----

    def plate_arc(self):
        """test_wiifmt's layout with P_pic's material made a Wii Menu key plate: black (138, 148, 153, alpha 0),
        white 255; its texture bee.tpl an 8x4 IA8 glass plate: the corner clear, the rest of the top row the
        black rim, rows 2 and 3 grey 168 and 212, all opaque but the corner. Its animation (test_wiifmt's brlan)
        takes the white's red from 255 to 0 over 10 frames."""
        lyt = bytearray(test_wiifmt.brlyt())
        struct.pack_into(">4h4h", lyt, lyt.index(b"mat_one") + 20, 138, 148, 153, 0, 255, 255, 255, 255)

        def texel(x, y):   # IA8: alpha, then intensity
            return bytes([0, 0] if (x, y) == (0, 0) else [255, {0: 0, 2: 168, 3: 212}.get(y, 100)])
        path = self.dir / "plate.u8"
        path.write_bytes(test_wiifmt.u8({"arc/blyt/plate.brlyt": bytes(lyt), "arc/anim/a.brlan": test_wiifmt.brlan(),
                                         "arc/timg/bee.tpl": test_wiifmt.tpl([(8, 4, 3, test_wiifmt.tile(8, 4, 3, texel))])}))
        return path

    def synthetic_shade(self, arc, anim, frame, tx, ty):
        """(c0, c1, texel, shaded) as lytgx_host's shade prints them for P_pic."""
        out = self.run_host("shade", arc, "plate", "P_pic", anim, frame, tx, ty).splitlines()
        self.assertEqual(out[1], "texture bee.tpl 8x4 fmt 3")
        c, t = out[0].split(), out[2].split()
        return (tuple(map(int, c[1:5])), tuple(map(int, c[6:10])),
                tuple(bytes.fromhex(t[1])), tuple(bytes.fromhex(t[3])))

    def test_plate_material_is_opaque(self):
        """The plate is the black-to-white lerp by the texel, rounded as GX's TEV ((c0 (255 - t) + c1 t + 127) /
        255 per channel), alpha too: clear at the corner, opaque on the rim and inside. The same numbers as the
        Wii's own key (test_key_plate_material_is_opaque), without its file."""
        arc = self.plate_arc()
        for tx, ty, texel, shaded in ((0, 0, (0, 0, 0, 0), (138, 148, 153, 0)),
                                      (4, 0, (0, 0, 0, 255), (138, 148, 153, 255)),
                                      (3, 2, (168, 168, 168, 255), (215, 218, 220, 255)),
                                      (7, 3, (212, 212, 212, 255), (235, 237, 238, 255))):
            self.assertEqual(self.synthetic_shade(arc, "-", 0, tx, ty),
                             ((138, 148, 153, 0), (255, 255, 255, 255), texel, shaded), (tx, ty))

    def test_animated_material_colour(self):
        """The animation's material entry (RLMC, TevColor1 red) sets the white the plate is shaded with: 255 at
        frame 0, 127.5 rounded to 128 at 5, 0 at 10 and after (the Wii's lavender focus and lime press are such
        curves: test_key_focus_colour_is_lavender, test_pressed_key_turns_lime). The black and the texel stay."""
        arc = self.plate_arc()
        for frame, red, shaded in ((0, 255, (215, 218, 220, 255)), (5, 128, (131, 218, 220, 255)),
                                   (10, 0, (47, 218, 220, 255)), (99, 0, (47, 218, 220, 255))):
            self.assertEqual(self.synthetic_shade(arc, "a", frame, 3, 2),
                             ((138, 148, 153, 0), (red, 255, 255, 255), (168, 168, 168, 255), shaded), frame)

    def visit(self, *steps):
        return self.run_host("visit", self.arc, "order", *steps).splitlines()

    def test_shift_moves_and_fades_a_subtree(self):
        """lg_shift: a pane and its subtree moved from the file's place (dx right, dy up as in the file: the world's
        y is down) and their alpha times fade; the rest stays. The root's (NULL) moves everything. lg_reset leaves
        it, and 0, 0, 1 takes it away."""
        def panes(*steps):
            out = self.run_host("shift", self.arc, "order", *steps)
            return {f[2]: (float(f[3]), float(f[4]), float(f[7])) for f in (line.split() for line in out.splitlines())}
        rest = panes()
        self.assertEqual(rest["N_w0"], (-25.0, -10.0, 1.0))
        got = panes("N_box", 5, 7, 0.5)
        self.assertEqual((got["N_w0"], got["N_w1"]), ((-20.0, -17.0, 0.5), (10.0, -17.0, 0.5)))
        self.assertEqual((got["N_area"], got["N_par"]), (rest["N_area"], rest["N_par"]), "the rest stays")
        got = panes("-", 0, -200, 0.25, "N_box", 0, 10, 0.5)
        self.assertEqual(got["N_area"], (rest["N_area"][0], rest["N_area"][1] + 200, 0.25))
        self.assertEqual(got["N_w0"], (-25.0, -10.0 + 200 - 10, 0.125), "a shift inside a shift adds up")
        self.assertEqual(panes("N_box", 5, 7, 0.5, "N_box", 0, 0, 1), rest)
        self.assertIn("N_none missing", self.run_host("shift", self.arc, "order", "N_none", 0, 0, 1))

    def test_draw_last_order(self):
        """lg_draw_last: the panes drawn after the rest, the oldest first; a pane pushed again moves to the newest
        end, a sixth drops the oldest, and lg_reset keeps the list."""
        def after(*names):
            return [n for n in FILE_ORDER if n not in names] + list(names)

        self.assertEqual(self.visit(), FILE_ORDER, "a hidden pane hides its subtree")
        self.assertEqual(self.visit("last:N_a"), after("N_a"))
        self.assertEqual(self.visit("last:N_a", "last:N_b"), after("N_a", "N_b"))
        self.assertEqual(self.visit("last:N_a", "last:N_b", "last:N_a"), after("N_b", "N_a"), "pushed again: newest")
        six = [f"last:N_{c}" for c in "abcdef"]
        self.assertEqual(self.visit(*six), after("N_b", "N_c", "N_d", "N_e", "N_f"), "the sixth drops the oldest")
        self.assertEqual(self.visit(*six, "last:N_a"), after("N_c", "N_d", "N_e", "N_f", "N_a"))
        # a pane drawn last takes its subtree along; one under another in the list is drawn once, at its turn
        self.assertEqual(self.visit("last:N_box"), after("N_box", "N_w0", "N_w1"))
        self.assertEqual(self.visit("last:N_par"), after("N_par", "N_kid"))
        self.assertEqual(self.visit("last:N_kid", "last:N_par"), after("N_kid", "N_par"))
        self.assertEqual(self.visit("last:N_par", "last:N_kid"), after("N_par", "N_kid"))
        # not shown, or under a pane that is not: drawn nowhere
        self.assertEqual(self.visit("last:N_in"), FILE_ORDER)
        self.assertEqual(self.visit("hide:N_a", "last:N_a"), [n for n in FILE_ORDER if n != "N_a"])
        # overrides go, the list stays; clearing it puts every pane back in its place
        self.assertEqual(self.visit("last:N_a", "reset"), after("N_a"))
        self.assertEqual(self.visit("last:N_a", "last:N_b", "clear"), FILE_ORDER)
        self.assertEqual(self.visit("last:nope", "last:N_a"), ["error last:nope"] + after("N_a"))

    def test_clip(self):
        """lg_clip: a pane and its subtree drawn inside another pane's rectangle on the edges given; a pane of it
        drawn last cut by the last edges; nested clips cut each other."""
        LEFT, RIGHT, TOP, BOTTOM = 1, 2, 4, 8

        def clips(*steps):
            out = {}
            for line in self.visit(*steps):
                name, *rest = line.split()
                out[name] = " ".join(rest[1:]) if rest else None
            return out

        across = clips(f"clip:N_box:N_area:{LEFT | RIGHT}:{RIGHT}")
        # N_area is -20..20 by -5..5: the box's subtree is cut across only, the rest not at all
        self.assertEqual({n: across[n] for n in ("N_box", "N_w0", "N_w1")},
                         dict.fromkeys(("N_box", "N_w0", "N_w1"), "-20.00 - 20.00 -"))
        self.assertTrue(all(across[n] is None for n in FILE_ORDER if n not in ("N_box", "N_w0", "N_w1")))
        # the pointed word, drawn last: only the area's right edge holds
        late = self.visit(f"clip:N_box:N_area:{LEFT | RIGHT}:{RIGHT}", "last:N_w0")
        self.assertEqual(late[-1], "N_w0 clip - - 20.00 -")
        self.assertIn("N_w1 clip -20.00 - 20.00 -", late)
        # every edge; a clip on the root and one inside it: the narrower of each side
        self.assertEqual(clips(f"clip:N_box:N_area:{LEFT | RIGHT | TOP | BOTTOM}:0")["N_w0"], "-20.00 -5.00 20.00 5.00")
        nested = clips(f"clip:RootPane:N_w0:{LEFT | RIGHT | TOP | BOTTOM}:0", f"clip:N_box:N_area:{LEFT | RIGHT}:0")
        self.assertEqual(nested["N_a"], "-25.00 -10.00 -5.00 10.00")
        self.assertEqual(nested["N_w1"], "-20.00 -10.00 -5.00 10.00")
        # last edges 0: a pane drawn last is not cut by that clip
        self.assertIsNone(clips(f"clip:N_box:N_area:{LEFT | RIGHT}:0", "last:N_w1")["N_w1"])
        # lg_reset keeps a clip; by "-" removes it; a missing pane is refused
        self.assertEqual(clips(f"clip:N_box:N_area:{LEFT}:0", "reset")["N_w0"], "-20.00 - - -")
        self.assertIsNone(clips(f"clip:N_box:N_area:{LEFT}:0", "clip:N_box:-:0:0")["N_w0"])
        self.assertEqual(self.visit("clip:N_box:nope:1:1")[0], "error clip:N_box:nope:1:1")
        # a pane clipped by its own rectangle (kbdui's text box, as the Menu's scissor at the text pane)
        self.assertEqual(clips(f"clip:N_area:N_area:{LEFT | RIGHT | TOP | BOTTOM}:0")["N_area"],
                         "-20.00 -5.00 20.00 5.00")

    def test_text_offset(self):
        """lg_text_offset: a pane's text pen moved (y down), the pane itself where it is; lg_reset keeps it, 0, 0
        takes it away, a missing pane is refused. (lg_draw and lg_text_caret add it to the pen's start: checked on
        a Wii, lg_gx.c.)"""
        self.assertIn("N_area off 1.00 -18.50", self.visit("offset:N_area:1:-18.5"))
        self.assertIn("N_area off 1.00 -18.50", self.visit("offset:N_area:1:-18.5", "reset"))
        self.assertIn("N_area", self.visit("offset:N_area:1:-18.5", "offset:N_area:0:0"))
        self.assertEqual(self.visit("offset:nope:1:1")[0], "error offset:nope:1:1")

    def test_repeat_leaves_the_panes_where_they_were(self):
        """lg_repeat draws a subtree once per step; after each visit its panes are back where the layout puts them,
        to the bit, however many frames are drawn (the letter's ruled lines do not creep)."""
        at = [line for line in self.visit("repeat:N_box:7:13.7:-2.3", "at:N_w0", "visits:1000", "at:N_w0")
              if line.startswith("at ")]
        self.assertEqual(len(at), 2)
        self.assertEqual(at[0], at[1])

    def test_caret_past_32_lines(self):
        """lg_text_caret (lg_text_layout, which lg_draw walks too) on 41 lines: every line's caret one line feed below
        the one before, the centred lines' pens right of the wider last line's, a position past the end at the end.
        Before lytgx 0.10.0 a caret past line 32 was -1."""
        font = self.dir / "font.brfnt"
        font.write_bytes(test_wiifmt.font()[0])
        text = self.dir / "lines.txt"
        text.write_bytes(b"A\n" * 40 + b"AB")
        out = self.run_host("caret", self.arc, "t", "T_text", font, text, *range(0, 82, 2), 81, 82, 999).splitlines()
        rows = [tuple(map(float, line.split())) for line in out]
        self.assertEqual(len(rows), 44)
        step = rows[1][1] - rows[0][1]
        self.assertGreater(step, 0)
        for k, (x, y, h) in enumerate(rows[:41]):
            self.assertAlmostEqual(y, rows[0][1] + k * step, places=2, msg=k)
            self.assertEqual(h, rows[0][2])
        self.assertEqual({x for x, y, h in rows[:40]}, {rows[0][0]}, "the 'A' lines start alike")
        self.assertLess(rows[40][0], rows[0][0], "the wider 'AB' line starts left of them")
        self.assertGreater(rows[41][0], rows[40][0], "after the A")
        self.assertEqual(rows[43], rows[42], "past the end: the end")
        self.assertEqual(self.run_host("caret", self.arc, "t", "P_pic", font, "-", 0).strip(), "-1", "no text")

    def test_glyph_in_no_width_block_has_the_default_widths(self):
        """A glyph the font maps but no CWDH block covers moves the pen by the font's default advance (wiifmt fills
        the defaults in and returns WF_E_NOTFOUND), as NW4R's GetCharWidths: the test font's default advance is 6,
        'A''s 7 and 'B''s 8, so its step is one font unit less than A's. Before lytgx 0.11.1 such a glyph moved the
        pen by the character spacing alone (and was not drawn)."""
        data = bytearray(test_wiifmt.font()[0])
        at = data.index(b"CWDH") + 8
        data[at + 2:at + 4] = (6).to_bytes(2, "big")   # the block ends at glyph 6: U+3042 (glyph 7) in none
        font = self.dir / "font-short-cwdh.brfnt"
        font.write_bytes(bytes(data))
        text = self.dir / "a3042.txt"
        text.write_bytes("ABあA".encode("utf-8"))
        x = [float(line.split()[0]) for line in self.run_host("caret", self.arc, "t", "T_text", font, text,
                                                                  0, 1, 2, 3).splitlines()]
        step_a, step_b, step = x[1] - x[0], x[2] - x[1], x[3] - x[2]
        unit = step_b - step_a   # one font unit of advance in the pane
        self.assertGreater(unit, 0)
        self.assertAlmostEqual(step, step_a - unit, places=3)

    def test_null_name_and_text_are_refused(self):
        self.assertIn("null find 0 text -1", self.visit("null:N_area"))

    @REAL
    def test_real_keyboard(self):
        """The QWERTY layout's 50 keys in rows of 11, 10, 10, 10 and 9: the file's numbers (the rectangles
        themselves: test_world_rects)."""
        out =self.run_host("rect", MENU_U8, "fs_VK_ascii_keytop_a", *[f"B_key_{i:02d}" for i in range(50)])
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

    @REAL
    def test_real_animations(self):
        """The Wii's animations: a focused key grows 1.5 times, P_key_00's entries play on P_key_11, a candidate word
        turns red, the symbols window opens. File only: these numbers (the binding, scale, size and text colours:
        test_animation_frames, test_template_entry_plays_on_another_pane,
        test_text_colours_follow_the_vertex_colours)."""
        def key(frame):
            out = self.run_host("anim", MENU_U8, "fs_VK_ascii_keytop_a", "fs_VK_ascii_keytop_a_Focus-IN", "P_key_00",
                                frame, "P_key_00", "P_key_01").splitlines()
            return out[1].split(), out[2].split()

        a, b = key(0)
        c, d = key(5)
        self.assertEqual(float(a[3]), 43.0)
        self.assertAlmostEqual(float(c[3]), 64.5, 1)          # the focused key grows to 1.5 times
        self.assertEqual(b[1:5], d[1:5])                      # the key next to it is not touched
        # P_key_00's entries are the template of every letter key
        out = self.run_host("anim", MENU_U8, "fs_VK_ascii_keytop_a", "fs_VK_ascii_keytop_a_Focus-IN",
                            "P_key_00=P_key_11", 5, "P_key_11", "P_key_12").splitlines()
        self.assertAlmostEqual(float(out[1].split()[3]), 64.5, 1)
        self.assertEqual(out[2].split()[3], "43.00")
        # ...and a pane with no entry of its own binds nothing
        self.assertIn("error bind", self.run_host("anim", MENU_U8, "fs_VK_ascii_keytop_a",
                                                       "fs_VK_ascii_keytop_a_Focus-IN", "P_key_11", 5, "P_key_11", ok=False))
        # a candidate word's Focus-IN animates its vertex colours, which are a text's two colours (NW4R's TextBox):
        # grey to red, top and bottom
        for frame, colours in ((0, ["606060f9", "606060f9"]), (99, ["ff0000ff", "ff0000ff"])):
            out = self.run_host("anim", MENU_U8, "fs_VK_predictInput_a", "fs_VK_predictInput_a_Foucus_IN",
                                "T_prdc_Text_00", frame, "T_prdc_Text_00").splitlines()
            self.assertEqual(out[1].split()[-3:], ["text"] + colours, frame)
        # the symbols window opens: from 0.75 times its size and no alpha to full
        for frame, alpha, w in ((0, 0.0, 414.0), (18, 1.0, 552.0)):
            out = self.run_host("anim", MENU_U8, "fs_signWindow_a", "fs_signWindow_a_SGN_FADE-IN", "-", frame,
                                "N_SGNkeytop_all", "W_SGNkeytop_all").splitlines()
            self.assertEqual(float(out[1].split()[6]), alpha)
            self.assertEqual(float(out[2].split()[3]), w)

    @REAL
    def test_real_rects_on_screen(self):
        """Every hit rectangle (bnd1) of the Wii's layouts on the 608 x 456 screen: the file's geometry."""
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

    # sdk/kbdui's placements (ku_place.c) move the Wii's panes into line: tabs with the key rows, texts in their keys.
    # Their numbers are made for the file's layouts, so these checks need it (test_kbdui.py runs kbdui, ku_place
    # with it, on a stand-in keyboard as well).

    def krect(self, lay, *names):
        """Rectangles (x, y, w, h) with sdk/kbdui's placements (ku_place.c)."""
        out = self.run_host("krect", MENU_U8, lay, *names)
        rects = {}
        for line in out.splitlines():
            name, *v = line.split()
            self.assertNotEqual(v, ["missing"], line)
            rects[name] = tuple(map(float, v))
        return rects

    @staticmethod
    def centre(r):
        return r[0] + r[2] / 2, r[1] + r[3] / 2

    @REAL
    def test_phone_tabs_align_with_the_key_rows(self):
        """The phone pad's side tabs on its key rows' tops, bottoms and pitch, their labels centred: file only."""
        names =([f"W_CPkey_{i:02d}" for i in (0, 3, 6, 9)] + [f"W_ChngTag_{i:02d}" for i in range(4)] +
                 [f"T_ChngTag_{i:02d}" for i in range(4)])
        r = self.krect("fs_VK_cellPhone_a", *names)
        keys = [r[f"W_CPkey_{i:02d}"] for i in (0, 3, 6, 9)]
        tabs = [r[f"W_ChngTag_{i:02d}"] for i in range(4)]
        labels = [r[f"T_ChngTag_{i:02d}"] for i in range(4)]
        for key, tab in zip(keys, tabs):
            self.assertAlmostEqual(tab[1], key[1], delta=1)                  # top
            self.assertAlmostEqual(tab[1] + tab[3], key[1] + key[3], delta=1)   # bottom
        for i in range(3):
            self.assertAlmostEqual(tabs[i + 1][1] - tabs[i][1], keys[i + 1][1] - keys[i][1], delta=1)   # pitch
        for tab, label in zip(tabs, labels):
            self.assertAlmostEqual(self.centre(label)[0], self.centre(tab)[0], delta=1)
            self.assertAlmostEqual(self.centre(label)[1], self.centre(tab)[1], delta=1)
        self.assertLessEqual(max(self.centre(t)[0] for t in labels) - min(self.centre(t)[0] for t in labels), 1)

    @REAL
    def test_phone_key_text_is_centred_in_its_key(self):
        """Each phone key's text across its key's middle, one offset per row: file only."""
        n =[i for i in range(12) if i not in (9, 11)]
        r = self.krect("fs_VK_cellPhone_a", *[f"W_CPkey_{i:02d}" for i in n], *[f"T_CPkey_{i:02d}" for i in n])
        for i in n:
            key, text = r[f"W_CPkey_{i:02d}"], r[f"T_CPkey_{i:02d}"]
            self.assertAlmostEqual(self.centre(text)[0], self.centre(key)[0], delta=1, msg=i)
        for row in range(3):   # the rows' texts share one offset from their keys
            dys = {round(self.centre(r[f"T_CPkey_{i:02d}"])[1] - self.centre(r[f"W_CPkey_{i:02d}"])[1], 1)
                   for i in range(3 * row, 3 * row + 3)}
            self.assertEqual(len(dys), 1, (row, dys))
            self.assertLessEqual(abs(dys.pop()), 1.5)

    @REAL
    def test_prediction_button_parts_lie_inside_the_key(self):
        """The prediction button's bar, language and ON/OFF parts inside its key: file only."""
        parts =["P_prdc_EU_bar", "N_prdc_EU_lang", "P_prdc_EU_OFF", "P_prdc_EU_ON"]
        r = self.krect("fs_VK_cellPhone_a", "W_prdcModeBT_EU", *parts)
        key = r["W_prdcModeBT_EU"]
        for name in parts:
            x, y, w, h = r[name]
            self.assertGreaterEqual(x, key[0] - 1, name)
            self.assertGreaterEqual(y, key[1] - 1, name)
            self.assertLessEqual(x + w, key[0] + key[2] + 1, name)
            self.assertLessEqual(y + h, key[1] + key[3] + 1, name)

    @REAL
    def test_text_box_text_is_inside_the_box(self):
        """The two-line text box's text inside its box: file only."""
        r =self.krect("fs_VK_textBox_a", "W_TextBox_01", "T_2l_TextBox")
        box, text = r["W_TextBox_01"], r["T_2l_TextBox"]
        self.assertGreaterEqual(text[0], box[0])
        self.assertGreaterEqual(text[1], box[1])
        self.assertLessEqual(text[0] + text[2], box[0] + box[2])
        self.assertLessEqual(text[1] + text[3], box[1] + box[3])

    @REAL
    def test_toolbar_cancel_rests_at_scale_one(self):
        """lg_scale puts back what toolbar_normal holds: the file stores the focus pose (1.12), so file only."""
        r = self.krect("fs_VK_toolbar_a", "P_BT_cancel")
        self.assertAlmostEqual(r["P_BT_cancel"][2], 172.0, delta=0.1)

    @staticmethod
    def lerp_shade(c0, c1, texel):
        """sdk/lytgx's stage 0 as tools/lytrender.py (wii_menu_keyboards) writes it:
        lo + (hi - lo) * texel // 255 per channel, colour and alpha."""
        return tuple(lo + (hi - lo) * t // 255 for lo, hi, t in zip(c0, c1, texel))

    def shade(self, layout, pane, anim, frame, tx, ty):
        out = self.run_host("shade", MENU_U8, layout, pane, anim, frame, tx, ty).splitlines()
        c = out[0].split()
        c0, c1 = tuple(map(int, c[1:5])), tuple(map(int, c[6:10]))
        t = out[2].split()
        texel = tuple(int(t[1][i:i + 2], 16) for i in range(0, 8, 2))
        shaded = tuple(int(t[3][i:i + 2], 16) for i in range(0, 8, 2))
        return out[1].split()[1], c0, c1, texel, shaded

    @REAL
    def test_key_plate_material_is_opaque(self):
        """P_key_00 (a Wii Menu key): black (138, 148, 153, alpha 0), white 255; its glass plate texture
        fs_glassPlate_d is IA8 with alpha 255 inside the rim. The plate's colour is the grey-blue lerp and
        its alpha is the texture's: opaque inside, clear outside the rim. (A key that shows 20% opaque on a
        Wii was covered by the toolbar's back panes, see test_toolbar_back_is_under_the_keys.) File only: the file's
        colours and texels (the same stage on a synthetic plate: test_plate_material_is_opaque)."""
        # texels of fs_glassPlate_d (42x34): the corner, the rim, the plate's middle and its bottom
        for tx, ty, texel, shaded in ((0, 0, (0, 0, 0, 0), (138, 148, 153, 0)),
                                      (21, 0, (0, 0, 0, 255), (138, 148, 153, 255)),
                                      (21, 17, (168, 168, 168, 255), (215, 218, 220, 255)),
                                      (21, 30, (212, 212, 212, 255), (235, 237, 238, 255))):
            tex, c0, c1, got, out = self.shade("fs_VK_ascii_keytop_a", "P_key_00", "-", 0, tx, ty)
            self.assertEqual(tex, "fs_glassPlate_d.tpl")
            self.assertEqual((c0, c1), ((138, 148, 153, 0), (255, 255, 255, 255)))
            self.assertEqual(got, texel, (tx, ty))
            self.assertEqual(out, shaded, (tx, ty))
            for a, b in zip(out, self.lerp_shade(c0, c1, got)):   # and the offline renderer's rounding
                self.assertLessEqual(abs(a - b), 1)

    @REAL
    def test_key_focus_colour_is_lavender(self):
        """Focus-IN takes the key's white from 255 to (224, 224, 255) over 5 frames: the Wii's lavender focused key
        (reference frames: about (190, 185, 215)), still opaque. File only: its curve (an animated material colour:
        test_animated_material_colour)."""
        _, c0, c1, got, out = self.shade("fs_VK_ascii_keytop_a", "P_key_00", "fs_VK_ascii_keytop_a_Focus-IN", 5, 21, 17)
        self.assertEqual(c1, (224, 224, 255, 255))
        self.assertEqual(out, (195, 198, 220, 255))
        for a, b in zip(out, self.lerp_shade(c0, c1, got)):
            self.assertLessEqual(abs(a - b), 1)
        # frame 0 is the rest pose
        self.assertEqual(self.shade("fs_VK_ascii_keytop_a", "P_key_00", "fs_VK_ascii_keytop_a_Focus-IN", 0, 21, 17)[2],
                         (255, 255, 255, 255))

    @REAL
    def test_toolbar_back_material(self):
        """P_toolbar_bac_00: black (255, 255, 255, alpha 0), white (0, 182, 255, 255) and an I4 square whose
        intensity is 255 (alpha too): the blue glow, opaque before the vertex colour and pane alpha. File only:
        its material (I4 texels: test_wiifmt's test_textures)."""
        tex, c0, c1, got, out = self.shade("fs_VK_toolbar_a", "P_toolbar_bac_00", "-", 0, 3, 3)
        self.assertEqual(tex, "P_common_square_8x8_00.tpl")
        self.assertEqual((c0, c1, got, out), ((255, 255, 255, 0), (0, 182, 255, 255), (255,) * 4, (0, 182, 255, 255)))

    @REAL
    def test_toolbar_back_is_under_the_keys(self):
        """The toolbar's back panes (alpha 180 and 216, blue) are 612x342 and 612x78 and reach up behind the
        key block, so sdk/kbdui draws the toolbar before the board (test_kbdui.py, test_drawing_order);
        drawn after it they cover the keys and wash their plates out to about 20% (found on lrwii, 2026-11-27).
        File only: the two layouts' geometry."""
        bar = {}
        for line in self.run_host("all", MENU_U8, "fs_VK_toolbar_a").splitlines():
            _, _kind, name, x, y, w, h, a = line.split()
            bar[name] = (float(x), float(y), float(w), float(h), float(a))
        key = self.krect("fs_VK_ascii_keytop_a", "P_key_11")["P_key_11"]
        covered = 0
        for name in ("P_toolbar_back", "P_toolbar_bac_00"):
            x, y, w, h, a = bar[name]
            self.assertLess(a, 1.0 + 1e-6)
            if y <= key[1] and key[1] + key[3] <= y + h:
                covered += 1
        self.assertGreaterEqual(covered, 1)

    @REAL
    def test_real_toolbar_and_textures(self):
        """The toolbar's four buttons, and every texture the layouts name in the archive and 32-byte aligned for GX:
        the file's contents."""
        out =self.run_host("rect", MENU_U8, "fs_VK_toolbar_a", "B_BT_cancel", "B_BT_confirm", "B_kyChng_QWERTY",
                            "B_kyChng_CP")
        self.assertNotIn("missing", out)
        for lay in ("fs_VK_ascii_keytop_a", "fs_VK_cellPhone_a", "fs_signWindow_a", "fs_VK_toolbar_a",
                    "fs_VK_textBox_a", "fs_VK_bg_a"):
            for line in self.run_host("tex", MENU_U8, lay).splitlines():
                self.assertTrue(line.endswith(" ok"), lay + ": " + line)

    # ---- the rest and press colours of the phone pad (recording: hifi_phone_abc_rest.png, seq_236-288.png) ----

    @REAL
    def test_lit_phone_tab_is_white(self):
        """The lit tab is white and slid out to x -8 (the recording: about (232, 230, 231) at its middle). That is
        fs_VK_cellPhone_a_toggle-ON's last frame: white (251, 254, 254). Its neighbour fs_..._normal_toggle-ON
        slides the tab out too but keeps the teal (144, 220, 232) of the unlit ones: the keyboard test used that
        one and the lit tab stayed teal. Which file sdk/kbdui settles is checked in test_kbdui.py
        (test_events_play_the_files_animations, test_lit_tab_is_white). File only: the two animations' colours."""
        _, c0, c1, _, _ = self.shade("fs_VK_cellPhone_a", "W_ChngTag_00", "fs_VK_cellPhone_a_toggle-ON", 1, 20, 20)
        self.assertGreaterEqual(min(c1[:3]), 250)
        self.assertLessEqual(max(c0[:3]), 5)
        for unlit in ("fs_VK_cellPhone_a_normal", "fs_VK_cellPhone_a_normal_toggle-ON"):
            self.assertEqual(self.shade("fs_VK_cellPhone_a", "W_ChngTag_00", unlit, 1, 20, 20)[2], (144, 220, 232, 255))

    @REAL
    def test_phone_tab_hit_panes_cover_their_tabs(self):
        """sdk/kbdui (ku_place_phone) brings the tabs inside the picture; each hit pane B_ChngTag_NN is the tab's
        child and is laid over it, so the pointer hits the tab it sees. File only: the placements are made for it."""
        names = [f"{p}_ChngTag_{i:02d}" for i in range(4) for p in ("W", "B")]
        rects = self.krect("fs_VK_cellPhone_a", *names)
        for i in range(4):
            self.assertEqual(rects[f"B_ChngTag_{i:02d}"], rects[f"W_ChngTag_{i:02d}"], i)

    @REAL
    def test_pressed_key_turns_lime(self):
        """A pressed phone key takes its white's blue from 255 down to 128 at frame 7 and back by frame 20
        (the pad's number keys are lime in the recording); the QWERTY keys' Pushed goes to 38 at frame 3 and
        also lowers red and green to 224. Red and green stay high, so the plate goes yellow-green. File only: the
        Pushed curves (an animated material colour: test_animated_material_colour)."""
        pushed = "fs_VK_cellPhone_a_Pushed"
        blues = [self.shade("fs_VK_cellPhone_a", "W_CPkey_00", pushed, f, 20, 20)[2][2] for f in (0, 7, 20)]
        self.assertEqual(blues, [255, 128, 255])
        _, _, c1, texel, shaded = self.shade("fs_VK_cellPhone_a", "W_CPkey_00", pushed, 7, 20, 20)
        self.assertEqual(c1, (255, 255, 128, 255))
        self.assertEqual(shaded[:3], (texel[0], texel[1], texel[2] // 2))   # the plate's own grey, blue halved
        c1 = self.shade("fs_VK_ascii_keytop_a", "P_key_00", "fs_VK_ascii_keytop_a_Pushed", 3, 21, 17)[2]
        self.assertEqual(c1, (224, 224, 38, 255))

    # ---- window frames (the prediction strip's seams) ----

    def window_pieces(self, arc, layout, pane):
        """lg_window_pieces through lytgx_host: (content, [frame pieces]) as dicts; the frame in the order
        corner, strip(s) of each corner: LT, top, left, RT, right, LB, bottom, RB."""
        out = self.run_host("window", arc, layout, pane).splitlines()
        # lg_tex: the frame's textures are looked up in the archive once (each a walk of the whole archive, about
        # 0.6 ms on a Wii: four per window per frame were 9 ms of the keyboard's 10), not again when drawn again.
        finds = out.pop().split()
        self.assertEqual(finds[0], "tex_finds")
        self.assertLessEqual(int(finds[1]), 4, finds)
        self.assertEqual(finds[1], finds[2], "a second layout of the window looked its textures up again")
        count = int(out[0].split()[1])
        self.assertEqual(len(out) - 1, count, out)
        pieces = []
        for line in out[1:]:
            kind, mat, *v = line.split()
            self.assertEqual(v[4], "uv", line)
            x0, y0, x1, y1 = map(float, v[:4])
            pieces.append({"content": kind == "content", "mat": mat, "rect": (x0, y0, x1, y1),
                           "uv": tuple(map(float, v[5:13]))})
        self.assertTrue(pieces[0]["content"])
        return pieces[0], pieces[1:]

    def assert_frame_joins(self, content, frame):
        """The frame pieces tile the window's border: each strip starts where its corner ends and ends where the
        next corner starts, on the corner's own rows or columns, with no gap or overlap (a gap or an overlap is
        a seam). The window's own rectangle is the content's."""
        lt, top, left, rt, right, lb, bottom, rb = (p["rect"] for p in frame)
        x0, y0, x1, y1 = content["rect"]
        self.assertEqual((lt[0], lt[1], rt[2], rt[1], lb[0], lb[3], rb[2], rb[3]), (x0, y0, x1, y0, x0, y1, x1, y1))
        self.assertEqual(top, (lt[2], lt[1], rt[0], lt[3]))        # between LT and RT, on LT's rows
        self.assertEqual(bottom, (lb[2], lb[1], rb[0], lb[3]))     # between LB and RB, on LB's rows
        self.assertEqual(left, (lt[0], lt[3], lt[2], lb[1]))       # between LT and LB, on LT's columns
        self.assertEqual(right, (rt[0], rt[3], rt[2], rb[1]))      # between RT and RB, on RT's columns
        for p in frame:
            self.assertTrue(all(0.0 <= u <= 1.0 for u in p["uv"]), p)

    @staticmethod
    def uv_at(piece, vertex):
        """The texture point at vertex 0 top left, 1 top right, 2 bottom left, 3 bottom right of a piece."""
        return piece["uv"][2 * vertex:2 * vertex + 2]

    def synthetic_window(self, flips):
        """A 100 x 60 window, origin in the middle, whose four frame textures are drawn with the NW4R flips
        `flips` (LT, RT, LB, RB). Textures 8x8 except the third, 8x12: turned a quarter, it is 12 wide."""
        tex = ["c", "f0", "f1", "f2", "f3"]
        sizes = {"c": (8, 8), "f0": (8, 8), "f1": (8, 8), "f2": (8, 12), "f3": (8, 8)}
        names = [f"{t}.tpl\0".encode() for t in tex]
        tab, strs = bytearray(), bytearray()
        for n in names:
            tab += struct.pack(">II", 8 * len(names) + len(strs), 0)
            strs += n
        body = struct.pack(">HH", len(names), 0) + tab + strs
        body += bytes(-len(body) % 4)
        secs = [b"lyt1" + struct.pack(">IB3xff", 20, 1, 608.0, 456.0), b"txl1" + struct.pack(">I", 8 + len(body)) + body]
        mats = b""
        for i in range(len(tex)):
            mats += f"mat_{tex[i]}".encode().ljust(20, b"\0") + struct.pack(">4h4h4h", 0, 0, 0, 0, 255, 255, 255, 255, 0, 0, 0, 0)
            mats += bytes(16) + struct.pack(">I", 1) + struct.pack(">HBB", i, 0, 0)
        first = 8 + 4 + 4 * len(tex)
        body = struct.pack(">HH", len(tex), 0) + b"".join(struct.pack(">I", first + 68 * i) for i in range(len(tex))) + mats
        secs.append(b"mat1" + struct.pack(">I", 8 + len(body)) + body)
        # wnd1: the content's growth (none), 4 frames, the offsets of the content (104) and the frame table (124);
        # the content (four white vertex colours, material 0, no uv sets); the table (entries from 140); the
        # entries: material number, flip.
        wnd = struct.pack(">4f", 0, 0, 0, 0) + bytes([4, 0, 0, 0]) + struct.pack(">II", 104, 124)
        wnd += struct.pack(">4IHBB", *([0xFFFFFFFF] * 4), 0, 0, 0)
        wnd += b"".join(struct.pack(">I", 140 + 4 * k) for k in range(4))
        wnd += b"".join(struct.pack(">HBB", 1 + k, flips[k], 0) for k in range(4))
        secs += [test_wiifmt.pane(b"pan1", "RootPane"), b"pas1" + struct.pack(">I", 8),
                 test_wiifmt.pane(b"wnd1", "W_win", wnd, size=(100.0, 60.0)), b"pae1" + struct.pack(">I", 8)]
        out = b"RLYT" + struct.pack(">HHIHH", 0xFEFF, 8, 0, 16, len(secs)) + b"".join(secs)
        out = out[:8] + struct.pack(">I", len(out)) + out[12:]
        files = {"arc/blyt/w.brlyt": out}
        for t in tex:
            w, h = sizes[t]
            files[f"arc/timg/{t}.tpl"] = test_wiifmt.tpl([(w, h, 1, test_wiifmt.tile(w, h, 1, lambda x, y: 255))])
        path = self.dir / "w.u8"
        path.write_bytes(test_wiifmt.u8(files))
        return path

    def test_window_corners_show_their_art_in_their_own_corner(self):
        """All four frame textures are top-left corner art. Each corner's flip must bring the art's top-left
        point to that corner of the window: LT as is, RT mirrored (1), LB turned 270 (5: the Wii Menu's
        prediction strip does this), RB turned 180 (4). lytgx read the flip as two bits (1 = mirror left to
        right, 2 = top to bottom), so 5 only mirrored and 4 did nothing: the strip's bottom-left corner showed a
        top-right corner's art, and every window with such a corner had a notch where its lines should meet."""
        content, frame = self.window_pieces(self.synthetic_window((0, 1, 5, 4)), "w", "W_win")
        lt, top, left, rt, right, lb, bottom, rb = frame
        self.assert_frame_joins(content, frame)
        self.assertEqual(self.uv_at(lt, 0), (0.0, 0.0))
        self.assertEqual(self.uv_at(rt, 1), (0.0, 0.0))
        self.assertEqual(self.uv_at(lb, 2), (0.0, 0.0))
        self.assertEqual(self.uv_at(rb, 3), (0.0, 0.0))
        # the 8x12 art turned a quarter is 12 wide and 8 high
        self.assertEqual(lb["rect"], (-50.0, 22.0, -38.0, 30.0))
        self.assertEqual(lt["rect"], (-50.0, -30.0, -42.0, -22.0))

    def test_window_strips_repeat_the_corners_edge_texel(self):
        """A strip stretches the middle of the edge texel of the corner it starts from (half a texel in, so a
        bilinear read does not blend with the texel past the edge): the top strip is the right-hand column of
        LT, the left strip the bottom row of LT, whatever the flip."""
        content, frame = self.window_pieces(self.synthetic_window((0, 1, 5, 4)), "w", "W_win")
        lt, top, left, rt, right, lb, bottom, rb = frame
        edge = 1 - 0.5 / 8
        self.assertEqual(top["uv"], (edge, 0.0, edge, 0.0, edge, 1.0, edge, 1.0))
        self.assertEqual(left["uv"], (0.0, edge, 1.0, edge, 0.0, edge, 1.0, edge))
        # RT mirrored: its strip down the right is the mirrored bottom row; LB turned 270 on the 8x12 art
        # starts the bottom strip from the art's bottom row (v = 1 - 0.5 / 12), across it
        self.assertEqual(right["uv"], (1.0, edge, 0.0, edge, 1.0, edge, 0.0, edge))
        v = 1 - 0.5 / 12
        for got, want in zip(bottom["uv"], (1.0, v, 1.0, v, 0.0, v, 0.0, v)):
            self.assertAlmostEqual(got, want, delta=1e-4)   # lytgx_host prints 4 decimals

    def test_window_with_one_frame_texture_mirrors_it_round(self):
        """frames == 1 (the text box's): one texture at all four corners, mirrored as NW4R's 'around' frame."""
        # a one-material frame is built by the same synthetic file with the table cut to one entry
        path = self.synthetic_window((0, 0, 0, 0))
        data = bytearray(path.read_bytes())
        blyt = data.index(b"wnd1")
        data[blyt + 92] = 1   # one frame in the table, whose entry is the first
        path.write_bytes(bytes(data))
        content, frame = self.window_pieces(path, "w", "W_win")
        self.assert_frame_joins(content, frame)
        lt, top, left, rt, right, lb, bottom, rb = frame
        self.assertEqual(self.uv_at(lt, 0), (0.0, 0.0))
        self.assertEqual(self.uv_at(rt, 1), (0.0, 0.0))
        self.assertEqual(self.uv_at(lb, 2), (0.0, 0.0))
        self.assertEqual(self.uv_at(rb, 3), (0.0, 0.0))

    def test_damaged_window_flip_is_refused(self):
        content, frame = self.window_pieces(self.synthetic_window((0, 1, 5, 4)), "w", "W_win")
        self.assertEqual(len(frame), 8)
        _, frame = self.window_pieces(self.synthetic_window((0, 1, 6, 4)), "w", "W_win")   # no such flip
        self.assertEqual(frame, [])

    @REAL
    def test_real_windows_join_without_seams(self):
        """The Wii's six windows' frames join without seams: their own frame tables (the joins on synthetic frames:
        test_window_corners_show_their_art_in_their_own_corner and the tests after it)."""
        for lay, pane in (("fs_VK_predictInput_a", "W_predictWindow"), ("fs_VK_predictInput_a", "W_OnOff_Area"),
                          ("fs_VK_textBox_a", "W_TextBox_00"), ("fs_VK_textBox_a", "W_TextBox_01"),
                          ("fs_signWindow_a", "W_SGNkeytop_all"), ("fs_prdicSelWidw_a", "W_PRDCkeytop_all")):
            with self.subTest(pane):
                content, frame = self.window_pieces(MENU_U8, lay, pane)
                self.assertEqual(len(frame), 8)
                self.assert_frame_joins(content, frame)

    @REAL
    def test_real_prediction_strip_corners(self):
        """W_predictWindow: LT and LB are one texture (fs_windowParts_g, top-left art; LB is it turned 270),
        RT and RB another (fs_windowParts_h, top-right art; RB is it mirrored top to bottom). Each corner
        shows its art in its own corner. File only: which art and flips the strip uses (every flip:
        test_window_corners_show_their_art_in_their_own_corner)."""
        _, frame = self.window_pieces(MENU_U8, "fs_VK_predictInput_a", "W_predictWindow")
        lt, _, _, rt, _, lb, _, rb = frame
        self.assertEqual((lt["mat"], lb["mat"]), ("W_predictWindowLT", "W_predictWindowLB"))
        self.assertEqual(self.uv_at(lt, 0), (0.0, 0.0))
        self.assertEqual(self.uv_at(lb, 2), (0.0, 0.0))
        self.assertEqual(self.uv_at(rt, 1), (1.0, 0.0))
        self.assertEqual(self.uv_at(rb, 3), (1.0, 0.0))
        # the on/off button's area: fs_windowParts_d art mirrored for RT and turned 180 for RB
        _, frame = self.window_pieces(MENU_U8, "fs_VK_predictInput_a", "W_OnOff_Area")
        self.assertEqual(self.uv_at(frame[3], 1), (0.0, 0.0))
        self.assertEqual(self.uv_at(frame[7], 3), (0.0, 0.0))


if __name__ == "__main__":
    unittest.main()
