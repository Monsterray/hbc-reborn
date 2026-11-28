"""sdk/kbdui, the Wii Menu's software keyboard as a library, on a PC: the
keyboard types' configs, which animation each pane event plays, the five-state
caller contract, the D-pad and the pointer (B_ hit panes paired with their
visuals), the parts' buttons and a scene of each board (the panes a frame
draws, in drawing order, with their colours).

Everything but the pixels runs here (tests/host/kbdui_host/main.c on the
library's pure files, lytgx's tree and sdk/kbd). Small layouts made here
stand in for the Wii's; set LYTGX_MENU_U8 to the unpacked sofkeybd archive
(the Wii Menu's layout/common/sofkeybd.ash after ASH0, a U8 file) to also run
the real keyboard: the places tests/wii/wii_kbdtest.py steers to, the
symbols window's modality, the lit tab, the strip and the drawing order. The
file belongs to Nintendo and stays outside the repository. The look itself
is checked on a Wii with tests/wii/wii_kbdtest.py."""

import os
import pathlib
import re
import struct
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
SDK = root / "sdk"
MENU_U8 = os.environ.get("LYTGX_MENU_U8")
REAL = unittest.skipUnless(MENU_U8 and os.path.exists(MENU_U8), "LYTGX_MENU_U8 not set")

# The library's pure files: everything but ku_gx.c and ku_files.c (libogc).
PURE = ["ku_core", "ku_config", "ku_anim", "ku_focus", "ku_place", "ku_bg", "ku_textbox", "ku_qwerty", "ku_phone",
        "ku_symbols", "ku_strip", "ku_toolbar"]
LAYOUTS = ["fs_VK_bg_a", "fs_VK_textBox_a", "fs_VK_ascii_keytop_a", "fs_VK_cellPhone_a", "fs_signWindow_a",
           "fs_VK_predictInput_a", "fs_VK_toolbar_a"]
TYPES = {"letter": 0, "normal": 1, "numeric": 2, "pin": 3}
STATES = ["hidden", "appearing", "visible", "disappearing", "hidden_after"]

STATE_RE = re.compile(r"^(\S+) -> (-?\d+) state (\d) focus (\S+) (\S+) (\S+) ch (\S+) board (\d) shift (\d) mode (\d) "
                      r"page (\d+) predict (\d) anims (\d+) (\d+) modal (-?\d+) buttons (\d+) ok (\d) text \"(.*)\" cands (.*)$")
ITEM_RE = re.compile(r"^item (\S+) (\S+) (-?\d+) (\d) (\S+) (\S+) (\S+) (\S+) (\S+) ([0-9a-f]{8}) ([0-9a-f]{8}) "
                     r"(-?\d+),(-?\d+),(-?\d+),(-?\d+) \"(.*)\"$")


def layout(panes):
    """A layout of null panes under the root: [(name, (x, y) in file units, y up, (w, h))]; a bnd1 for B_ names."""
    secs = [b"lyt1" + struct.pack(">IB3xff", 20, 1, 608.0, 456.0), test_wiifmt.pane(b"pan1", "RootPane"),
            b"pas1" + struct.pack(">I", 8)]
    for name, at, size in panes:
        tag = b"bnd1" if name.startswith("B_") else b"pan1"
        secs.append(test_wiifmt.pane(tag, name, at=at, size=size))
    secs.append(b"pae1" + struct.pack(">I", 8))
    out = b"RLYT" + struct.pack(">HHIHH", 0xFEFF, 8, 0, 16, len(secs)) + b"".join(secs)
    return out[:8] + struct.pack(">I", len(out)) + out[12:]


def small_keyboard():
    """The seven layouts, empty but for a 3 x 3 grid of QWERTY keys 40 apart round the middle (P_key_00-02 the
    digits' row, 11-13 q w e, 21-23 a s d) and B_key_13 apart from its key, at x 200, so the pointer shows which
    pane it tests."""
    files = {f"arc/blyt/{n}.brlyt": layout([]) for n in LAYOUTS}
    keys = []
    for row, first in enumerate((0, 11, 21)):
        for col in range(3):
            keys.append((f"P_key_{first + col:02d}", (-40.0 + 40 * col, 40.0 - 40 * row), (36.0, 36.0)))
    keys.append(("B_key_13", (200.0, 0.0), (36.0, 36.0)))
    files["arc/blyt/fs_VK_ascii_keytop_a.brlyt"] = layout(keys)
    return test_wiifmt.u8(files)


@unittest.skipUnless(CC, "no C compiler")
class KbduiTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.tmp = tempfile.TemporaryDirectory()
        cls.dir = pathlib.Path(cls.tmp.name)
        cls.exe = cls.dir / "kbdui_host"
        srcs = [str(root / "tests/host/kbdui_host/main.c")] + [str(SDK / "kbdui" / f"{f}.c") for f in PURE] + \
            [str(SDK / "lytgx" / "lg_tree.c"), str(SDK / "lytgx" / "lg_anim.c")] + \
            [str(p) for p in sorted((SDK / "wiifmt").glob("*.c"))] + [str(p) for p in sorted((SDK / "kbd").glob("*.c"))]
        base = [CC, "-std=c99", "-O1", "-g", "-Wall", "-Wextra", "-Werror", "-D_CRT_SECURE_NO_WARNINGS", *srcs,
                "-o", str(cls.exe)]
        # AddressSanitizer only when the program it makes runs (see test_wiifmt).
        asan = subprocess.run(base[:1] + ["-fsanitize=address"] + base[1:], capture_output=True).returncode == 0
        if not asan or subprocess.run([str(cls.exe)], capture_output=True).returncode != 2:
            subprocess.run(base, check=True)
        cls.small = cls.dir / "small.u8"
        cls.small.write_bytes(small_keyboard())

    @classmethod
    def tearDownClass(cls):
        cls.tmp.cleanup()

    def host(self, *args):
        r = subprocess.run([str(self.exe), *map(str, args)], capture_output=True, text=True, encoding="utf-8",
                           errors="replace", timeout=60)
        self.assertNotIn("AddressSanitizer", r.stderr)
        self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
        return r.stdout

    def run_kbd(self, arc, *tokens):
        """kbdui_host run: a list of steps, each a dict of the state after a token; scenes under "scene"."""
        steps, items = [], []
        for line in self.host("run", arc, *tokens).splitlines():
            m = STATE_RE.match(line)
            if m:
                g = m.groups()
                steps.append({"token": g[0], "ret": int(g[1]), "state": STATES[int(g[2])], "focus": g[3],
                              "x": float(g[4]), "y": float(g[5]), "ch": g[6], "board": int(g[7]), "shift": int(g[8]),
                              "mode": int(g[9]), "page": int(g[10]), "predict": int(g[11]), "running": int(g[12]),
                              "done": int(g[13]), "modal": int(g[14]), "buttons": int(g[15]), "ok": int(g[16]),
                              "text": g[17], "cands": [] if g[18] == "-" else g[18].split(","), "scene": items})
                items = []
                continue
            m = ITEM_RE.match(line)
            if m:
                g = m.groups()
                items.append({"part": g[0], "pane": g[1], "kind": int(g[2]), "fill": int(g[3]),
                              "rect": tuple(map(float, g[4:8])), "alpha": float(g[8]), "vtx": g[9], "tint": g[10],
                              "white": tuple(map(int, g[11:15])), "text": g[15]})
            elif line.startswith("scene") and steps:
                steps[-1]["scene"] = items
                items = []
        return steps

    # ---- configs and the animation table ----

    def test_configs(self):
        rows = {int(r.split()[0]): r.split()[1:] for r in self.host("config").splitlines()}
        letter, normal, numeric, pin = (rows[TYPES[t]] for t in ("letter", "normal", "numeric", "pin"))
        seven = (1 << 7) - 1   # bg, text box, QWERTY, phone, symbols, strip, toolbar
        self.assertEqual(int(letter[0], 16), seven)
        self.assertEqual(int(letter[1], 16), 0b111)   # QWERTY, symbols, phone
        self.assertEqual((letter[3], normal[3]), ("1", "0"), "a letter types line feeds; a normal field's Enter is OK")
        self.assertEqual(letter[7], "1", "the board switch")
        self.assertEqual(int(numeric[0], 16) & (1 << 8), 1 << 8, "the number box")
        self.assertEqual((numeric[1], numeric[2], numeric[4]), ("8", "3", "1"), "digits only, on the digits board")
        self.assertEqual((numeric[5], pin[5], pin[6], pin[7]), ("0", "1", "1", "0"), "the PIN is secret, one row")

    def test_events_play_the_files_animations(self):
        table = {}
        for line in self.host("kinds").splitlines():
            kind, event, file, how = line.split()
            table[kind, event] = (file, how)
        self.assertEqual(table["qwerty_key", "focus_in"], ("fs_VK_ascii_keytop_a_Focus-IN", "play"))
        self.assertEqual(table["qwerty_key", "normal"], ("fs_VK_ascii_keytop_a_normal", "settle"))
        self.assertEqual(table["phone_key", "pushed"], ("fs_VK_cellPhone_a_Pushed", "play"))
        # the lit tab settles to toggle-ON, white; normal_toggle-ON would keep the teal
        self.assertEqual(table["phone_tab", "toggle_on"], ("fs_VK_cellPhone_a_toggle-ON", "settle"))
        self.assertEqual(table["sign_key", "focus_in"][0], "fs_signWindow_a_SGN_Focus-IN")
        self.assertEqual(table["strip_word", "focus_in"][0], "fs_VK_predictInput_a_Foucus_IN")   # the file's spelling
        self.assertEqual(table["strip_word", "pushed"][0], "-", "picking a word plays nothing")
        self.assertEqual(table["tool_switch", "focus_out"][0], "fs_VK_toolbar_a_Focus-OUT")
        for (kind, event), (file, how) in table.items():
            self.assertEqual(how, "settle" if event in ("normal", "toggle_on", "toggle_off") else "play")

    # ---- the caller contract ----

    def test_five_states(self):
        s = self.run_kbd(self.small, "wait:20", f"start:{TYPES['normal']}", "wait:20", f"start:{TYPES['normal']}",
                         "close", "wait:20", "wait:20", "stop", f"start:{TYPES['normal']}", "wait:20")
        self.assertEqual(s[0]["state"], "hidden", "an update before start does nothing")
        self.assertEqual((s[1]["ret"], s[1]["state"]), (0, "appearing"))
        self.assertEqual(s[2]["state"], "visible", "no appear animation: one update")
        self.assertEqual((s[3]["ret"], s[3]["state"]), (-3, "visible"), "start while in use is refused")
        self.assertEqual(s[4]["state"], "disappearing")
        self.assertEqual(s[5]["state"], "hidden_after")
        self.assertEqual(s[6]["state"], "hidden_after", "it waits for the caller")
        self.assertEqual(s[7]["state"], "hidden")
        self.assertEqual([x["state"] for x in s[8:]], ["appearing", "visible"])

    def test_types_without_their_parts_are_refused(self):
        for t in ("numeric", "pin"):
            s = self.run_kbd(self.small, f"start:{TYPES[t]}")
            self.assertEqual((s[0]["ret"], s[0]["state"]), (-2, "hidden"), t)
        self.assertEqual(self.run_kbd(self.small, "start:9")[0]["ret"], -2)

    @REAL
    def test_real_ok_and_back_close_it(self):
        """The toolbar's OK (B_BT_confirm, centre 198, 185) and Back (B_BT_cancel, -195, 185): the text and
        pressOK when the keyboard has gone."""
        for at, ok in (("p:198:185", 1), ("p:-195:185", 0)):
            s = self.real("p:-60:-15", "a", at, "a", "wait:20")
            self.assertEqual([x["state"] for x in s[-2:]], ["disappearing", "hidden_after"], at)
            self.assertEqual((s[-1]["ok"], s[-1]["text"]), (ok, "t"), at)

    # ---- focus, the D-pad and the pointer ----

    def test_dpad_moves_to_the_nearest_key_that_way(self):
        s = self.run_kbd(self.small, f"start:{TYPES['normal']}", "wait:20", "r", "r", "r", "d", "l", "u", "u", "a")
        self.assertEqual(s[1]["focus"], "P_key_11", "the first focus is q")
        self.assertEqual([x["focus"] for x in s[2:9]],
                         ["P_key_12", "P_key_13", "P_key_13", "P_key_23", "P_key_22", "P_key_12", "P_key_01"])
        self.assertEqual(s[9]["text"], "2", "A types the focused key (P_key_01 is 2)")
        self.assertEqual((s[2]["x"], s[2]["y"]), (0.0, 0.0), "the status gives the key's centre, y down")

    def test_pointer_uses_the_hit_pane(self):
        # B_key_13 stands at x 200: the pointer on it focuses its visual P_key_13; on P_key_13's own art at x 40
        # it does not (P_key_12 at x 0 keeps the focus).
        s = self.run_kbd(self.small, f"start:{TYPES['normal']}", "wait:20", "p:0:0", "p:40:0", "p:200:0")
        self.assertEqual([x["focus"] for x in s[2:]], ["P_key_12", "P_key_12", "P_key_13"])
        self.assertEqual(s[4]["x"], 40.0, "the status gives the visual's centre")

    def test_a_new_start_begins_from_rest(self):
        s = self.run_kbd(self.small, f"start:{TYPES['normal']}", "wait:20", "r", "a", "close", "wait:20", "stop",
                         f"start:{TYPES['normal']}", "wait:20")
        self.assertEqual(s[3]["text"], "w")
        self.assertEqual((s[-1]["focus"], s[-1]["text"]), ("P_key_11", ""))

    # ---- the real keyboard ----

    def real(self, *tokens):
        return self.run_kbd(MENU_U8, f"start:{TYPES['normal']}", "wait:20", *tokens)

    @REAL
    def test_real_steering_targets_do_what_the_wii_test_expects(self):
        """The panes tests/wii/wii_kbdtest.py steers to, by their places in its docstrings, and what A on each does."""
        s = self.real("p:186:129", "a", "wait:1000", "p:160:168", "a", "p:32:184", "a", "p:-235:65", "a", "p:-235:118",
                      "a", "p:-235:-41", "a", "p:123:118", "a", "wait:1000", "p:-107:168", "a", "p:160:168", "a",
                      "p:-32:184", "a", "p:-187:130", "a")
        want = [("W_USEU_Chng_sign", "board", 1), ("P_SGNkey_close", "board", 0), ("P_kyChng_CP", "board", 2),
                ("W_ChngTag_02", "mode", 2), ("W_ChngTag_03", "mode", 3), ("W_ChngTag_00", "mode", 0),
                ("W_othersBT_EU", "board", 1), ("P_SGNkey_next", "page", 1), ("P_SGNkey_close", "board", 2),
                ("P_kyChng_QWERTY", "board", 0), ("W_USEU_prdc_lang", "predict", 1)]
        presses = [x for x in s if x["token"] == "a"]
        points = [x for x in s if x["token"].startswith("p:")]
        for (name, field, value), at, pressed in zip(want, points, presses):
            self.assertEqual(at["focus"], name, at["token"])
            self.assertEqual(pressed[field], value, name)

    @REAL
    def test_real_symbols_window_is_modal(self):
        """Over the phone pad too: only the window's 20 keys, its arrows and Close (until 2026-11-27 the phone
        pad's keys stayed buttons under it, unlike the QWERTY board's)."""
        for board in ("p:186:129", "p:32:184 a p:123:118"):
            s = self.real(*board.split(), "a", "wait:1000")
            self.assertEqual((s[-1]["board"], s[-1]["buttons"]), (1, 23), board)
            self.assertEqual(s[-1]["focus"], "P_SGNkey_00")

    @REAL
    def test_real_drawing_order(self):
        """The toolbar's back panes reach behind the keys, so the toolbar is drawn before the board; the symbols
        window over everything (lrwii, 2026-11-27)."""
        def parts(scene):
            out = []
            for it in scene:
                if not out or out[-1] != it["part"]:
                    out.append(it["part"])
            return out

        s = self.real("scene")
        self.assertEqual(parts(s[-1]["scene"]), ["bg", "textbox", "toolbar", "qwerty", "strip"])
        self.assertTrue(s[-1]["scene"][0]["fill"])
        s = self.real("p:186:129", "a", "wait:1000", "scene")
        self.assertEqual(parts(s[-1]["scene"]), ["bg", "textbox", "toolbar", "qwerty", "strip", "symbols"])

    @REAL
    def test_real_lit_tab_is_white(self):
        """The lit tab settles to toggle-ON: white (251, 254, 254) and slid 12 towards the keys (x -8 against the
        others' -20 from N_KeyChange_all); the others the teal (144, 220, 232) of fs_VK_cellPhone_a_normal (the
        recording's white Abc tab; lrwii, .runs/lytgx_seams/keyboard_phone.png)."""
        s = self.real("p:32:184", "a", "wait:1000", "scene", "p:-235:65", "a", "wait:1000", "scene")
        for step, lit in ((s[-4], 0), (s[-1], 2)):   # "scene" adds no step: its items go on the step before
            tabs = {it["pane"]: it for it in step["scene"] if it["pane"].startswith("W_ChngTag_")}
            self.assertEqual(len(tabs), 4)
            for i in range(4):
                white = tabs[f"W_ChngTag_{i:02d}"]["white"][:3]
                if i == lit:
                    self.assertGreaterEqual(min(white), 250, i)
                else:
                    self.assertEqual(white, (144, 220, 232), i)
            self.assertEqual(tabs[f"W_ChngTag_{lit:02d}"]["rect"][0] - tabs[f"W_ChngTag_{(lit + 1) % 4:02d}"]["rect"][0],
                             12.0)

    @REAL
    def test_real_strip_words_and_caret(self):
        """Prediction on (2), then t and h: the learned words on one line from the text area's left, the first red,
        the others slate; the right arrow is a button; the red caret after "th"."""
        s = self.real("2", "p:-60:-15", "a", "p:48:20", "a", "wait:1000", "scene")
        last = s[-1]
        self.assertEqual((last["text"], last["predict"]), ("th", 1))
        self.assertEqual(last["cands"][:4], ["the", "then", "they", "there"], "kbd_predict: shorter words first")
        words = [it for it in last["scene"] if it["pane"].startswith("T_prdc_Text_") and it["text"]]
        self.assertEqual([w["text"] for w in words], last["cands"][:len(words)])
        self.assertEqual(words[0]["tint"], "e01820ff")
        self.assertTrue(all(w["tint"] == "2a4a5cff" for w in words[1:]))
        xs = [w["rect"][0] for w in words]
        self.assertEqual(xs, sorted(xs))
        self.assertEqual({round(w["rect"][1], 1) for w in words}, {round(words[0]["rect"][1], 1)}, "one line")
        caret = [it for it in last["scene"] if it["pane"] == "(caret)"]
        self.assertEqual(len(caret), 1)
        self.assertEqual(caret[0]["tint"], "c8203cff")
        # the arrow (B_prdc_scrl_Rght) with the strip's Predict-ON pose, 34 up from the file's place
        s = self.real("2", "p:-60:-15", "a", "p:48:20", "a", "wait:1000", "p:180:-88")
        self.assertEqual(s[-1]["focus"], "P_prdc_scrl_Rght")

    @REAL
    def test_real_every_part_opens_and_settles(self):
        s = self.real("wait:2000")
        self.assertEqual(s[-1]["running"], 0, "every animation ends")
        self.assertEqual((s[-1]["focus"], s[-1]["ch"]), ("P_key_11", "q"))


if __name__ == "__main__":
    unittest.main()
