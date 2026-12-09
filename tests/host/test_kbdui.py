"""sdk/kbdui, the Wii Menu's software keyboard as a library, on a PC: the two
bases (the text keyboard and the number pad), the options and the rules
between them (kbdui_options_effective: a secret field predicts and learns
nothing), and the presets (each of the Menu's 14 configs against its row of
the research's table, with only the limits the config sets, and kbdui's own
Mii name and PIN with theirs); the per-pane state machine (the Menu's
transition table for buttons and toggles: Focus-IN then Roll-over,
Focus-OUT, Pushed, the lit tab and dictionary, Cancel taking the focus out;
Shift and Caps by the layout's own toggle animations: Pushed, lit at rest
after toggleON_Focus-OUT, toggle-OFF when a letter uses Shift up, Caps lit
across a new board) and the file each state plays, the five-state caller
contract, the appear and the disappear (500 ms each: the parts slide up from
200 units lower and fade in, the toolbar's halves a third as far, the
background fades in place; the disappear freezes every pane's animation where
it was; neither takes a button or the pointer, and a close while appearing
turns back from where it is), the D-pad and
the pointer (B_ hit panes paired with their visuals), the parts' buttons and
a scene of each board (the panes a frame draws, in drawing order, with their
colours); the big box (the number presets' and the big text presets': its
separator bars, the dot key); the number pad (the numeric and PIN presets):
digits only, the limit, backspace, its parts, its focus grid, Quit and OK,
and the PIN's mask; the cancel caption copied at the start; the dictionary dialog behind the Eng button: its
fades, the lit toggle, greyed dictionaries with no word list, a pick, B and
the buttons it ignores; and the Wii Menu's widescreen rule (lytgx's
lg_set_aspect, kbdui_host's aspect:16x9): at 16:9 the flagged panes (labels,
captions, titles, the number box, the toolbar's plates) are 608 / 832 as
wide in the plane as at 4:3 while the keys are not, the pointer and the
focus stay in the plane at both aspects, and the strip's margin follows the
screen's width; A held on a key (only Backspace and Space repeat, 36 frames
after A went down on the key, then every 9, each a fresh press with its
Pushed; the pointer leaving stops them, coming back restarts the wait; host
only, as hbc.py presses a button for one frame), and kbdui's own
repeat_typing option (off in every preset; every key that types repeats, by
the pointer or the D-pad's focus alone, but not Shift, OK or a phone letter
key); a key typed into a full field (the Menu's rule: mid-text it goes in
and the last character is cut, whole characters only; kbdui's own
refuse_past_limit option refuses it; TYPE then REFUSED either way); the
events an app plays its sounds and rumble by (kbdui_feedback_next: OPEN,
FOCUS by the pointer or the D-pad, TYPE, DELETE, REFUSED, the limit's TYPE
then REFUSED, a word picked at the limit, MODE on every press of a phone pad
tab, the windows', the strip's and the dictionary's; every focus rumbles, so
the app pulses the controller that moved it); the text box's rows as the
Menu lays them out (ku_wrap.c: a line feed ends a row, a character reaching
the box's edge starts one with word wrap off too, and with it a word that
does not fit moves to the next row unless it is as wide as the box, has a
hyphen, or holds http:// or https://; a secret field's mask; the box showing
the last two rows with the caret on its row, and with WIIFMT_FONT the same
rows in the Wii's font); and the user's files (kbdui_user): the learned words
and the memo, from an older shared file once, from a cut-off save's .part,
and written only when they changed.

Everything but the pixels runs here (tests/host/kbdui_host/main.c on the
library's pure files, lytgx's tree and sdk/kbd). Small layouts made here
stand in for the Wii's; set LYTGX_MENU_U8 to the unpacked sofkeybd archive
(the Wii Menu's layout/common/sofkeybd.ash after ASH0, a U8 file) to also run
the real keyboard: the places tests/wii/wii_kbdtest.py steers to, its
steer_key run on the D-pad's moves from every button to each of them, the
symbols window's modality, the lit tab, the strip and the drawing order. The
file belongs to Nintendo and stays outside the repository. The look itself
is checked on a Wii with tests/wii/wii_kbdtest.py."""

import hashlib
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
import wii_kbdtest  # noqa: E402

CC = test_cdblog.CC
SDK = root / "sdk"
MENU_U8 = os.environ.get("LYTGX_MENU_U8")
REAL = unittest.skipUnless(MENU_U8 and os.path.exists(MENU_U8), "LYTGX_MENU_U8 not set")

# The library's pure files: everything but ku_gx.c and ku_files.c (libogc).
PURE = ["ku_core", "ku_controls", "ku_config", "ku_memo", "ku_anim", "ku_focus", "ku_place", "ku_bg", "ku_textbox", "ku_wrap",
        "ku_letter", "ku_qwerty", "ku_phone",
        "ku_symbols", "ku_strip", "ku_toolbar", "ku_bigbox", "ku_dict", "ku_feedback", "ku_user"]
LAYOUTS = ["fs_VK_bg_a", "fs_VK_textBox_a", "fs_VK_ascii_keytop_a", "fs_VK_cellPhone_a", "fs_signWindow_a",
           "fs_VK_predictInput_a", "fs_VK_toolbar_a", "fs_prdicSelWidw_a", "fs_VK_textBox_b"]
PART_TEXTBOX, PART_QWERTY, PART_PHONE, PART_SYMBOLS, PART_STRIP, PART_TOOLBAR, PART_DICT, PART_BIGBOX = \
    1, 2, 3, 4, 5, 6, 7, 8   # KBDUI_PART_*
PART_BG = 0
PART_LETTER, PART_PHOTO_LETTER = 9, 10   # my_Memo_a, my_LetterL

# The dictionaries (KBDUI_DICT_*): the US group's three, then the EU group's six; their toggles in
# fs_prdicSelWidw_a and what the toggles say.
DICTS = ["US_US", "US_Fre", "US_Spa", "EU_UK", "EU_Ger", "EU_Fre", "EU_Spa", "EU_Ita", "EU_Dut"]
CAPTIONS = ["English", "Français", "Español", "English", "Deutsch", "Français", "Español", "Italiano", "Nederlands"]
US_ALL, EU_ALL = 0b111, 0b111111000
# At 16:9 a location-adjusted pane is this much as wide in the plane as at 4:3 (lytgx's lg_set_aspect: the 4:3
# projection's width over the 16:9 one's, 608 / 832).
NARROW = 608 / 832
# The layouts' plane (KBDUI_W x KBDUI_H): the whole picture at either aspect.
KBDUI_W, KBDUI_H = 608.0, 456.0
# The QWERTY board's Eng button (W_USEU_prdc_lang) in the small layouts, and in the Wii's.
ENG_XY, REAL_ENG_XY = (-200, 150), (-187, 130)

# The phone pad's key centres in the real fs_VK_cellPhone_a (layout units, y down): the number entry's 1-9 in
# three columns, the 0 under the 8, backspace right of the 3; the toolbar's Quit and OK.
DIGIT_XY = {d: (-109 + 116 * ((d - 1) % 3), -41 + 53 * ((d - 1) // 3)) for d in range(1, 10)}
DIGIT_XY[0] = (7, 118)
DOT_XY = (123, 118)                               # W_CPkey_11, right of the 0 (status units, y down)
DOT_FILE_XY = (float(DOT_XY[0]), -float(DOT_XY[1]))
DELETE_XY, QUIT_XY, OK_XY = (264, -41), (-195, 185), (198, 185)
DIGIT_PANE = {d: f"W_CPkey_{d - 1:02d}" for d in range(1, 10)}
DIGIT_PANE[0] = "W_CPkey_10"
# KBDUI_PRESET_*, in order: the Wii Menu's 14 configs, then kbdui's own.
PRESET_NAMES = ["default", "letter", "photo_letter", "numeric", "normal", "normal_sign", "big", "only_qwerty",
                "only_qwerty_big", "numeric_dot", "numeric_dot_big", "big_sign", "wii_number", "predict", "mii_name",
                "pin"]
PRESETS = {name: i for i, name in enumerate(PRESET_NAMES)}
# The presets the tests start most: a full text keyboard with prediction (the Menu's PREDICT_WITHOUT_LINEFEED,
# kbdui 0.7's TEXT, which "normal" stood for before kbdui 0.8), a letter, and the number pads.
TYPES = {"letter": PRESETS["letter"], "normal": PRESETS["predict"], "numeric": PRESETS["numeric"],
         "pin": PRESETS["pin"], "numeric_dot": PRESETS["numeric_dot"], "wii_number": PRESETS["wii_number"],
         "big": PRESETS["big"]}
BOX_NORMAL, BOX_BIG, BOX_LETTER, BOX_PHOTO_LETTER = 0, 1, 2, 3   # kbdui_box
QWERTY, SYMBOLS, PHONE, DIGITS = 0, 1, 2, 3                         # kbd_board
# The small layouts' keys (status units, y down): w right of the first focus q, the toolbar's OK.
SMALL_W, SMALL_OK = "p:0:0", "p:20:185"
# The small text box's scroll arrows (status units, y down), inside T_2l_TextBox at its right.
BOX_UP_XY, BOX_DOWN_XY = (230.0, -175.0), (230.0, -145.0)
# small_keyboard(fades=True): the arrows' fades' length (half a second), the phone pad switch (status units, y down).
FADE_FRAMES, SMALL_SWITCH = 30, (100, 185)

# The buttons tests/wii/wii_kbdtest.py steers to on each screen, with the point it steers toward (status units,
# y down): its constants where it names them, else the places its main() gives inline.
_W = wii_kbdtest
STEER_TARGETS = {
    "qwerty": [("P_key_15", _W.key_xy("t")), ("P_key_26", _W.key_xy("h")), ("P_key_13", _W.key_xy("e")),
               ("W_USEU_Chng_sign", (186, 129)), ("P_kyChng_CP", (32, 184)), (_W.ENG, _W.ENG_XY),
               (_W.OK_BUTTON, _W.OK_XY)],
    "phone": [("W_ChngTag_02", (-235, 65)), ("W_ChngTag_03", (-235, 118)), ("W_ChngTag_00", (-235, -41)),
              ("W_CPkey_04", _W.DIGIT_XY[5]), ("W_othersBT_EU", (123, 118)), ("P_kyChng_QWERTY", (-32, 184))],
    "words": [(_W.STRIP_WORD, _W.STRIP_WORD_XY)],
    "symbols": [("P_SGNkey_close", (160, 105)), ("P_SGNkey_next", (-107, 168))],
    "dict": [(_W.US_FRENCH, _W.US_FRENCH_XY), (_W.US_ENGLISH, _W.US_ENGLISH_XY)],
    "digits": [(_W.DIGIT_PANE[d], _W.DIGIT_XY[d]) for d in range(10)],
}
STATES = ["hidden", "appearing", "visible", "disappearing", "hidden_after"]

STATE_RE = re.compile(r"^(\S+) -> (-?\d+) state (\d) focus (\S+) (\S+) (\S+) ch (\S+) board (\d) shift (\d) mode (\d) "
                      r"page (\d+) predict (\d) anims (\d+) (\d+) modal (-?\d+) buttons (\d+) ok (\d) dict (-?\d+) "
                      r"cursor (\d+) layer (\d) text \"(.*)\" cands (.*)$")
ITEM_RE = re.compile(r"^item (\S+) (\S+) (-?\d+) (\d) (\S+) (\S+) (\S+) (\S+) (\S+) ([0-9a-f]{8}) ([0-9a-f]{8}) "
                     r"(-?\d+),(-?\d+),(-?\d+),(-?\d+) clip (\S+) (\S+) (\S+) (\S+) \"(.*)\"$")


def text_pane(font_w, font_h):
    """A txt1 pane's body with no text of its own, centred, at a font size of font_w x font_h."""
    return struct.pack(">HHHHBBxxI", 0, 0, 0, 0, 4, 1, 116) + struct.pack(">IIffff", 0, 0, font_w, font_h, 0.0, 0.0)


def layout(panes):
    """A layout of null panes under the root: [(name, (x, y) in file units, y up, (w, h))]; a bnd1 for B_ names,
    and a text pane for an entry with a font size after the size: (name, at, size, font_w, font_h)."""
    secs = [b"lyt1" + struct.pack(">IB3xff", 20, 1, 608.0, 456.0), test_wiifmt.pane(b"pan1", "RootPane"),
            b"pas1" + struct.pack(">I", 8)]
    for name, at, size, *text in panes:
        tag = b"bnd1" if name.startswith("B_") else b"txt1" if text else b"pan1"
        secs.append(test_wiifmt.pane(tag, name, text_pane(*text) if text else b"", at=at, size=size))
    secs.append(b"pae1" + struct.pack(">I", 8))
    out = b"RLYT" + struct.pack(">HHIHH", 0xFEFF, 8, 0, 16, len(secs)) + b"".join(secs)
    return out[:8] + struct.pack(">I", len(out)) + out[12:]


def small_keyboard(text_box=False, fades=False):
    """The seven layouts, empty but for a 3 x 3 grid of QWERTY keys 40 apart round the middle (P_key_00-02 the
    digits' row, 11-13 q w e, 21-23 a s d) and B_key_13 apart from its key, at x 200, so the pointer shows which
    pane it tests. text_box: the normal text box has its text pane, T_2l_TextBox, at the Wii's size (488 x 76,
    a font 32 x 37: two rows), for word wrap, and its scroll arrows inside it at the right (BOX_UP_XY,
    BOX_DOWN_XY). fades: also the arrows' Fade_IN and Fade_OUT (FADE_FRAMES each, on P_txtScrll_UP, the family
    entry both arrows play) and the toolbar's phone pad switch P_kyChng_CP at SMALL_SWITCH."""
    files = {f"arc/blyt/{n}.brlyt": layout([]) for n in LAYOUTS}
    if fades:
        fade = test_wiifmt.brlan(FADE_FRAMES).replace(b"P_pic".ljust(20, b"\0"), b"P_txtScrll_UP".ljust(20, b"\0"))
        files.update({f"arc/anim/fs_VK_textBox_a_{f}.brlan": fade for f in ("Fade_IN", "Fade_OUT")})
    if text_box:
        files["arc/blyt/fs_VK_textBox_a.brlyt"] = layout([
            ("T_2l_TextBox", (0.0, 160.0), (488.0, 76.0), 32.0, 37.0),
            ("P_txtScrll_UP", (BOX_UP_XY[0], -BOX_UP_XY[1]), (20.0, 20.0)),
            ("P_txtScrll_DOWN", (BOX_DOWN_XY[0], -BOX_DOWN_XY[1]), (20.0, 20.0))])
    keys = []
    for row, first in enumerate((0, 11, 21)):
        for col in range(3):
            keys.append((f"P_key_{first + col:02d}", (-40.0 + 40 * col, 40.0 - 40 * row), (36.0, 36.0)))
    keys.append(("B_key_13", (200.0, 0.0), (36.0, 36.0)))
    # The Eng button, down at the left, away from the grid's D-pad walks.
    keys += [("W_USEU_prdc_lang", (ENG_XY[0], -ENG_XY[1]), (60.0, 30.0)), ("T_USEU_prdc_lang", (0.0, 0.0), (10.0, 10.0))]
    # Enter, down at the right, as far from the grid.
    keys.append(("P_key_LF", (-ENG_XY[0], -ENG_XY[1]), (60.0, 30.0)))
    files["arc/blyt/fs_VK_ascii_keytop_a.brlyt"] = layout(keys)
    # The dictionary dialog: the title, both groups' toggles where the real file has them (file units, y up), each
    # with its B_ pane and caption, and the group panes.
    dialog = [("N_PRDCkeytop_all", (0.0, 0.0), (64.0, 64.0)), ("T_PRDC_title", (0.0, 50.0), (480.0, 48.0)),
              ("N_PRDCkey_US", (0.0, 0.0), (64.0, 64.0)), ("N_PRDCkey_EU", (0.0, 0.0), (64.0, 64.0))]
    places = {"US_US": (-180, -85), "US_Fre": (0, -85), "US_Spa": (179, -85), "EU_UK": (-179, -39), "EU_Ger": (0, -39),
              "EU_Fre": (179, -39), "EU_Spa": (-179, -136), "EU_Ita": (0, -136), "EU_Dut": (179, -136)}
    for name, (x, y) in places.items():
        dialog += [(f"{p}_PRDC_{name}", (float(x), float(y)), (160.0, 80.0)) for p in ("P", "B", "T")]
    files["arc/blyt/fs_prdicSelWidw_a.brlyt"] = layout(dialog)
    # The number entry: the phone pad's keys where the real file has them (file units, y up), the number box's
    # group and text, the toolbar's buttons and labels (left of the QWERTY grid's right column, so the D-pad
    # tests above never step onto them).
    pad = [(f"W_CPkey_{i:02d}", (x, -y), (116.0, 54.0)) for i, (x, y) in
           enumerate(DIGIT_XY[d] for d in (1, 2, 3, 4, 5, 6, 7, 8, 9))]
    pad += [("W_CPkey_10", (7.0, -118.0), (116.0, 54.0)), ("W_CPkey_DELETE", (264.0, 41.0), (116.0, 54.0))]
    # The dot key right of the 0 (shown only for a field with the dot option).
    pad += [("W_CPkey_11", DOT_FILE_XY, (116.0, 54.0))]
    pad += [(f"T_CPkey_{i:02d}", (0.0, 0.0), (10.0, 10.0)) for i in range(12)]
    files["arc/blyt/fs_VK_cellPhone_a.brlyt"] = layout(pad)
    files["arc/blyt/fs_VK_textBox_b.brlyt"] = layout([("N_TextBox", (0.0, 180.0), (8.0, 8.0)),
                                                      ("T_2l_TextBox", (0.0, 126.0), (472.0, 60.0), 47.0, 57.0),
                                                      ("N_separateBarAll", (0.0, 126.0), (8.0, 8.0))])
    toolbar = [("P_BT_cancel", (-60.0, -185.0), (60.0, 52.0)), ("T_BT_cancel", (-60.0, -185.0), (60.0, 30.0)),
               ("P_BT_confirm", (20.0, -185.0), (60.0, 52.0)), ("T_BT_confirm", (20.0, -185.0), (60.0, 30.0))]
    if fades:
        toolbar.append(("P_kyChng_CP", (float(SMALL_SWITCH[0]), -float(SMALL_SWITCH[1])), (60.0, 52.0)))
    files["arc/blyt/fs_VK_toolbar_a.brlyt"] = layout(toolbar)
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
        cls.boxed = cls.dir / "boxed.u8"
        cls.boxed.write_bytes(small_keyboard(text_box=True))

    @classmethod
    def tearDownClass(cls):
        cls.tmp.cleanup()

    def host(self, *args):
        r = subprocess.run([str(self.exe), *map(str, args)], capture_output=True, text=True, encoding="utf-8",
                           errors="replace", timeout=60)
        self.assertNotIn("AddressSanitizer", r.stderr)
        self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
        return r.stdout

    def run_kbd(self, arc, *tokens, wide=False):
        """kbdui_host run: a list of steps, each a dict of the state after a token; scenes under "scene". wide: a
        16:9 console (the widescreen rule), else 4:3."""
        steps, items, hold = [], [], None
        for line in self.host("run", arc, *(["aspect:16x9"] if wide else []), *tokens).splitlines():
            m = STATE_RE.match(line)
            if m:
                g = m.groups()
                steps.append({"token": g[0], "ret": int(g[1]), "state": STATES[int(g[2])], "focus": g[3],
                              "x": float(g[4]), "y": float(g[5]), "ch": g[6], "board": int(g[7]), "shift": int(g[8]),
                              "mode": int(g[9]), "page": int(g[10]), "predict": int(g[11]), "running": int(g[12]),
                              "done": int(g[13]), "modal": int(g[14]), "buttons": int(g[15]), "ok": int(g[16]),
                              "dict": int(g[17]), "cursor": int(g[18]), "layer": int(g[19]), "text": g[20],
                              "cands": [] if g[21] == "-" else g[21].split(","),
                              "scene": items, "hold": hold})
                items, hold = [], None
                continue
            if line.startswith("strip ") and steps:
                # "strip" adds no step: the line goes on the step before, as "strip" (None when there is none)
                v = line.split()[1:]
                steps[-1]["strip"] = None if v == ["-"] else \
                    {k: (float(x) if k == "offset" else int(x)) for k, x in zip(v[::2], v[1::2])}
                continue
            if line.startswith("hold "):
                # the hold's own step follows: its frames and the frames at which a scroll started
                v = line.split()
                hold = {"frames": int(v[1]), "starts": [] if v[3] == "-" else [int(f) for f in v[3].split(",")]}
                continue
            m = ITEM_RE.match(line)
            if m:
                g = m.groups()
                items.append({"part": g[0], "pane": g[1], "kind": int(g[2]), "fill": int(g[3]),
                              "rect": tuple(map(float, g[4:8])), "alpha": float(g[8]), "vtx": g[9], "tint": g[10],
                              "white": tuple(map(int, g[11:15])), "clip": tuple(map(float, g[15:19])),
                              "text": g[19]})
            elif line.startswith("scene") and steps:
                steps[-1]["scene"] = items
                items = []
        return steps

    # ---- configs and the animation table ----

    @staticmethod
    def options_of(words):
        """kbdui_host's "KEY=VAL ..." words as a dict of ints (cancel stays a string)."""
        return {k: (v if k == "cancel" else int(v, 16) if k in ("parts", "boards") else int(v))
                for k, v in (w.split("=", 1) for w in words)}

    def presets(self):
        """Every preset's effective options and config (kbdui_host presets): {name: (menu, options)}."""
        out = {}
        for line in self.host("presets").splitlines():
            _, name, menu, *words = line.split()
            out[name] = (menu, self.options_of(words))
        return out

    # The Wii Menu's configs, one row each of the table of every member each sets (the keyboard research's
    # big_text_and_configs_2026-11-30.md, section 3): the box (a, b, the letter boxes), QWERTY first (1) or the
    # number pad (0), the board switch, the Cancel caption, line feed, the dictionary and symbols buttons, the
    # strip, the dot key, word wrap (US/EU), Right types a space, the separator bars, and the limits it sets (the
    # letters' alone: every other field's come from its caller, the Wii Number's 16 / 2 too).
    MENU_CONFIGS = {
        #                 Menu name                                    box first sw cancel LF dict sym strip dot wrap right bars limit rows
        "default": ("DEFAULT", BOX_NORMAL, 1, 1, "Quit", 1, 1, 1, 1, 0, 1, 0, 0, 0, 0),
        "letter": ("LETTER", BOX_LETTER, -1, 1, "Back", 1, 1, 1, 1, 0, 1, 1, 0, 256, 16),
        "photo_letter": ("PHOTO_LETTER", BOX_PHOTO_LETTER, -1, 1, "Back", 1, 1, 1, 1, 0, 1, 1, 0, 256, 16),
        "numeric": ("NUMERIC", BOX_BIG, 0, 0, "Quit", 0, 0, 0, 0, 0, 0, 0, 0, 0, 0),
        "normal": ("NORMAL_WITHOUT_LINEFEED", BOX_NORMAL, 1, 1, "Quit", 0, 0, 0, 0, 0, 0, 0, 0, 0, 0),
        "normal_sign": ("NORMAL_WITHOUT_LINEFEED_WITH_SIGN", BOX_NORMAL, 1, 1, "Quit", 0, 0, 1, 0, 0, 0, 0, 0, 0, 0),
        "big": ("NORMAL_BIGTEXT_WITHOUT_LINEFEED", BOX_BIG, 1, 1, "Quit", 0, 0, 0, 0, 0, 0, 0, 0, 0, 0),
        "only_qwerty": ("ONLY_QWERTY_WITHOUT_LINEFEED_AND_SIGN", BOX_NORMAL, 1, 0, "Quit", 0, 0, 0, 0, 0, 0, 0, 0, 0,
                        0),
        "only_qwerty_big": ("ONLY_QWERTY_BIGTEXT_WITHOUT_LINEFEED_AND_SIGN", BOX_BIG, 1, 0, "Quit", 0, 0, 0, 0, 0, 0, 0,
                            0, 0, 0),
        "numeric_dot": ("NUMERIC_WITH_DOT", BOX_BIG, 0, 0, "Quit", 0, 0, 0, 0, 1, 0, 0, 0, 0, 0),
        "numeric_dot_big": ("NUMERIC_BIGTEXT_WITH_DOT", BOX_BIG, 0, 0, "Quit", 0, 0, 0, 0, 1, 0, 0, 0, 0, 0),
        "big_sign": ("NORMAL_BIGTEXT_WITHOUT_LINEFEED_WITH_SIGN", BOX_BIG, 1, 1, "Quit", 0, 0, 1, 0, 0, 0, 0, 0, 0, 0),
        "wii_number": ("NUMERIC_WITH_SEPERATOR", BOX_BIG, 0, 0, "Quit", 0, 0, 0, 0, 0, 0, 0, 1, 0, 0),
        "predict": ("PREDICT_WITHOUT_LINEFEED", BOX_NORMAL, 1, 1, "Quit", 0, 1, 1, 1, 0, 1, 0, 0, 0, 0),
    }

    def test_presets_mirror_the_menus_configs(self):
        """Each of the Wii Menu's 14 configs is a preset whose options are that config's row: one check per row."""
        got = self.presets()
        self.assertEqual(list(got), PRESET_NAMES, "the presets, in KBDUI_PRESET_* order")
        for name, (menu, box, qwerty, switch, cancel, lf, dic, sym, strip, dot, wrap, right, bars, limit, rows) in \
                self.MENU_CONFIGS.items():
            with self.subTest(preset=name):
                m, o = got[name]
                self.assertEqual(m, menu)
                # QWERTY first: the text base on QWERTY (1), or on the board the user left (-1, the letters'
                # reflectSaveData); 0: the number pad, on the digits board alone.
                first = {1: (0, QWERTY), -1: (0, -1), 0: (1, DIGITS)}[qwerty]
                self.assertEqual((o["base"], o["first"]), first)
                self.assertEqual((o["box"], o["switch"], o["cancel"], o["linefeed"]), (box, switch, cancel, lf))
                self.assertEqual((o["dict"], o["symbols"], o["predict"], o["dot"], o["wrap"], o["right"], o["bars"]),
                                 (dic, sym, strip, dot, wrap, right, bars))
                self.assertEqual((o["limit"], o["rows"]), (limit, rows))
                # The config: the box's part, the number pad's digits board alone, the strip and Eng with prediction.
                self.assertEqual(o["parts"] >> PART_BIGBOX & 1, int(box == BOX_BIG))
                self.assertEqual(o["parts"] >> PART_TEXTBOX & 1, int(box == BOX_NORMAL))
                # the letters' paper: my_Memo_a (configLetter) and my_LetterL (configPhotoLetter)
                self.assertEqual((o["parts"] >> PART_LETTER & 1, o["parts"] >> PART_PHOTO_LETTER & 1),
                                 (int(box == BOX_LETTER), int(box == BOX_PHOTO_LETTER)))
                self.assertEqual((o["parts"] >> PART_STRIP & 1, o["parts"] >> PART_DICT & 1), (strip, dic))
                self.assertEqual(o["parts"] >> PART_SYMBOLS & 1, sym)
                boards = 1 << DIGITS if qwerty == 0 else \
                    1 << QWERTY | (1 << PHONE if switch else 0) | (1 << SYMBOLS if sym else 0)
                self.assertEqual((o["boards"], o["digits"], o["saved"]), (boards, int(qwerty == 0), int(qwerty == -1)))

    def test_presets_of_our_own(self):
        """kbdui's own: a Mii's name (the symbols, no prediction, 10 characters on one line) and the parental PIN
        (NUMERIC, secret, 4 digits); neither names a Menu config."""
        got = self.presets()
        menu, mii = got["mii_name"]
        self.assertEqual((menu, mii["base"], mii["symbols"], mii["predict"], mii["limit"], mii["rows"]),
                         ("-", 0, 1, 0, 10, 1))
        menu, pin = got["pin"]
        self.assertEqual((menu, pin["base"], pin["box"], pin["secret"], pin["predict"], pin["limit"], pin["rows"]),
                         ("-", 1, BOX_BIG, 1, 0, 4, 1))

    def test_options_override_a_preset(self):
        """A caller's change after the preset wins where it means something, and the effective options drop what
        the base or the other options rule out: a number pad has no other board nor prediction; the dot only on a
        number pad; the bars only in the big box; one row turns wrap off; a secret field predicts nothing; the saved
        board only with the board switch."""
        def opts(preset, *kv):
            words = self.host("options", PRESETS[preset], *kv).split()
            self.assertEqual(words[0], "options")
            return self.options_of(words[1:])
        self.assertEqual(opts("predict", "learn=0")["learn"], 0)
        self.assertEqual(opts("predict", "linefeed=1")["linefeed"], 1)
        self.assertEqual(opts("predict", "limit=12", "rows=1")["wrap"], 0, "one row: no wrap")
        self.assertEqual(opts("numeric", "dot=1")["dot"], 1)
        self.assertEqual(opts("predict", "dot=1")["dot"], 0, "the dot key is the number pad's")
        self.assertEqual(opts("numeric", "switch=1", "predict=1", "first=0")["switch"], 0, "a number pad, alone")
        self.assertEqual(opts("numeric", "switch=1", "predict=1", "first=0")["first"], DIGITS)
        self.assertEqual(opts("predict", "bars=1")["bars"], 0, "the bars are the big box's")
        self.assertEqual(opts("predict", "box=1", "bars=1")["bars"], 1)
        s = opts("predict", "secret=1")
        self.assertEqual((s["predict"], s["dict"], s["learn"], s["parts"] >> PART_STRIP & 1), (0, 0, 0, 0))
        self.assertEqual(opts("only_qwerty", "first=-1")["first"], QWERTY, "no switch: nothing saved to open on")
        self.assertEqual(opts("predict", "first=-1")["saved"], 1)
        self.assertEqual(opts("predict", "cancel=Back")["cancel"], "Back")
        self.assertEqual(self.host("options", 0, "base=2"), "options error -2\n", "an unknown base")
        self.assertEqual(self.host("options", 0, "box=4"), "options error -2\n", "an unknown box")

    def test_states_play_the_files_animations(self):
        table, machine = {}, {}
        for line in self.host("kinds").splitlines():
            kind, state, file, m = line.split()
            table[kind, state] = file
            machine[kind] = m
        self.assertEqual(table["qwerty_key", "focus_in"], "fs_VK_ascii_keytop_a_Focus-IN")
        self.assertEqual(table["qwerty_key", "normal"], "fs_VK_ascii_keytop_a_normal")
        self.assertEqual(table["phone_key", "pushed"], "fs_VK_cellPhone_a_Pushed")
        # the lit tab is toggle-ON, white; normal_toggle-ON would keep the teal
        self.assertEqual(table["phone_tab", "toggle_on"], "fs_VK_cellPhone_a_toggle-ON")
        self.assertEqual(table["sign_key", "focus_in"], "fs_signWindow_a_SGN_Focus-IN")
        self.assertEqual(table["strip_word", "focus_in"], "fs_VK_predictInput_a_Foucus_IN")   # the file's spelling
        self.assertEqual(table["strip_word", "pushed"], "-", "picking a word plays nothing")
        self.assertEqual(table["tool_switch", "focus_out"], "fs_VK_toolbar_a_Focus-OUT")
        # Every kind's Roll-over is its layout's one-shot *_Roll_over (u8_list_00000097.txt, sofkeybd.ash).
        roll = {"qwerty_key": "fs_VK_ascii_keytop_a_Roll_over", "qwerty_fn": "fs_VK_ascii_keytop_a_Roll_over",
                "phone_key": "fs_VK_cellPhone_a_Roll_over", "phone_fn": "fs_VK_cellPhone_a_Roll_over",
                "phone_tab": "fs_VK_cellPhone_a_Roll_over", "sign_key": "fs_signWindow_a_SGN_Roll_over",
                "strip_word": "fs_VK_predictInput_a_Roll_over", "strip_button": "fs_VK_predictInput_a_Roll_over",
                "tool_button": "fs_VK_toolbar_a_Roll_over", "tool_switch": "fs_VK_toolbar_a_Roll_over",
                "dict_plate": "fs_prdicSelWidw_a_PRDC_Roll_over", "qwerty_toggle": "fs_VK_ascii_keytop_a_Roll_over",
                "box_arrow": "fs_VK_textBox_a_Roll_over", "memo_arrow": "my_Memo_a_Roll_over",
                "letter_arrow": "my_LetterL_Roll_over"}
        self.assertEqual({k: table[k, "roll_over"] for k in machine}, roll)
        # The text box's arrows: inputform's NormalButtonAnmPane, animations 0 to 7 of fs_VK_textBox_a (the file's
        # "Foucus_IN"), and the letters' the same of my_Memo_a and my_LetterL; no other kind fades.
        arrows = {"box_arrow": "fs_VK_textBox_a_", "memo_arrow": "my_Memo_a_", "letter_arrow": "my_LetterL_"}
        self.assertEqual({k for k, m in machine.items() if m == "arrow"}, set(arrows))
        for kind, txt in arrows.items():
            self.assertEqual([table[kind, s] for s in ("normal", "focus_in", "focus_out", "pushed", "fade_in",
                                                       "fade_out", "off", "toggle_on")],
                             [txt + "normal", txt + "Foucus_IN", txt + "Focus-OUT", txt + "Pushed", txt + "Fade_IN",
                              txt + "Fade_OUT", txt + "Off", "-"])
        self.assertTrue(all(table[k, s] == "-" for k in machine if k not in arrows
                            for s in ("fade_in", "fade_out", "off")))
        self.assertEqual({k for k, m in machine.items() if m == "toggle"}, {"phone_tab", "dict_plate"})
        # Shift and Caps: the Menu's ShiftCapsAnmPane, animations 0 to 6 and 8 to 11 of fs_VK_ascii_keytop_a
        self.assertEqual({k for k, m in machine.items() if m == "shift_caps"}, {"qwerty_toggle"})
        asc = "fs_VK_ascii_keytop_a_"
        self.assertEqual({s: table["qwerty_toggle", s] for s in ("toggle_on", "toggle_off", "on_focus_in", "on_focus_out",
                                                                  "on_normal", "on_pushed", "on_focus_out_off")},
                         {"toggle_on": asc + "toggle-ON", "toggle_off": asc + "toggle-OFF",
                          "on_focus_in": asc + "toggleON_Focus-IN", "on_focus_out": asc + "toggleON_Focus-OUT",
                          "on_normal": asc + "normal_toggle-ON", "on_pushed": asc + "toggleON_Pushed",
                          "on_focus_out_off": asc + "toggleON_Focus-OUT"})
        # the other kinds have nothing for the Shift and Caps states
        self.assertTrue(all(table[k, "on_normal"] == "-" for k in machine if k != "qwerty_toggle"))

    def seq(self, kind, *inputs):
        return self.host("seq", kind, *inputs).split()

    def test_next_table_unchanged(self):
        """Every cell of the transition table (ku_next), each machine's every state and input, as it was before the
        table went sparse (develop 7d12c51): a change of any cell changes the hash."""
        table = self.host("table")
        self.assertEqual(len(table.splitlines()), 4 * 15, table)
        self.assertEqual(hashlib.sha256(table.encode()).hexdigest(),
                         "db4ae03d2dddebc8628940a0ca8c548c52e94cf187595c00152cf1db718107fb", table)

    def test_button_transitions(self):
        """The Menu's NormalButtonAnmPane (tiToolBar.cpp:275-320) and CandidateTextAnmPane, for every button kind."""
        for kind in ("qwerty_key", "qwerty_fn", "phone_key", "phone_fn", "sign_key", "strip_word", "strip_button",
                     "tool_button", "tool_switch"):
            with self.subTest(kind=kind):
                # pointed: Focus-IN, then Roll-over; left: Focus-OUT, then rest
                self.assertEqual(self.seq(kind, "in", "finished", "out", "finished"),
                                 ["focus_in", "roll_over", "focus_out", "normal"])
                # left while growing; pointed again while shrinking
                self.assertEqual(self.seq(kind, "in", "out", "in", "finished"),
                                 ["focus_in", "focus_out", "focus_in", "roll_over"])
                # a press from any state, again while pressed; Pushed ends in Roll-over, or Focus-OUT if left
                self.assertEqual(self.seq(kind, "press", "press", "finished", "press", "out", "finished"),
                                 ["pushed", "pushed", "roll_over", "pushed", "focus_out", "normal"])
                self.assertEqual(self.seq(kind, "in", "out", "press"), ["focus_in", "focus_out", "pushed"])
                # Roll-over waits for the pointer; at rest nothing but in or a press moves it
                self.assertEqual(self.seq(kind, "in", "finished", "finished", "in"), ["focus_in", "roll_over", "-", "-"])
                self.assertEqual(self.seq(kind, "out", "finished", "close"), ["-", "-", "-"])
                # the arrows' show and hide are nothing to a button
                self.assertEqual(self.seq(kind, "show", "hide", "in", "hide"), ["-", "-", "focus_in", "-"])

    def test_arrow_transitions(self):
        """The text box's arrows: inputform::NormalButtonAnmPane::onAnmEvent (4.3U 0x81427B64). HIDE from any state
        but Off fades out, which ends Off; SHOW from Off only fades in, which ends at rest; pointed while it fades
        in, Focus-IN; a hidden arrow (fading out or Off) cannot be pointed; otherwise the button's machine. A
        press is Pushed from any state (the press path sends none to a hidden arrow); CLOSE is the button's."""
        seq = self.seq
        self.assertEqual(seq("box_arrow", "hide", "finished", "finished", "in", "out", "hide", "show", "finished"),
                         ["fade_out", "off", "-", "-", "-", "-", "fade_in", "normal"])
        self.assertEqual(seq("box_arrow", "hide", "show", "finished", "show"), ["fade_out", "-", "off", "fade_in"])
        self.assertEqual(seq("box_arrow", "hide", "finished", "show", "in", "finished", "hide", "finished"),
                         ["fade_out", "off", "fade_in", "focus_in", "roll_over", "fade_out", "off"])
        self.assertEqual(seq("box_arrow", "in", "press", "finished", "close", "finished"),
                         ["focus_in", "pushed", "roll_over", "focus_out", "normal"])
        self.assertEqual(seq("box_arrow", "hide", "hide", "press", "on", "off", "release"),
                         ["fade_out", "fade_out", "pushed", "-", "-", "-"])

    def test_toggle_transitions(self):
        """The Menu's ToggleButtonAnmPane (tiToolBar.cpp:322-373): a press counts only when the toggle is neither
        lit nor Pushed; Pushed ends lit, left or not; nothing but the part turns a lit toggle off."""
        for kind in ("phone_tab", "dict_plate"):
            with self.subTest(kind=kind):
                self.assertEqual(self.seq(kind, "in", "finished", "press", "press", "out", "finished"),
                                 ["focus_in", "roll_over", "pushed", "-", "-", "toggle_on"])
                self.assertEqual(self.seq(kind, "press", "finished", "press", "in", "out", "close"),
                                 ["pushed", "toggle_on", "-", "-", "-", "-"])
                self.assertEqual(self.seq(kind, "in", "out", "finished"), ["focus_in", "focus_out", "normal"])

    def test_close_cancels_the_focus(self):
        """OK and Cancel: what is pointed or pressed goes Focus-OUT, a pressed toggle lit (cancelStateFocusIn,
        tiToolBar.cpp:162-193)."""
        self.assertEqual(self.seq("qwerty_key", "in", "close"), ["focus_in", "focus_out"])
        self.assertEqual(self.seq("qwerty_key", "in", "finished", "close"), ["focus_in", "roll_over", "focus_out"])
        self.assertEqual(self.seq("tool_button", "press", "close"), ["pushed", "focus_out"])
        self.assertEqual(self.seq("dict_plate", "press", "close"), ["pushed", "toggle_on"])

    def test_shift_caps_transitions(self):
        """The Menu's ShiftCapsAnmPane::onAnmEvent (4.3U 0x81415f58): a press does nothing (the key's action sends on
        or off); on is Pushed when pointed, else toggleON_Focus-OUT to the lit rest; off by its own key is
        toggleON_Pushed when pointed, else Focus-OUT; release (anything else turned it off) plays toggle-OFF from the
        lit rest, Roll-over when pointed, and only changes the state while toggleON_Focus-OUT plays ("+")."""
        k = "qwerty_toggle"
        # pointed: its own key on, then off
        self.assertEqual(self.seq(k, "in", "finished", "press", "on", "finished", "off", "finished", "out", "finished"),
                         ["focus_in", "roll_over", "-", "pushed", "toggle_on", "on_pushed", "roll_over", "focus_out",
                          "normal"])
        # not pointed (B held): lit at rest; pointed and left it stays lit; then a quiet off
        self.assertEqual(self.seq(k, "on", "finished", "in", "finished", "out", "finished", "release", "finished"),
                         ["on_focus_out", "on_normal", "on_focus_in", "toggle_on", "on_focus_out", "on_normal",
                          "toggle_off", "normal"])
        # off while toggleON_Focus-OUT plays: it plays on, and ends at rest; nothing points it meanwhile
        self.assertEqual(self.seq(k, "on", "release", "in", "finished"),
                         ["on_focus_out", "+on_focus_out_off", "-", "normal"])
        # on again while lit (B going down): the animation again
        self.assertEqual(self.seq(k, "on", "finished", "on"), ["on_focus_out", "on_normal", "on_focus_out"])
        self.assertEqual(self.seq(k, "in", "on", "on"), ["focus_in", "pushed", "pushed"])
        # a quiet off while pointed and lit; off by its own key when not pointed
        self.assertEqual(self.seq(k, "in", "finished", "on", "finished", "release"),
                         ["focus_in", "roll_over", "pushed", "toggle_on", "roll_over"])
        self.assertEqual(self.seq(k, "on", "finished", "off", "finished"),
                         ["on_focus_out", "on_normal", "focus_out", "normal"])
        # OK and Cancel (cancelStateFocusIn's ShiftCaps table): a lit one goes toggleON_Focus-OUT, else Focus-OUT
        self.assertEqual(self.seq(k, "in", "on", "close"), ["focus_in", "pushed", "on_focus_out"])
        self.assertEqual(self.seq(k, "in", "on", "off", "close"), ["focus_in", "pushed", "on_pushed", "focus_out"])
        # the other machines take none of Shift's and Caps's inputs
        for kind in ("qwerty_fn", "phone_tab"):
            self.assertEqual(self.seq(kind, "on", "off", "release"), ["-", "-", "-"])

    # ---- the caller contract ----

    def test_five_states(self):
        """The appear and the disappear last 500 ms each (the Menu's 30 frames). Each token's update is 20 ms after
        the one before, a wait:MS's MS after that: the start at T, its updates at T, + 440, + 480, + 500."""
        s = self.run_kbd(self.small, "appear:1", "wait:20", f"start:{TYPES['normal']}", "wait:0", "wait:420",
                         "wait:20", "wait:0", f"start:{TYPES['normal']}", "close", "wait:440", "wait:0", "wait:0",
                         "stop", f"start:{TYPES['normal']}", "wait:500")
        self.assertEqual(s[0]["state"], "hidden", "an update before start does nothing")
        self.assertEqual((s[1]["ret"], s[1]["state"]), (0, "appearing"))
        self.assertEqual([x["state"] for x in s[2:6]], ["appearing", "appearing", "appearing", "visible"])
        self.assertEqual(s[5]["ret"] & 128, 128, "KBDUI_EV_STATE as it turns VISIBLE")
        self.assertEqual((s[6]["ret"], s[6]["state"]), (-3, "visible"), "start while in use is refused")
        # closed at the clock of the last update (T + 500): its updates at + 960, + 980, + 1000
        self.assertEqual([x["state"] for x in s[7:11]], ["disappearing", "disappearing", "disappearing",
                                                          "hidden_after"])
        self.assertEqual(s[10]["ret"] & 128, 128, "KBDUI_EV_STATE as it is gone")
        self.assertEqual(s[11]["state"], "hidden", "stop")
        self.assertEqual([x["state"] for x in s[12:]], ["appearing", "visible"])
        # kbdui_host's default (appear:0) runs each start's appear through: the keyboard is VISIBLE at once.
        s = self.run_kbd(self.small, f"start:{TYPES['normal']}", "close", "wait:20", "wait:500")
        self.assertEqual([x["state"] for x in s], ["visible", "disappearing", "disappearing", "hidden_after"])

    # ---- the appear and the disappear (the Menu's memo AppearMemoState and DisappearMemoState) ----
    #
    # 30 frames (500 ms) each: v = s(t / 500 ms), s(u) = 3u^2 - 2u^3, the shown fraction (1 - s for the disappear).
    # The parts sit 200 (1 - v) units lower (y down here) at alpha int(255 v) / 255; the toolbar's N_DOWN a third
    # of that lower, its N_UP a third higher at its own alpha; the background fades in place. At 250 ms v = 0.5.

    HALF_DROP, HALF_ALPHA = 100.0, 127 / 255

    def appear_log(self, *tokens):
        """kbdui_host's lines after the tokens, in order: ("state", state, focus, text), ("st", pane, state) and
        ("fb", [name:arg ...])."""
        got = []
        for line in self.host("run", *tokens).splitlines():
            m = STATE_RE.match(line)
            if m:
                got.append(("state", STATES[int(m.group(3))], m.group(4), m.group(21)))
            elif line.startswith("st "):
                got.append(("st", *line.split()[1:3]))
            elif line.startswith("fb"):
                got.append(("fb", [] if line == "fb -" else line.split()[1:]))
        return got

    def test_appear_takes_no_input(self):
        """While it appears no button and no pointer does anything, under either controls (kbdui_input's buttons:
        the same for a Wii Remote, a Classic Controller and a GameCube pad), and no focus is pointed (the Menu's
        Appear updateInput returns 0; its first Focus-IN is one frame after t = 30). As it turns VISIBLE the
        pointer, still over w, focuses w in that update."""
        k11, k12 = f"st:{PART_QWERTY}:P_key_11", f"st:{PART_QWERTY}:P_key_12"
        for controls in (0, 1):
            got = self.appear_log(self.small, "appear:1", f"controls:{controls}", f"start:{TYPES['normal']}", "fb",
                                  "a", "r", "2", "-", "b", SMALL_W, "a", k11, k12, "fb", "wait:380", k12, "fb")
            states = [g for g in got if g[0] == "state"]
            self.assertEqual({(s, f, t) for _, s, f, t in states[:-1]}, {("appearing", "P_key_11", "")}, controls)
            self.assertEqual(states[-1][1:], ("visible", "P_key_12", ""), controls)
            sts = [g[1:] for g in got if g[0] == "st"]
            # pointed at last (the small layouts have no Focus-IN file: it ends at once, in Roll-over)
            self.assertEqual(sts, [("P_key_11", "normal"), ("P_key_12", "normal"), ("P_key_12", "roll_over")],
                             controls)
            fbs = [g[1] for g in got if g[0] == "fb"]
            self.assertEqual(fbs[1], [], f"nothing typed, pressed or focused while it appears ({controls})")
            self.assertNotIn("type:0", fbs[2], controls)

    def test_close_while_appearing_turns_back_from_where_it_is(self):
        """kbdui_close during the appear (kbdui's own case: the Menu's appear takes no OK): the disappear starts
        at the pose the appear reached and lasts as long as the appear had run (150 ms here)."""
        cut = [g for g in self.appear_log(self.small, "appear:1", f"start:{TYPES['normal']}", "wait:150", "close",
                                          "wait:0", "wait:90", "wait:0") if g[0] == "state"]
        # the close at T + 150 (the last update's clock): its updates at T + 170, + 280, + 300
        self.assertEqual([g[1] for g in cut], ["appearing", "appearing", "disappearing", "disappearing",
                                                "disappearing", "hidden_after"])

    def test_caret_moves_and_fades_with_the_box(self):
        """The caret is no pane of the layout: it follows the box down and takes the fade on its own."""
        def caret(*tokens):
            scene = self.run_kbd(self.small, *tokens, "scene")[-1]["scene"]
            return [it for it in scene if it["pane"] == "(caret)"][0]
        rest = caret(f"start:{TYPES['big']}:0:ab", "wait:20")
        half = caret("appear:1", f"start:{TYPES['big']}:0:ab", "wait:250")
        self.assertEqual((rest["tint"], half["tint"]), ("c8203cff", "c8203c7f"))
        self.assertAlmostEqual(half["rect"][1], rest["rect"][1] + self.HALF_DROP, delta=0.006)
        self.assertEqual((half["rect"][0], half["rect"][2:]), (rest["rect"][0], rest["rect"][2:]))

    def real_items(self, *tokens, wide=False):
        """The last step's scene on the Wii's files: {(part, pane): item}."""
        steps = self.run_kbd(MENU_U8, *tokens, "scene", wide=wide)
        return {(it["part"], it["pane"]): it for it in steps[-1]["scene"]}

    # ---- the letter boxes: the Message Board's paper (ku_letter.c) ----

    # Six rows of 41 on the paper with the stand-in advance (10 a code point in a pane 413 wide: 41 fit).
    SIX = " ".join(c * 40 for c in "abcdef")

    def letter_scene(self, box, *tokens, arc=None):
        """The last step's scene items of a letter box's start with the stand-in advance and the tokens: a list (a
        repeated pane is there once per copy)."""
        kind = "letter" if box == BOX_LETTER else "photo_letter"
        initial = tokens[0].replace(" ", "%20")   # a token with no space: the status line's
        steps = self.run_kbd(arc or MENU_U8, "advance:fake", "controls:1", f"preset:{PRESETS[kind]}:{initial}",
                             *tokens[1:], "scene")
        return steps[-1]["scene"]

    def test_letter_box_without_its_layout_is_the_normal_box(self):
        """Art without my_Memo_a and my_LetterL (the small layouts) still opens the letters: in the normal box."""
        for kind in ("letter", "photo_letter"):
            steps = self.run_kbd(self.small, f"preset:{PRESETS[kind]}:hi", "scene")
            self.assertEqual(steps[-1]["state"], "visible")
            parts = {it["part"] for it in steps[-1]["scene"]}
            self.assertNotIn(kind, parts)
            self.assertEqual(self.text_of_arc(self.boxed, PART_TEXTBOX, "T_2l_TextBox", f"preset:{PRESETS[kind]}:hi"),
                             "hi")

    @REAL
    def test_real_letter_paper_grows_with_the_rows(self):
        """The memo (my_Memo_a) and the photo letter (my_LetterL) in place of the text box: the paper at _MailIn's
        end with the board's arrows, the Mii, the header text and the photo hidden; the ruled body once a row (the
        memo, 42 apart) or once per 4 rows (the letter, 168), never shorter than 4 rows, the footer under the last;
        the text 0x141414, every row of it on the paper."""
        for box, body, step, per in ((BOX_LETTER, "Body_s", 42.0, 1), (BOX_PHOTO_LETTER, "LetterE", 168.0, 4)):
            part = "letter" if box == BOX_LETTER else "photo_letter"
            for text, rows in (("", 4), ("hi", 4), (self.SIX, 6)):
                items = self.letter_scene(box, text)
                parts = {it["part"] for it in items}
                self.assertIn(part, parts)
                self.assertNotIn("textbox", parts)
                names = [it["pane"] for it in items if it["part"] == part]
                for gone in ("ArwR", "ArwL", "Nigaoe", "T_Nigaoe", "T_Header", "Pic", "MaskReply", "T_Letter"):
                    self.assertNotIn(gone, names, (part, gone))
                ys = [it["rect"][1] for it in items if it["part"] == part and it["pane"] == body]
                self.assertEqual(len(ys), (rows - 1) // per + 1, (part, text))
                for a, b in zip(ys, ys[1:]):
                    self.assertAlmostEqual(b - a, step, delta=0.02)
                t = [it["tint"] for it in items if it["part"] == part and it["pane"] == "T_2l_TextBox"]
                self.assertEqual(t, ["141414ff"])
                shown = self.text_of_arc(MENU_U8, PART_LETTER if box == BOX_LETTER else PART_PHOTO_LETTER,
                                         "T_2l_TextBox", "advance:fake", f"preset:{PRESETS[part]}:{text}")
                self.assertEqual(shown.count("\\n"), rows - 1 if text == self.SIX else 0, "every row on the paper")

    @REAL
    def test_real_letter_past_32_rows_shows_the_band(self):
        """kbdui puts 32 rows of a letter in its pane (ku_textbox.c's DRAW_LINES): a letter of 40 rows (prefilled
        past its limit) puts in the 32 around the band, the first 32 at the start (the window at the top), the last
        ones once the band has gone to the caret at the end."""
        text = "%0A".join(f"r{i:02d}" for i in range(40))
        start = ["advance:fake", "controls:1", f"preset:{PRESETS['letter']}:{text}", "wait:20"]
        for tokens, ends in (([], ["r30", "r31"]), (["l", "wait:400"], ["r38", "r39"])):
            lines = self.text_of_arc(MENU_U8, PART_LETTER, "T_2l_TextBox", *start, *tokens).split("\\n")
            self.assertLessEqual(len(lines), 32, tokens)
            self.assertEqual(lines[-2:], ends, tokens)

    @REAL
    def test_real_letter_slides_up_without_a_fade(self):
        """The appear: the paper's root rises from 0 to 145 (memo) or 151 (photo letter) units as a smoothstep over
        30 frames, its alpha never faded; the keyboard's other parts drop and fade as for any field."""
        for box, rise, pane in ((BOX_LETTER, 145.0, "Body_s"), (BOX_PHOTO_LETTER, 151.0, "LetterE")):
            part = "letter" if box == BOX_LETTER else "photo_letter"

            def first(*tokens):
                items = self.letter_scene(box, "", *tokens)
                return [it for it in items if it["part"] == part and it["pane"] == pane][0]

            kind = "letter" if box == BOX_LETTER else "photo_letter"
            steps = self.run_kbd(MENU_U8, "advance:fake", "appear:1", f"preset:{PRESETS[kind]}:", "scene")
            t0 = [it for it in steps[-1]["scene"] if it["part"] == part and it["pane"] == pane][0]
            steps = self.run_kbd(MENU_U8, "advance:fake", "appear:1", f"preset:{PRESETS[kind]}:", "wait:250", "scene")
            half = [it for it in steps[-1]["scene"] if it["part"] == part and it["pane"] == pane][0]
            rest = first()
            self.assertAlmostEqual(t0["rect"][1] - rest["rect"][1], rise, delta=0.02)
            self.assertAlmostEqual(t0["rect"][1] - half["rect"][1], rise / 2, delta=0.02)
            self.assertEqual((t0["alpha"], half["alpha"], rest["alpha"]), (rest["alpha"],) * 3)

    @REAL
    def test_real_letter_window_scrolls_the_paper(self):
        """The window is a band of two rows (memo::InputForm in edit mode): the caret moved to the last of six rows
        brings it down 4 whole rows (168), as the text box's auto scroll does, and the whole paper moves up 168
        under the band; the arrows show rows above, none below (the down arrow, shown at the start, fades out)."""
        for box, pane in ((BOX_LETTER, "Body_s"), (BOX_PHOTO_LETTER, "LetterE")):
            kind = "letter" if box == BOX_LETTER else "photo_letter"
            part = PART_LETTER if box == BOX_LETTER else PART_PHOTO_LETTER
            start = ["controls:1", f"preset:{PRESETS[kind]}:{self.SIX}", "wait:20"]
            b = self.box("advance:fake", *start, "box", "l", "wait:400", "box", arc=MENU_U8)
            self.assertEqual((b[0]["rows"], b[0]["held"], b[0]["scroll"], b[0]["down"]), (6, 2, 0.0, 1))
            self.assertEqual((b[1]["scroll"], b[1]["first"], b[1]["up"], b[1]["down"]), (168.0, 4, 1, 0))
            ys = []
            for tokens in ([], ["l", "wait:400"]):
                items = self.run_kbd(MENU_U8, "advance:fake", *start, *tokens, "scene")[-1]["scene"]
                ys.append([it["rect"][1] for it in items if it["pane"] == pane])
            self.assertAlmostEqual(ys[0][0] - ys[1][0], 168.0, delta=0.02)
            st = self.host("run", MENU_U8, "advance:fake", *start, "l", "wait:400", f"st:{part}:P_txtScrll_UP",
                           f"st:{part}:P_txtScrll_DOWN")
            # the text box's arrows' machine: shown fades in, hidden fades out (and stays at the end)
            self.assertIn("st P_txtScrll_UP fade_in", st)
            self.assertIn("st P_txtScrll_DOWN fade_out", st)

    @REAL
    def test_real_letter_hint_until_edited(self):
        """T_TouchLetter shows the setting's hint over an empty paper until the first edit (the Menu's mbEdited);
        deleting the text again does not bring it back."""
        for kind in ("letter", "photo_letter"):
            part = PART_LETTER if kind == "letter" else PART_PHOTO_LETTER
            start = ["advance:fake", "hint:Touch here", f"preset:{PRESETS[kind]}:"]
            self.assertEqual(self.text_of_arc(MENU_U8, part, "T_TouchLetter", *start), "Touch here")
            out = self.host("run", MENU_U8, *start, "p:-200:-20", "a", "wait:20", f"shown:{part}:T_TouchLetter")
            self.assertIn("shown T_TouchLetter 0", out)

    @REAL
    @unittest.skipUnless(os.environ.get("WIIFMT_FONT"), "set WIIFMT_FONT to the Wii's wbf1.brfna")
    def test_real_letter_measures_in_the_letter_font(self):
        """The letters lay their rows out in the letter font (kbdui_art.font2, wbf2: Utrillo; the one field
        ku_gx draws with and ku_font_ctx measures with) at T_2l_TextBox's 29.24 across: the rows ku_wrap_rows
        gives in that font."""
        wbf2 = os.environ.get("WIIFMT_FONT2") or str(pathlib.Path(os.environ["WIIFMT_FONT"]).with_name("wbf2.brfna"))
        if not os.path.exists(wbf2):
            self.skipTest("no wbf2.brfna next to WIIFMT_FONT (or set WIIFMT_FONT2)")
        text = "The quick brown fox jumps over the lazy dog, and then some more words to fill the rows up " * 2
        want = self.host("wrap", 413, 1, 0, text.replace(" ", "%20"), wbf2, 29.24, -1).splitlines()[0]
        out = self.host("run", MENU_U8, f"advance:{os.environ['WIIFMT_FONT']}", f"advance2:{wbf2}", "controls:1",
                        f"preset:{PRESETS['letter']}:{text.replace(' ', '%20')}", "box")
        rows = int(re.search(r"^box rows (\d+)", out, re.M).group(1))
        self.assertEqual(f"rows {rows}", want)
        # Utrillo is narrower than the system font's Rodin: the text takes fewer rows in it (5 against 7)
        wbf1 = self.host("wrap", 413, 1, 0, text.replace(" ", "%20"), os.environ["WIIFMT_FONT"], 29.24, -1)
        self.assertLess(rows, int(wbf1.split()[1]))

    @REAL
    def test_real_appear_slides_and_fades(self):
        """Half way (250 ms): the board and the text box 100 units lower at alpha 127 / 255, the toolbar's buttons
        a third of that lower, its top mask a third higher at its own alpha, the background faded in place; at
        4:3 and 16:9 alike (the drop is in y, which the widescreen rule leaves)."""
        for wide in (False, True):
            rest = self.real_items(f"start:{TYPES['normal']}", "wait:20", wide=wide)
            half = self.real_items("appear:1", f"start:{TYPES['normal']}", "wait:250", wide=wide)
            for key, dy, fades in ((("qwerty", "P_key_13"), self.HALF_DROP, 1),
                                   (("textbox", "W_TextBox_00"), self.HALF_DROP, 1),
                                   (("toolbar", "P_BT_confirm"), self.HALF_DROP / 3, 1),
                                   (("toolbar", "P_toolbar_mskUP"), -self.HALF_DROP / 3, 0),
                                   (("bg", "BC_white"), 0, 1)):
                a, b = rest[key], half[key]
                msg = (key, wide)
                self.assertAlmostEqual(b["rect"][1], a["rect"][1] + dy, delta=0.006, msg=msg)   # printed to 0.01
                self.assertAlmostEqual(b["rect"][0], a["rect"][0], delta=0.006, msg=msg)
                self.assertEqual(b["rect"][2:], a["rect"][2:], msg)
                self.assertAlmostEqual(b["alpha"], a["alpha"] * (self.HALF_ALPHA if fades else 1), places=4, msg=msg)
        # t = 0: only the toolbar's top mask shows (N_UP keeps its alpha); the background's fill is at alpha 0
        first = self.real_items("appear:1", f"start:{TYPES['normal']}")
        seen = {k for k, it in first.items() if (int(it["tint"][6:], 16) if it["kind"] < 0 else it["alpha"]) > 0}
        self.assertEqual(seen, {("toolbar", "P_toolbar_mskUP")})
        self.assertEqual(first[("bg", "BC_white")]["alpha"], 0.0)

    @REAL
    def test_real_disappear_freezes_the_panes(self):
        """OK pointed (grown) and pressed: the keyboard goes down and out with OK in that pose, every pane animation
        stopped where it was (the Menu's Disappear runs no part's calc); the symbols window is not drawn."""
        s = self.run_kbd(MENU_U8, f"start:{TYPES['normal']}", "p:198:185", "wait:200", "a", "scene", "wait:230",
                         "scene", "wait:300", "scene")
        at_close, half, gone = s[-3], s[-2], s[-1]
        self.assertEqual([x["state"] for x in (at_close, half, gone)], ["disappearing", "disappearing", "hidden_after"])
        self.assertEqual((half["running"], half["done"]), (at_close["running"], at_close["done"]), "frozen")
        a = {it["pane"]: it for it in at_close["scene"]}["P_BT_confirm"]
        b = {it["pane"]: it for it in half["scene"]}["P_BT_confirm"]
        self.assertEqual(b["rect"][2:], a["rect"][2:], "OK keeps its size")
        self.assertAlmostEqual(b["rect"][1], a["rect"][1] + self.HALF_DROP / 3, delta=0.006)
        self.assertAlmostEqual(b["alpha"], a["alpha"] * self.HALF_ALPHA, places=4)
        self.assertEqual(gone["scene"], [], "nothing drawn once it has gone")
        # The symbols window (opened by its button, W_USEU_Chng_sign) shows while VISIBLE, not once it closes.
        s = self.run_kbd(MENU_U8, f"start:{TYPES['normal']}", "p:186:129", "a", "wait:400", "scene", "close", "scene")
        self.assertIn("symbols", {it["part"] for it in s[-2]["scene"]})
        self.assertNotIn("symbols", {it["part"] for it in s[-1]["scene"]})

    def test_an_unknown_base_or_box_is_refused(self):
        """kbdui_start refuses options with a base or a box out of range (KBDUI_E_UNSUPPORTED) and stays hidden;
        an unknown preset leaves the setting's options as they were (kbdui_preset_set refuses it)."""
        for bad in ("opt:base=2", "opt:box=4"):
            s = self.run_kbd(self.small, bad, f"start:{TYPES['normal']}")
            self.assertEqual((s[0]["ret"], s[0]["state"]), (-2, "hidden"), bad)
        self.assertIn("preset unknown", self.host("run", self.small, f"start:{len(PRESET_NAMES)}"))

    @REAL
    def test_real_ok_and_back_close_it(self):
        """The toolbar's OK (B_BT_confirm, centre 198, 185) and Back (B_BT_cancel, -195, 185): the text and
        pressOK when the keyboard has gone."""
        for at, ok in (("p:198:185", 1), ("p:-195:185", 0)):
            s = self.real("p:-60:-15", "a", at, "a", "wait:480")   # the disappear: 500 ms
            self.assertEqual([x["state"] for x in s[-2:]], ["disappearing", "hidden_after"], at)
            self.assertEqual((s[-1]["ok"], s[-1]["text"]), (ok, "t"), at)

    # ---- focus, the D-pad and the pointer ----

    def test_dpad_moves_to_the_nearest_key_that_way(self):
        """Along the rows, past a row's end to the next row's first key and back to the row before's last, then
        down and up the columns."""
        s = self.run_kbd(self.small, f"start:{TYPES['normal']}", "wait:20", "r", "r", "r", "l", "d", "l", "u", "u",
                         "a")
        self.assertEqual(s[1]["focus"], "P_key_11", "the first focus is q")
        self.assertEqual([x["focus"] for x in s[2:10]],
                         ["P_key_12", "P_key_13", "P_key_21", "P_key_13", "P_key_23", "P_key_22", "P_key_12",
                          "P_key_01"])
        self.assertEqual(s[10]["text"], "2", "A types the focused key (P_key_01 is 2)")
        self.assertEqual((s[2]["x"], s[2]["y"]), (0.0, 0.0), "the status gives the key's centre, y down")

    # The D-pad's moves of each button (kbdui_host's nav): {name: {"part", "rect", "u", "d", "l", "r"}}.
    def nav(self, arc, *tokens, wide=False):
        out = {}
        for line in self.host("run", arc, *(["aspect:16x9"] if wide else []), *tokens, "nav").splitlines():
            if line.startswith("nav "):
                f = line.split()
                out[f[2]] = {"part": int(f[1]), "rect": tuple(map(float, f[3:7])),
                             **{d: (None if to == "-" else to) for d, to in zip("udlr", f[7:11])}}
        return out

    def assert_reaches_all(self, graph, first, msg):
        """Every button is reached from `first` by the D-pad alone, and no move leaves the buttons there are."""
        seen, todo = {first}, [first]
        while todo:
            at = todo.pop()
            for d in "udlr":
                to = graph[at][d]
                self.assertTrue(to is None or to in graph, (msg, at, d, to))
                if to and to not in seen:
                    seen.add(to)
                    todo.append(to)
        self.assertEqual(sorted(set(graph) - seen), [], msg)

    def test_dpad_reaches_every_button(self):
        """On the small layouts too: the grid, Eng and the toolbar's two from the first focus."""
        graph = self.nav(self.small, f"start:{TYPES['normal']}", "wait:20")
        self.assertIn("W_USEU_prdc_lang", graph)
        self.assert_reaches_all(graph, "P_key_11", "small")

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

    # ---- the number entry (NUMERIC, PIN) ----

    def number(self, *tokens, kind="numeric", limit=0, initial="", arc=None, wide=False):
        """A number entry started on the small layouts (or arc) and shown: the steps after "wait:20"."""
        start = f"start:{TYPES[kind]}:{limit}" + (f":{initial}" if initial else "")
        return self.run_kbd(arc or self.small, start, "wait:20", *tokens, wide=wide)[1:]

    @staticmethod
    def digits(text):
        """The pointer on each digit's key and A: the tokens."""
        out = []
        for ch in text:
            x, y = DIGIT_XY[int(ch)]
            out += [f"p:{x}:{y}", "a"]
        return out

    def text_of(self, part, pane, *tokens):
        """What `pane` of `part` is set to show after the tokens, on the small layouts."""
        return self.text_of_arc(self.small, part, pane, *tokens)

    def text_of_arc(self, arc, part, pane, *tokens):
        out = self.host("run", arc, *tokens, f"text:{part}:{pane}")
        return re.search(r'^text \S+ "(.*)"$', out, re.M).group(1)

    def test_number_entry_types_only_digits(self):
        """The digits board's keys type 1-9 and 0; shift (+), prediction (2), the next word (-) change nothing; the
        caller's initial text keeps only its digits (kbd_text.digits refuses the rest)."""
        s = self.number(*self.digits("1"), "+", "2", "-", *self.digits("90"), initial="4a5 b6")
        self.assertEqual(s[0]["text"], "456", "the initial text's digits")
        self.assertEqual([x["text"] for x in s if x["token"] == "a"], ["4561", "45619", "456190"])
        self.assertTrue(all(x["shift"] == 0 and x["predict"] == 0 and x["cands"] == [] for x in s))
        self.assertTrue(all(x["board"] == 3 for x in s), "the digits board throughout")
        self.assertEqual([x["ch"] for x in s if x["token"].startswith("p:")], ["1", "9", "0"],
                         "the status gives each key's digit")

    def test_number_entry_limit(self):
        self.assertEqual(self.number(*self.digits("123456"), limit=4)[-1]["text"], "1234")
        self.assertEqual(self.number(limit=4, initial="98765")[0]["text"], "9876", "the initial text too")
        self.assertEqual(self.number(*self.digits("12345"), kind="pin", limit=4)[-1]["text"], "1234")

    def test_number_entry_backspace(self):
        """B and the backspace key (W_CPkey_DELETE) each delete the last digit; on nothing they do nothing."""
        x, y = DELETE_XY
        s = self.number("b", f"p:{x}:{y}", "a", "a", "b", initial="321")
        self.assertEqual(s[2]["focus"], "W_CPkey_DELETE")
        self.assertEqual([t["text"] for t in s], ["321", "32", "32", "3", "", ""])

    def test_pin_shows_a_mask(self):
        """A secret field (the parental PIN) shows an asterisk for each digit; the text is the digits."""
        tokens = [f"start:{TYPES['pin']}:4", "wait:20", *self.digits("2468")]
        self.assertEqual(self.text_of(PART_BIGBOX, "T_2l_TextBox", *tokens), "****")
        self.assertEqual(self.run_kbd(self.small, *tokens)[-1]["text"], "2468")
        tokens[0] = f"start:{TYPES['numeric']}:4"
        self.assertEqual(self.text_of(PART_BIGBOX, "T_2l_TextBox", *tokens), "2468", "NUMERIC shows the digits")

    def test_number_entry_quit_and_ok(self):
        """The US Wii's toolbar labels: Back and OK over the letters, Quit and OK over everything else (the number
        entry, a one-line text field); Quit closes it as Cancel, OK with the digits."""
        for kind, cancel in (("numeric", "Quit"), ("pin", "Quit"), ("normal", "Quit"), ("letter", "Back")):
            start = [f"start:{TYPES[kind]}", "wait:20"]
            self.assertEqual(self.text_of(PART_TOOLBAR, "T_BT_cancel", *start), cancel, kind)
            self.assertEqual(self.text_of(PART_TOOLBAR, "T_BT_confirm", *start), "OK", kind)
        for at, ok in (("p:-60:185", 0), ("p:20:185", 1)):
            s = self.number(*self.digits("7"), at, "a", "wait:480")   # the disappear: 500 ms
            self.assertEqual((s[-1]["state"], s[-1]["ok"], s[-1]["text"]), ("hidden_after", ok, "7"), at)

    def test_cancel_caption_is_copied(self):
        """kbdui_start copies the cancel caption, as it does the hint: kbdui_host's caller overwrites its own string
        straight after the start, and the toolbar and kbdui_options_get still give the caption (63 bytes at most)."""
        start = ["opt:cancel=Later", f"start:{TYPES['normal']}", "wait:20"]
        self.assertEqual(self.text_of(PART_TOOLBAR, "T_BT_cancel", *start), "Later")
        got = self.options_of(self.lines(self.small, "options", *start, "options")[0].split())
        self.assertEqual(got["cancel"], "Later")
        start = ["opt:cancel=" + "x" * 80, f"start:{TYPES['normal']}", "wait:20"]   # ASCII: Windows' argv is not UTF-8
        self.assertEqual(self.text_of(PART_TOOLBAR, "T_BT_cancel", *start), "x" * 63)

    def test_number_entry_buttons(self):
        """Its buttons are the eleven keys and the toolbar's two (no tabs, no Eng or More, no Enter, no board
        switch); it opens on 2 (the phone part's first focus, W_CPkey_01)."""
        s = self.number()
        self.assertEqual((s[0]["buttons"], s[0]["focus"], s[0]["ch"]), (13, "W_CPkey_01", "2"))

    def test_number_entry_focus_grid(self):
        """The D-pad walks the 3 x 3 grid, the 0 under the 8 and backspace right of the 3."""
        s = self.number("l", "r", "r", "r", "l", "d", "d", "d", "u", "u", "u", "u")
        self.assertEqual([x["focus"] for x in s[1:]],
                         ["W_CPkey_00", "W_CPkey_01", "W_CPkey_02", "W_CPkey_DELETE", "W_CPkey_02", "W_CPkey_05",
                          "W_CPkey_08", "W_CPkey_10", "W_CPkey_07", "W_CPkey_04", "W_CPkey_01", "W_CPkey_01"])

    def shown(self, part, pane, *tokens):
        """Whether `part` leaves `pane` shown after the tokens, on the small layouts: "1", "0" or "-"."""
        out = self.host("run", self.small, *tokens, f"shown:{part}:{pane}")
        return re.search(r"^shown \S+ (\S+)$", out, re.M).group(1)

    def test_number_pad_dot_key(self):
        """The dot option (the Menu's NUMERIC_WITH_DOT, an IP address): the '.' key right of the 0 is shown and
        types '.', and the initial text keeps its dots; without it the key is hidden and not a button, and the
        initial text keeps only the digits."""
        x, y = DOT_XY
        s = self.number(*self.digits("1"), f"p:{x}:{y}", "a", *self.digits("2"), kind="numeric_dot")
        self.assertEqual((s[0]["buttons"], s[-1]["text"]), (14, "1.2"))
        self.assertEqual([t["focus"] for t in s if t["token"] == f"p:{x}:{y}"], ["W_CPkey_11"])
        self.assertEqual(self.number(kind="numeric_dot", initial="192.168.0.1")[0]["text"], "192.168.0.1")
        self.assertEqual(self.number(initial="192.168.0.1")[0]["text"], "19216801")
        start = [f"start:{TYPES['numeric_dot']}", "wait:20"]
        self.assertEqual(self.shown(PART_PHONE, "W_CPkey_11", *start), "1")
        self.assertEqual(self.text_of(PART_PHONE, "T_CPkey_11", *start), ".")
        self.assertEqual(self.shown(PART_PHONE, "W_CPkey_11", f"start:{TYPES['numeric']}", "wait:20"), "0")
        s = self.number(f"p:{x}:{y}", "a")
        self.assertNotEqual(s[-1]["focus"], "W_CPkey_11", "the pointer on its place points at nothing")
        self.assertEqual(s[0]["buttons"], 13)
        self.assertNotIn(".", s[-1]["text"])

    def test_separator_bars_only_for_a_wii_number(self):
        """The big box's separator bars (N_separateBarAll) show for the Wii Number (NUMERIC_WITH_SEPERATOR) alone,
        not for another number field nor a big text field."""
        for kind, shown in (("wii_number", "1"), ("numeric", "0"), ("numeric_dot", "0"), ("big", "0")):
            self.assertEqual(self.shown(PART_BIGBOX, "N_separateBarAll", f"start:{TYPES[kind]}", "wait:20"), shown, kind)

    def test_big_box_keeps_the_files_size(self):
        """The big box draws at the file's size, as the Wii Menu does (its limits make the text fit): a line that
        fits shows whole. One wider than the text pane (472 units here; the stand-in metrics are 10 a character)
        shows its end that fits, measured by the art's advance (with or without its caret metric), never shrunk;
        deleting brings the whole line back. Art without an advance shows the whole line."""
        box = (PART_BIGBOX, "T_2l_TextBox")
        self.assertEqual(self.text_of(*box, "advance:fake", f"start:{TYPES['wii_number']}:0:1234567890123456",
                                      "wait:20"), "1234567890123456")
        long = "abcdefghij" * 5 + "klmnopqrs"   # 59 characters: the last 47 fit
        for art in (["advance:fake"], ["advance:fake", "nocaret"]):
            self.assertEqual(self.text_of(*box, *art, f"start:{TYPES['big']}:0:{long}", "wait:20"), long[-47:], art)
        self.assertEqual(self.text_of(*box, "advance:fake", f"start:{TYPES['big']}:0:{long}", "wait:20",
                                      *["b"] * 12), long[:47])
        self.assertEqual(self.text_of(*box, f"start:{TYPES['big']}:0:{long}", "wait:20"), long, "no advance")
        scene = self.run_kbd(self.small, "advance:fake", f"start:{TYPES['big']}:0:{long}", "wait:20",
                             "scene")[-1]["scene"]
        self.assertEqual(len([it for it in scene if it["pane"] == "(caret)"]), 1, "the caret at the end, shown")

    @unittest.skipUnless(os.environ.get("WIIFMT_FONT"), "set WIIFMT_FONT to the Wii's wbf1.brfna")
    def test_real_font_fits_the_menus_limits(self):
        """In the Wii's own font at the big box's 47-unit size, the longest texts the Menu's big-box fields take fit
        the 472-unit line, as in its frames (16 digits 469.3 units, an IP address 396, ten W 412): kbdui needs no
        shrinking for any preset at its Menu limit."""
        texts = {"8" * 16: 469.3, "192.168.100.200": 396.0, "W" * 10: 412.0}
        out = self.host("width", os.environ["WIIFMT_FONT"], 47, *texts).splitlines()
        for line, (text, menu) in zip(out, texts.items()):
            got = float(line.split()[-1])
            self.assertLessEqual(got, 472, text)
            self.assertAlmostEqual(got, menu, delta=3, msg=text)

    # ---- word wrap: the text box's rows (ku_wrap.c, the Menu's doWordWrap and isOverLine) ----

    def rows(self, width, text, wrap=1, mask=0, font=None):
        """ku_wrap_rows: [(start, end, brk)] in bytes, brk "end", "lf" or "wrap". Every code point is 10 units wide
        (the pen starts a row at 1: 9 fit a 100-unit box), or font: (file, font width, char spacing)."""
        out = self.host("wrap", width, wrap, mask, text, *(font or ())).splitlines()
        n = int(out[0].split()[1])
        got = [(int(s), int(e), b) for _, s, e, b in (line.split() for line in out[1:])]
        self.assertEqual(len(got), n)
        return got

    def test_wrap_moves_the_word_that_crosses_the_edge(self):
        """A word that does not fit what is left of its row starts the next one; the space before it stays at the
        end of the row before. Without word wrap the row breaks at the character instead (the Menu's isOverLine
        runs either way); a line feed ends its row; offsets are bytes."""
        self.assertEqual(self.rows(100, "hello world foo"), [(0, 6, "wrap"), (6, 15, "end")])
        self.assertEqual(self.rows(100, "hello world foo", wrap=0), [(0, 9, "wrap"), (9, 15, "end")])
        self.assertEqual(self.rows(100, "ab%0Acd"), [(0, 2, "lf"), (3, 5, "end")])
        self.assertEqual(self.rows(100, "h%C3%A9llo w%C3%B6rld"), [(0, 7, "wrap"), (7, 13, "end")])
        self.assertEqual(self.rows(100, ""), [(0, 0, "end")])
        # A space that reaches the edge itself starts the next row (it is no word's start).
        self.assertEqual(self.rows(100, "abcdefghi jk"), [(0, 9, "wrap"), (9, 12, "end")])

    def test_wrap_long_word_breaks_at_the_character(self):
        """A word as wide as the box or wider is not moved: it goes on after the space and breaks where each row
        is full."""
        self.assertEqual(self.rows(100, "ab " + "c" * 20), [(0, 9, "wrap"), (9, 18, "wrap"), (18, 23, "end")])
        self.assertEqual(self.rows(100, "c" * 9 + " d"), [(0, 9, "wrap"), (9, 11, "end")])

    def test_wrap_hyphen_and_url(self):
        """A word with a hyphen after its first character breaks after the hyphen instead of moving; a word with
        http:// or https:// (any case) at its start or after a character that is no letter or digit never
        moves."""
        self.assertEqual(self.rows(100, "ab cdef-ghijkl"), [(0, 8, "wrap"), (8, 14, "end")])
        self.assertEqual(self.rows(100, "abcdefg hxxp://x"), [(0, 8, "wrap"), (8, 16, "end")], "no URL: it moves")
        for url in ("http://x", "HTTPS://", "(http://"):
            self.assertEqual(self.rows(100, "abcdefg " + url)[0], (0, 9, "wrap"), url)
        self.assertEqual(self.rows(100, "abcdefg ahttp://")[0], (0, 8, "wrap"), "after a letter: no URL")

    def test_wrap_measures_the_mask(self):
        """A secret field lays out what it shows: its mask has no spaces, so the text breaks at the character."""
        self.assertEqual(self.rows(45, "ab cd"), [(0, 3, "wrap"), (3, 5, "end")])
        self.assertEqual(self.rows(45, "ab cd", mask=0x2A), [(0, 4, "wrap"), (4, 5, "end")])

    def box_rows(self, *tokens, arc=None):
        """The text box after the tokens on the small layouts with a text box, measuring with the stand-in
        advance (10 a code point: 48 fit the 488-unit row): (what T_2l_TextBox shows, the rows, the caret)."""
        out = self.host("run", arc or self.boxed, "advance:fake", *tokens, "rows", f"text:{PART_TEXTBOX}:T_2l_TextBox")
        m = re.search(r"^rows (\d+)(.*) caret (-?\d+)$", out, re.M)
        rows = [(int(s), int(e), b) for s, e, b in re.findall(r"(\d+)-(\d+):(\w)", m.group(2))]
        self.assertEqual(len(rows), int(m.group(1)))
        return re.search(r'^text \S+ "(.*)"$', out, re.M).group(1), rows, int(m.group(3))

    def test_text_box_draws_the_wrapped_rows(self):
        """With word wrap (DEFAULT) the box shows the rows the Menu lays the text out in, one line each: those that
        reach into its window, which a start opens at the top (of three rows the first two, and the third's top
        2 units, 74 of 76: the Menu's prefilled open, the caret at the end below the window); the caret is on its
        row, at the moved word's start on the next row. Without it (NORMAL_WITHOUT_LINEFEED, or a row limit of 1)
        the rows break at the character that reaches the edge, as the Menu's isOverLine does either way. With no
        advance to measure with, the box shows the text's lines as they are."""
        x, y, z = "x" * 40, "y" * 10, "z" * 45
        text = f"{x} {y}"   # 41 + 10: the y's do not fit after the x's
        shown, rows, caret = self.box_rows(f"start:{PRESETS['default']}:0:{text}", "wait:20")
        self.assertEqual(rows, [(0, 41, "w"), (41, 51, "e")])
        self.assertEqual(shown, f"{x} \\n{y}")
        self.assertEqual(caret, 52, "the caret at the end, after the line between the rows")
        # The caret moved back to the y's start is on the second row; one more, before the space, on the first.
        _, _, caret = self.box_rows("controls:1", f"start:{PRESETS['default']}:0:{text}", "wait:20", *["l"] * 10)
        self.assertEqual(caret, 42)
        _, _, caret = self.box_rows("controls:1", f"start:{PRESETS['default']}:0:{text}", "wait:20", *["l"] * 11)
        self.assertEqual(caret, 40)
        # Three rows: the window at the top, the third row's top in it; the caret at the end is on it, and is cut to
        # the box when drawn (test_box_window_follows_the_caret). Back on the first row the caret is its own.
        three = f"{text} {z}"
        shown, rows, caret = self.box_rows(f"start:{PRESETS['default']}:0:{three}", "wait:20")
        self.assertEqual(rows, [(0, 41, "w"), (41, 52, "w"), (52, 97, "e")])
        self.assertEqual(shown, f"{x} \\n{y} \\n{z}")
        self.assertEqual(caret, 41 + 1 + 11 + 1 + 45)
        _, _, caret = self.box_rows("controls:1", f"start:{PRESETS['default']}:0:{three}", "wait:20", *["l"] * 60)
        self.assertEqual(caret, 37)
        # A typed line feed ends its row.
        shown, rows, _ = self.box_rows(f"start:{PRESETS['default']}:0:ab%0Acd", "wait:20")
        self.assertEqual((shown, rows), ("ab\\ncd", [(0, 2, "l"), (3, 5, "e")]))
        # Word wrap off: 48 characters a row (the pen from 1, 10 each, short of 488), words or not. (A row limit
        # cuts what a key adds, not the initial text.)
        for setup in ([f"start:{PRESETS['normal']}:0:{three}"], ["opt:rows=1", f"start:{PRESETS['default']}:0:{three}"]):
            shown, rows, caret = self.box_rows(*setup, "wait:20")
            self.assertEqual(rows, [(0, 48, "w"), (48, 96, "w"), (96, 97, "e")], setup)
            self.assertEqual(shown, f"{three[:48]}\\n{three[48:96]}\\n{three[96:]}", setup)
            self.assertEqual(caret, 48 + 1 + 48 + 1 + 1, setup)
        # No advance to measure with (an app's own art without one): the whole text, broken at its line feeds only.
        out = self.host("run", self.boxed, f"start:{PRESETS['default']}:0:{three}%0Aend", "wait:20", "rows",
                        f"text:{PART_TEXTBOX}:T_2l_TextBox")
        self.assertIn("rows 0 caret 101", out)
        self.assertIn(f'text T_2l_TextBox "{three}\\nend"', out)

    def box(self, *tokens, arc=None):
        """Each "box" token's kbdui_textbox among the tokens, on the small layouts with a text box and the stand-in
        advance unless arc is given: a dict for each."""
        got = []
        for line in self.host("run", arc or self.boxed, *([] if arc else ["advance:fake"]), *tokens).splitlines():
            if line.startswith("box "):
                f = line.split()[1:]
                got.append({f[i]: float(f[i + 1]) if f[i] == "scroll" else int(f[i + 1]) for i in range(0, len(f), 2)})
        return got

    # Five rows of 41 (40 letters and the space: a word of 40 does not fit after one).
    FIVE = " ".join(c * 40 for c in "abcde")

    def test_box_window_follows_the_caret(self):
        """The Menu's autoScroll: a start opens the window on the first rows, the caret at the end unseen below it
        (no edit yet). The first caret move brings the window down by the fewest whole rows that show the caret's
        row (3: rows 3-4), after the frame's input, over 15 frames as a smoothstep (frame 7.5: half way), with one
        SCROLL 1. At rest the arrows' rule: rows above (up), none below (down). The caret moved to a row above the
        window brings it up a row: SCROLL -1. Nothing scrolls without an edit or a caret move."""
        start = ["controls:1", f"start:{PRESETS['default']}:0:{self.FIVE}", "wait:20", "box"]
        b = self.box(*start, "wait:400", "box", "l", "box", "wait:105", "box", "wait:200", "box")
        self.assertEqual(b[0], {"rows": 5, "held": 2, "first": 0, "caret": 4, "scroll": 0.0, "scrolling": 0, "up": 0,
                                "down": 1})
        self.assertEqual(b[1], b[0], "no edit, no scroll")
        self.assertEqual((b[2]["scroll"], b[2]["scrolling"]), (0.0, 1), "it starts after the frame's input")
        self.assertAlmostEqual(b[3]["scroll"], 55.5, delta=0.01)
        self.assertEqual((b[3]["first"], b[3]["scrolling"]), (1, 1))
        self.assertEqual(b[4], {"rows": 5, "held": 2, "first": 3, "caret": 4, "scroll": 111.0, "scrolling": 0,
                                "up": 1, "down": 0})
        self.assertEqual(self.fb("advance:fake", *start, "fb", "l", "fb", "wait:300", "fb", arc=self.boxed)[1:],
                         [["caret:0", "scroll:1"], []])
        # Up a row inside the window, then one above it: one row up.
        b = self.box(*start, "l", "wait:300", "u", "box", "wait:300", "u", "box", "wait:300", "box")
        self.assertEqual([(x["caret"], x["scroll"], x["scrolling"]) for x in b[1:]],
                         [(3, 111.0, 0), (2, 111.0, 1), (2, 74.0, 0)])
        self.assertEqual(b[-1]["up"] + b[-1]["down"], 2)
        self.assertEqual(self.fb("advance:fake", *start, "l", "wait:300", "fb", "u", "fb", "u", "fb",
                                 arc=self.boxed)[1:], [["caret:0"], ["caret:0", "scroll:-1"]])

    def test_box_draws_its_window(self):
        """What the text pane is given: the rows that reach into the window (scrolled to rows 3-4: rows 3 and 4,
        and mid-scroll the rows partly in it), the pane clipped by its own rectangle; the caret cut to the box (on
        the third row at the start, only its 2 units inside: 74 of 76)."""
        shown = self.box_rows("controls:1", f"start:{PRESETS['default']}:0:{self.FIVE}", "wait:20", "l", "wait:300")[0]
        self.assertEqual(shown, "d" * 40 + " \\n" + "e" * 40)
        three = f"{'x' * 40} {'y' * 10} {'z' * 45}"
        steps = self.run_kbd(self.boxed, "advance:fake", f"start:{PRESETS['default']}:0:{three}", "wait:20", "scene")
        items = {it["pane"]: it for it in steps[-1]["scene"] if it["part"] == "textbox"}
        text, caret = items["T_2l_TextBox"], items["(caret)"]
        self.assertEqual(text["clip"], text["rect"])
        self.assertAlmostEqual(caret["rect"][1], text["rect"][1] + 74, delta=0.01)
        self.assertAlmostEqual(caret["rect"][3], 2, delta=0.01)
        steps = self.run_kbd(self.boxed, "advance:fake", f"start:{PRESETS['default']}:0:{self.FIVE}", "wait:20",
                             "scene")
        self.assertNotIn("(caret)", {it["pane"] for it in steps[-1]["scene"]}, "the caret on row 4, below the window")

    def test_box_up_down_by_displayed_rows(self):
        """Under the Wii Menu's controls Up and Down move the caret by the box's rows (moveCursorUp/Down): to the
        caret's x on the row above or below (calcCursorPos); past the last character of a row a word wrap ends,
        before its space; of a row a line feed ends, the line feed; from the first row to the text's start, from
        the last to its end, CARET_EDGE when already there."""
        text = f"{'a' * 20} {'b' * 45}"   # row 0: 20 a's and the space (pen to 211); row 1: 45 b's (to 451)
        start = ["advance:fake", "controls:1", f"start:{PRESETS['default']}:0:{text}", "wait:20"]
        s = self.run_kbd(self.boxed, *start, "u", "u", "u", "d", "d", "d")
        self.assertEqual([x["cursor"] for x in s[-6:]], [20, 0, 0, 21, 66, 66])
        self.assertEqual(self.fb(*start, "fb", "u", "u", "u", "d", "d", "d", "fb", arc=self.boxed)[1],
                         ["caret:0", "caret:0", "caret_edge:0", "caret:0", "caret:0", "caret_edge:0"])
        # Mid-row: the character under x, or after it from its middle (x is a character's left edge here).
        s = self.run_kbd(self.boxed, *start, *["l"] * 40, "u", "d")
        self.assertEqual([x["cursor"] for x in s[-2:]], [5, 26])
        s = self.run_kbd(self.boxed, "advance:fake", "controls:1", f"start:{PRESETS['default']}:0:ab%0Acdefg",
                         "wait:20", "u")
        self.assertEqual(s[-1]["cursor"], 2, "past the row's end: the line feed")

    UP, DOWN = f"st:{PART_TEXTBOX}:P_txtScrll_UP", f"st:{PART_TEXTBOX}:P_txtScrll_DOWN"
    P_UP, P_DOWN = f"p:{BOX_UP_XY[0]}:{BOX_UP_XY[1]}", f"p:{BOX_DOWN_XY[0]}:{BOX_DOWN_XY[1]}"

    def arrow_sts(self, *tokens):
        """The "st" answers among the tokens on the small text box: (pane, state) in order."""
        return [g[1:] for g in self.appear_log(self.boxed, "advance:fake", *tokens) if g[0] == "st"]

    def test_box_arrows_show_by_the_scroll(self):
        """The arrows (LayoutByNW4R::calc): each shown (SHOW, Fade_IN: at once here, the small layouts have no
        files) while rows lie its way, hidden (HIDE, Fade_OUT to Off) when none do, both Off at a start. A short
        text shows neither. Each shown arrow is a button of the pointer's only: the D-pad's focus (kbdui's
        controls) never goes to it."""
        start = ["controls:1", f"start:{PRESETS['default']}:0:{self.FIVE}"]
        got = self.arrow_sts("appear:1", *start, self.UP, self.DOWN, "wait:500", self.UP, self.DOWN, "l", "wait:300",
                             self.UP, self.DOWN)
        self.assertEqual(got, [("P_txtScrll_UP", "off"), ("P_txtScrll_DOWN", "off"),
                               ("P_txtScrll_UP", "off"), ("P_txtScrll_DOWN", "normal"),
                               ("P_txtScrll_UP", "normal"), ("P_txtScrll_DOWN", "off")])
        got = self.arrow_sts(f"start:{PRESETS['default']}:0:short", "wait:20", self.UP, self.DOWN)
        self.assertEqual(got, [("P_txtScrll_UP", "off"), ("P_txtScrll_DOWN", "off")])
        # kbdui's controls: the down arrow is a button, and no D-pad way from any button leads to it.
        out = self.host("run", self.boxed, "advance:fake", f"start:{PRESETS['default']}:0:{self.FIVE}", "wait:20",
                        "nav")
        nav = [line.split() for line in out.splitlines() if line.startswith("nav ")]
        self.assertIn("P_txtScrll_DOWN", [n[2] for n in nav])
        self.assertNotIn("P_txtScrll_DOWN", {w for n in nav for w in n[7:11]})
        s = self.run_kbd(self.boxed, "advance:fake", f"start:{PRESETS['default']}:0:{self.FIVE}", "wait:20",
                         *["u", "l", "d", "r"] * 3)
        self.assertNotIn("P_txtScrll_DOWN", {x["focus"] for x in s})

    def test_box_arrow_fades_go_on_across_a_board_change(self):
        """A board change leaves the text box's arrows as they are (issue #36): the Menu's text box is a layout of
        its own that a board change only tells (setQwerty's notifyChangeMode), so an arrow fading in or out goes on
        fading over the new board and ends at its rest, instead of jumping there. Here the fades start as the
        window's scroll ends, the frame before A presses the phone pad switch."""
        arc = self.dir / "fading.u8"
        arc.write_bytes(small_keyboard(text_box=True, fades=True))
        switch = f"p:{SMALL_SWITCH[0]}:{SMALL_SWITCH[1]}"
        start = ["advance:fake", "controls:1", f"start:{PRESETS['default']}:0:{self.FIVE}", "wait:20", "l", switch,
                 "wait:300"]
        s = self.run_kbd(arc, *start, "a")
        self.assertEqual((s[-2]["board"], s[-1]["board"]), (QWERTY, PHONE), "A on the switch: the phone pad")
        for press in ("wait:20", "a"):
            got = [g[1:] for g in self.appear_log(arc, *start, press, self.UP, self.DOWN, "wait:600", self.UP,
                                                  self.DOWN) if g[0] == "st"]
            self.assertEqual(got, [("P_txtScrll_UP", "fade_in"), ("P_txtScrll_DOWN", "fade_out"),
                                   ("P_txtScrll_UP", "normal"), ("P_txtScrll_DOWN", "off")], press)

    def test_box_arrow_press_scrolls_a_row(self):
        """The pointer on a shown arrow focuses it (FOCUS 1, the Menu's SE 4 and rumble); A scrolls the window a
        row its way over 15 frames (SCROLL, SE 11) and leaves the caret where it is; A again while it scrolls does
        nothing (isInScroll). Over a hidden arrow the pointer finds no button. The next caret move brings the
        window back to the caret."""
        start = ["advance:fake", "controls:1", f"start:{PRESETS['default']}:0:{self.FIVE}", "wait:20"]
        b = self.box(*start[1:], self.P_DOWN, "a", "box", "a", "wait:300", "box")
        self.assertEqual((b[0]["scrolling"], b[1]["scroll"], b[1]["first"], b[1]["up"], b[1]["down"]),
                         (1, 37.0, 1, 1, 1))
        self.assertEqual(self.fb(*start, "fb", self.P_DOWN, "fb", "a", "fb", "a", "fb", arc=self.boxed)[1:],
                         [["focus:1"], ["scroll:1"], []])
        s = self.run_kbd(self.boxed, *start, self.P_DOWN, "a", "wait:300")
        self.assertEqual((s[-1]["focus"], s[-1]["cursor"], s[-1]["text"]),
                         ("P_txtScrll_DOWN", len(self.FIVE), self.FIVE))
        # Up from the bottom: a row up.
        b = self.box(*start[1:], "l", "wait:300", self.P_UP, "a", "wait:300", "box")
        self.assertEqual((b[0]["scroll"], b[0]["caret"]), (74.0, 4))
        self.assertEqual(self.fb(*start, "l", "wait:300", "fb", self.P_UP, "a", "fb", arc=self.boxed)[1],
                         ["focus:1", "scroll:-1"])
        # The up arrow is hidden at the top: no button there (the focus stays where it was).
        s = self.run_kbd(self.boxed, *start, self.P_UP)
        self.assertEqual((s[-1]["focus"], s[-1]["buttons"]), (s[-2]["focus"], s[-2]["buttons"]))
        self.assertNotEqual(s[-1]["focus"], "P_txtScrll_UP")
        # Scrolled by the arrow, then a caret move: the window goes back to the caret's row (the last two).
        b = self.box(*start[1:], self.P_DOWN, "a", "wait:300", "box", "l", "wait:300", "box")
        self.assertEqual((b[0]["scroll"], b[1]["scroll"]), (37.0, 111.0))

    def test_box_arrow_held_repeats(self):
        """A held on an arrow scrolls again by the Menu's arrow rule: when its pointed time (from A going down) is
        past 59 frames and a multiple of 20, so at 60 and 80 frames (the hold's frames 59 and 79, as the hold
        starts 20 ms after A), until no rows are left that way (five rows: three scrolls). The arrow, hidden at
        the bottom, keeps the focus (the pointer is still on it) and takes no press: A types nothing. The pointer
        off it stops the repeats."""
        start = ["controls:1", f"start:{PRESETS['default']}:0:{self.FIVE}", "wait:20"]
        s = self.run_kbd(self.boxed, "advance:fake", *start, self.P_DOWN, "a", "hold:1800", "a", "wait:300")
        self.assertEqual(s[-3]["hold"], {"frames": 108, "starts": [59, 79]})
        self.assertEqual((s[-1]["focus"], s[-1]["text"]), ("P_txtScrll_DOWN", self.FIVE))
        b = self.box(*start, self.P_DOWN, "a", "hold:1800", "box")
        self.assertEqual((b[0]["scroll"], b[0]["down"]), (111.0, 0))
        self.assertEqual(self.arrow_sts(*start, self.P_DOWN, "a", "hold:1800", self.DOWN), [("P_txtScrll_DOWN", "off")])
        self.assertEqual(self.fb("advance:fake", *start, self.P_DOWN, "a", "fb", "hold:1800", "a", "fb",
                                 arc=self.boxed)[1:], [["scroll:1", "scroll:1"]])
        # A held without the pointer on the arrow: one press, no repeat.
        s = self.run_kbd(self.boxed, "advance:fake", *start, self.P_DOWN, "a", "p:0:0", "hold:1800")
        self.assertEqual(s[-1]["hold"]["starts"], [])

    def test_row_limit_by_displayed_rows(self):
        """The row limit counts the box's rows (the Menu's isOverRowLimit after every command): rows=2 in a field
        whose one line wraps into two, Enter at the end would start a third: by the Menu's rule the line feed goes
        in and the text is cut where row 3 would start (the line feed), TYPE then REFUSED; mid-text the line feed
        and the rest go. A letter at the end of the last row that does not fit, or that makes its word move: cut
        the same. refuse_past_limit refuses the key whole instead, mid-text too. Without an advance the text's
        lines count."""
        enter = f"p:{-ENG_XY[0]}:{ENG_XY[1]}"
        b47 = f"{'a' * 40} {'b' * 47}"   # row 1: 47 b's, pen to 471: a 48th would reach 491
        for refuse in (0, 1):
            start = ["advance:fake", "controls:1", "opt:rows=2", f"opt:refuse={refuse}",
                     f"start:{PRESETS['default']}:0:{b47}", "wait:20"]
            s = self.run_kbd(self.boxed, *start, enter, "a")
            self.assertEqual((s[-1]["text"], s[-1]["cursor"]), (b47, len(b47)), refuse)
            self.assertEqual(self.fb(*start, enter, "fb", "a", "fb", arc=self.boxed)[1], ["type:0", "refused:1"])
            s = self.run_kbd(self.boxed, *start, *["l"] * 5, enter, "a")
            want = (b47[:-5], len(b47) - 5) if not refuse else (b47, len(b47) - 5)
            self.assertEqual((s[-1]["text"], s[-1]["cursor"]), want, refuse)
        # A key that makes the last row's word move: what of it still fits stays (all of it here).
        c8 = f"{'a' * 40} {'b' * 39} {'c' * 8}"   # row 1: 40 + 8, the pen to 481: a 9th letter moves the word
        start = ["advance:fake", "controls:1", "opt:rows=2", f"start:{PRESETS['default']}:0:{c8}", "wait:20"]
        s = self.run_kbd(self.boxed, *start, "a")
        self.assertEqual(s[-1]["text"], c8)
        s = self.run_kbd(self.boxed, *start, "l", "l", "a")   # mid-word: the word's last letter no longer fits
        self.assertEqual((s[-1]["text"], s[-1]["cursor"]), (c8[:-2] + "q" + c8[-2], len(c8) - 1))
        # Under the limit nothing is cut; without an advance, the lines.
        s = self.run_kbd(self.boxed, "advance:fake", "opt:rows=3", f"start:{PRESETS['default']}:0:{b47}", "wait:20",
                         enter, "a")
        self.assertEqual(s[-1]["text"], b47 + "\\n")
        s = self.run_kbd(self.boxed, "opt:rows=2", f"start:{PRESETS['default']}:0:ab%0Acd", "wait:20", enter, "a")
        self.assertEqual(s[-1]["text"], "ab\\ncd")

    def test_row_limit_refuse_lets_a_prefilled_text_shrink(self):
        """A caller's text over the row limit (not cut at the start) under refuse_past_limit: rows=1 (word wrap off,
        48 characters a row) and a text of two rows. - (Backspace under the Menu's controls) deletes, the text still
        over the limit and not cut, DELETE alone; Enter, which would start a third row, is refused whole, TYPE then
        REFUSED. Under the Menu's rule the first change cuts the text to its first row."""
        enter = f"p:{-ENG_XY[0]}:{ENG_XY[1]}"
        b47 = f"{'a' * 40} {'b' * 47}"
        start = ["advance:fake", "controls:1", "opt:rows=1", "opt:refuse=1", f"start:{PRESETS['default']}:0:{b47}",
                 "wait:20"]
        s = self.run_kbd(self.boxed, *start, "-", "-")
        self.assertEqual((s[-1]["text"], s[-1]["cursor"]), (b47[:-2], len(b47) - 2))
        s = self.run_kbd(self.boxed, *start, "-", enter, "a")
        self.assertEqual((s[-1]["text"], s[-1]["cursor"]), (b47[:-1], len(b47) - 1))
        fb = self.fb(*start, "fb", "-", "fb", enter, "fb", "a", "fb", arc=self.boxed)
        self.assertEqual((fb[1], fb[3]), (["delete:0"], ["type:0", "refused:1"]))
        s = self.run_kbd(self.boxed, *start[:3], "opt:refuse=0", *start[4:], "-")
        self.assertEqual(s[-1]["text"], b47[:48])

    @REAL
    @unittest.skipUnless(os.environ.get("WIIFMT_FONT"), "set WIIFMT_FONT to the Wii's wbf1.brfna")
    def test_real_box_scrolls_by_its_rows(self):
        """In the Wii's T_2l_TextBox (488 x 76, 37 a row) and font: a text of more than two rows opens on the first
        two; Left brings the window to the last two, 37 units a row; Up lands on the row above; the text pane is
        cut by its own rectangle."""
        font = os.environ["WIIFMT_FONT"]
        text = ("The quick brown fox jumps over the lazy dog " * 4).strip()
        start = [f"advance:{font}", "controls:1", f"start:{PRESETS['default']}:0:{text}", "wait:20"]
        b = self.box(*start, "box", "l", "wait:300", "box", "u", "box", arc=MENU_U8)
        n = b[0]["rows"]
        self.assertGreater(n, 2)
        self.assertEqual((b[0]["held"], b[0]["first"], b[0]["scroll"], b[0]["caret"]), (2, 0, 0.0, n - 1))
        self.assertEqual((b[1]["first"], b[1]["scroll"], b[1]["up"], b[1]["down"]), (n - 2, 37.0 * (n - 2), 1, 0))
        self.assertEqual(b[2]["caret"], n - 2)
        pane = self.real_items(*start, "l", "wait:300")[("textbox", "T_2l_TextBox")]
        self.assertEqual(pane["clip"], pane["rect"])

    @REAL
    @unittest.skipUnless(os.environ.get("WIIFMT_FONT"), "set WIIFMT_FONT to the Wii's wbf1.brfna")
    def test_real_box_arrows_fade_and_scroll(self):
        """In the Wii's text box (fs_VK_textBox_a) and font: a text of more than two rows fades the down arrow in
        (Fade_IN, 11 frames, then normal), the up arrow Off; the down arrow plays the up arrow's entries (the files
        have no others), so its picture's alpha goes 0 to 255 too. Pointed it goes Focus-IN; A scrolls a row (37
        units) and plays Pushed; at the bottom the up arrow has faded in and the down arrow out (Fade_OUT, 10
        frames, then Off at alpha 0)."""
        font = os.environ["WIIFMT_FONT"]
        text = ("The quick brown fox jumps over the lazy dog " * 4).strip()
        start = [f"advance:{font}", "controls:1", f"start:{PRESETS['default']}:0:{text}"]
        got = self.appear_log(MENU_U8, *start, self.UP, self.DOWN, "wait:300", self.UP, self.DOWN)
        self.assertEqual([g[1:] for g in got if g[0] == "st"],
                         [("P_txtScrll_UP", "off"), ("P_txtScrll_DOWN", "fade_in"),
                          ("P_txtScrll_UP", "off"), ("P_txtScrll_DOWN", "normal")])

        def alpha(items, pane):   # the picture's alpha as drawn, 0 when it is not drawn (alpha 0)
            return round(items[("textbox", pane)]["alpha"] * 255) if ("textbox", pane) in items else 0

        # normal's one frame is its frame 0: the alpha between its keys -10:0 and 1:255, 249
        items = self.real_items(*start, "wait:300")
        self.assertEqual((alpha(items, "P_txtScrll_UP"), alpha(items, "P_txtScrll_DOWN")), (0, 249))
        graph = self.nav(MENU_U8, *start, "wait:300")
        x, y, w, h = graph["P_txtScrll_DOWN"]["rect"]
        down = f"p:{x + w / 2:.1f}:{y + h / 2:.1f}"
        got = self.appear_log(MENU_U8, *start, "wait:300", down, self.DOWN, "a", self.DOWN)
        self.assertEqual([g[2] for g in got if g[0] == "st"], ["focus_in", "pushed"])
        b = self.box(*start, "wait:300", down, "a", "wait:300", "box", arc=MENU_U8)
        self.assertEqual((b[0]["scroll"], b[0]["up"]), (37.0, 1))
        # To the bottom with the caret, then the arrows' fades end: up shown, down Off.
        end = [*start, "wait:300", "l", "wait:300", "wait:300"]
        got = self.appear_log(MENU_U8, *end, self.UP, self.DOWN)
        self.assertEqual([g[1:] for g in got if g[0] == "st"],
                         [("P_txtScrll_UP", "normal"), ("P_txtScrll_DOWN", "off")])
        items = self.real_items(*end)
        self.assertEqual((alpha(items, "P_txtScrll_UP"), alpha(items, "P_txtScrll_DOWN")), (249, 0))

    @REAL
    @unittest.skipUnless(os.environ.get("WIIFMT_FONT"), "set WIIFMT_FONT to the Wii's wbf1.brfna")
    def test_real_wrap_in_the_wiis_font(self):
        """In the Wii's T_2l_TextBox (488 units, the font at 32 with a spacing of -1) and font: each row ends
        where the Menu's rule ends it. Every row fits (its pen, from 1, stays short of 488), and the word after a
        wrapped row would have crossed the edge; a long word breaks at the character. The keyboard shows the
        same rows."""
        font = os.environ["WIIFMT_FONT"]
        text = "The quick brown fox jumps over the lazy dog and keeps running far away from here"
        rows = self.rows(488, text, font=(font, 32, -1))

        def pen(s):   # where the pen ends after s from a row's start (the advances with the spacing)
            w = float(self.host("width", font, 32, s).split()[-1]) if s else 0.0
            return 1 + w - len(s)

        self.assertGreater(len(rows), 1)
        for (s, e, brk), nxt in zip(rows, rows[1:] + [None]):
            self.assertLess(pen(text[s:e].rstrip(" ")), 488, text[s:e])
            if brk == "wrap":
                self.assertEqual(text[e - 1], " ", "a row ends after a space")
                self.assertGreaterEqual(pen(text[s:e] + text[e:].split(" ")[0]), 488, text[s:e])
        long = "x" * 60
        rows = self.rows(488, long, font=(font, 32, -1))
        self.assertGreater(len(rows), 1)
        self.assertLess(pen(long[:rows[0][1]]), 488)
        self.assertGreaterEqual(pen(long[:rows[0][1] + 1]), 488)
        out = self.host("run", MENU_U8, f"advance:{font}", f"start:{PRESETS['default']}:0:{text}", "wait:20", "rows")
        self.assertIn("rows %d %s " % (len(self.rows(488, text, font=(font, 32, -1))), " ".join(
            f"{s}-{e}:{b[0]}" for s, e, b in self.rows(488, text, font=(font, 32, -1)))), out)

    def test_enter_only_with_line_feed(self):
        """A field without the line feed option has no Enter key (the Menu's setLineFeedButton(0)): hidden, not a
        button; a letter and DEFAULT have it."""
        for kind, shown in (("normal", "0"), ("letter", "1")):
            start = [f"start:{TYPES[kind]}", "wait:20"]
            self.assertEqual(self.shown(PART_QWERTY, "P_key_LF", *start), shown, kind)
            self.assertEqual("P_key_LF" in self.nav(self.small, *start), shown == "1", kind)
        self.assertEqual(self.shown(PART_QWERTY, "P_key_LF", f"preset:{PRESETS['default']}", "wait:20"), "1")

    @REAL
    def test_real_typed_text_is_blue(self):
        """The typed text is blue 0x0072FF in both boxes, as the Menu draws it: the big box's file has that colour,
        the normal box's (dark grey) is tinted."""
        for kind, part in (("normal", "textbox"), ("big", "bigbox")):
            scene = self.run_kbd(MENU_U8, f"start:{TYPES[kind]}:0:abc", "wait:20", "scene")[-1]["scene"]
            text = [it for it in scene if it["pane"] == "T_2l_TextBox" and it["part"] == part]
            self.assertEqual([it["text"] for it in text], ["abc"], kind)
            if kind == "normal":
                self.assertEqual(text[0]["tint"], "0072ffff")

    @REAL
    def test_real_enter_and_dot_keys(self):
        """On the Wii's files: QWERTY's Enter (P_key_LF) and the phone pad's (W_CPkey_LF) are drawn for a letter
        and not for a field without line feed; the number pad's dot key (W_CPkey_11, labelled ".") right of the 0
        for an IP address only."""
        def drawn(kind, *tokens):
            return {it["pane"]: it for it in self.run_kbd(MENU_U8, f"start:{TYPES[kind]}", "wait:20", *tokens,
                                                          "scene")[-1]["scene"]}
        phone = ("p:32:184", "a", "wait:300")
        self.assertIn("P_key_LF", drawn("letter"))
        self.assertNotIn("P_key_LF", drawn("normal"))
        self.assertIn("W_CPkey_LF", drawn("letter", *phone))
        self.assertNotIn("W_CPkey_LF", drawn("normal", *phone))
        dot = drawn("numeric_dot")
        self.assertEqual(dot["T_CPkey_11"]["text"], ".")
        key, zero = dot["W_CPkey_11"]["rect"], dot["W_CPkey_10"]["rect"]
        self.assertGreater(key[0], zero[0], "right of the 0")
        self.assertAlmostEqual(key[1], zero[1], 1, "in its row")
        self.assertNotIn("W_CPkey_11", drawn("numeric"))

    @REAL
    def test_real_number_entry(self):
        """On the Wii's files: the parts the number entry draws, in order (background, number box, toolbar, phone
        pad); the box and (for a Wii Number) its separator bars as the file has them at 4:3, narrowed about the middle at 16:9 by the
        widescreen rule alone (they are location adjusted; no factor of kbdui's own); no tabs, Eng, More, Enter,
        keys 9 and 11 or board switch; "Quit" and "OK"; the D-pad and the pointer on the places
        tests/wii/wii_kbdtest.py steers to; the PIN's mask."""
        def parts(scene):
            out = []
            for it in scene:
                if not out or out[-1] != it["part"]:
                    out.append(it["part"])
            return out

        s = self.number("scene", arc=MENU_U8)
        scene = s[-1]["scene"]
        self.assertEqual(parts(scene), ["bg", "bigbox", "toolbar", "phone"])
        panes = {it["pane"]: it for it in scene}
        for name in ("W_TextBox_00", "W_CPkey_DELETE", "W_CPkey_10", *(f"W_CPkey_{i:02d}" for i in range(9))):
            self.assertIn(name, panes)
        for name in ("W_ChngTag_00", "W_prdcModeBT_EU", "W_othersBT_EU", "W_CPkey_LF", "W_CPkey_09", "W_CPkey_11",
                     "P_kyChng_QWERTY", "P_keyChange", "P_sprtBarKOR_00", "T_title_textJPN", "P_txtScrll_UP",
                     "P_sprtBar_00", "P_sprtBar_01", "P_sprtBar_02"):
            self.assertNotIn(name, panes)
        self.assertEqual(panes["T_title_text"]["text"], "", "the title holds the hint, and there is none")
        self.assertEqual((panes["T_BT_cancel"]["text"], panes["T_BT_confirm"]["text"]), ("Quit", "OK"))
        self.assertEqual([panes[f"T_CPkey_{i:02d}"]["text"] for i in (0, 1, 2, 3, 4, 5, 6, 7, 8, 10)],
                         list("1234567890"))
        for wide, sx in ((False, 1.0), (True, NARROW)):
            boxed = {it["pane"]: it for it in self.number("scene", kind="wii_number", arc=MENU_U8,
                                                          wide=wide)[-1]["scene"]}
            box = boxed["W_TextBox_00"]["rect"]
            self.assertAlmostEqual(box[2], 504 * sx, 1, wide)          # the file's 504
            self.assertAlmostEqual(box[0] + box[2] / 2, 0.0, 1, wide)  # about the middle
            bars = [boxed[f"P_sprtBar_{i:02d}"]["rect"] for i in range(3)]
            self.assertAlmostEqual(bars[1][0] - bars[0][0], 117.0 * sx, 1, wide)
            key = boxed["W_CPkey_04"]["rect"]
            self.assertAlmostEqual(key[2], 116.0, 1, "the keys are not adjusted: as wide at 16:9")
        # the D-pad down the right column, past the 9 to OK (under it; the 0 is under the 8), along the toolbar to
        # Quit, up to the 7 over it, right to the 8, down to the 0; the pointer on each key types its digit; the
        # same at 16:9 (the keys keep their width, and the toolbar's plates narrowed about their centres still
        # stand under the same keys)
        for wide in (False, True):
            s = self.number("r", "d", "d", "d", "l", "u", "r", "d", *self.digits("1234567890"), arc=MENU_U8,
                            wide=wide)
            self.assertEqual([x["focus"] for x in s[1:9]],
                             ["W_CPkey_02", "W_CPkey_05", "W_CPkey_08", "P_BT_confirm", "P_BT_cancel", "W_CPkey_06",
                              "W_CPkey_07", "W_CPkey_10"], wide)
            self.assertEqual(s[-1]["text"], "1234567890")
        points = [x for x in s if x["token"].startswith("p:")]
        self.assertEqual([x["focus"] for x in points], [DIGIT_PANE[int(d)] for d in "1234567890"])
        for at, name in ((DELETE_XY, "W_CPkey_DELETE"), (QUIT_XY, "P_BT_cancel"), (OK_XY, "P_BT_confirm")):
            self.assertEqual(self.number(f"p:{at[0]}:{at[1]}", arc=MENU_U8)[-1]["focus"], name)
        s = self.number(*self.digits("12"), "scene", kind="pin", limit=4, arc=MENU_U8)
        text = [it for it in s[-1]["scene"] if it["pane"] == "T_2l_TextBox"]
        self.assertEqual(text[0]["text"], "**")
        self.assertEqual(len([it for it in s[-1]["scene"] if it["pane"] == "(caret)"]), 1)

    # ---- the dictionary dialog ----

    def dialog(self, *tokens, dicts=f"0:{0b011}:-1", initial="", arc=None, wait=20, wide=False):
        """A letter keyboard with the dictionaries `dicts` (group:mask:saved; by default English and French have word
        lists, Spanish not), its Eng button pressed: the steps from the press on. `wait` lets the fade in end."""
        eng = REAL_ENG_XY if arc else ENG_XY
        start = f"start:{TYPES['normal']}:0" + (f":{initial}" if initial else "")
        s = self.run_kbd(arc or self.small, f"dicts:{dicts}", start, "wait:20", f"p:{eng[0]}:{eng[1]}", "a",
                         f"wait:{wait}", *tokens, wide=wide)
        self.assertEqual(s[2]["focus"], "W_USEU_prdc_lang")
        return s[3:]

    def test_dict_opens_modal_on_the_one_in_use(self):
        """Eng opens the dialog (modal) with no buttons while it fades in; then the toggle in use has the focus, and
        only the toggles with a word list are buttons (Spanish has none here)."""
        s = self.dialog()
        self.assertEqual((s[0]["modal"], s[0]["buttons"], s[0]["focus"]), (PART_DICT, 0, "-"), "fading in")
        self.assertEqual((s[1]["modal"], s[1]["buttons"], s[1]["focus"]), (PART_DICT, 2, "P_PRDC_US_US"))
        self.assertEqual(s[1]["dict"], 0)

    def test_dict_pick_changes_the_dictionary_and_the_label(self):
        """The D-pad to Français and A: the dialog fades out, the focus goes back to Eng, the dictionary is French
        and Eng says "Fra"; the D-pad cannot reach Español (no word list) nor leave the dialog."""
        s = self.dialog("r", "r", "d", "u", "a", "wait:20")
        self.assertEqual([x["focus"] for x in s[2:6]], ["P_PRDC_US_Fre"] * 4)
        self.assertEqual((s[6]["modal"], s[6]["buttons"], s[6]["dict"]), (PART_DICT, 0, 1), "fading out")
        self.assertEqual((s[7]["modal"], s[7]["focus"], s[7]["dict"]), (-1, "W_USEU_prdc_lang", 1))
        tokens = [f"dicts:0:{0b011}:-1", f"start:{TYPES['normal']}", "wait:20", f"p:{ENG_XY[0]}:{ENG_XY[1]}", "a",
                  "wait:20"]
        self.assertEqual(self.text_of(PART_QWERTY, "T_USEU_prdc_lang", *tokens[:3]), "Eng")
        self.assertEqual(self.text_of(PART_QWERTY, "T_USEU_prdc_lang", *tokens, "r", "a", "wait:20"), "Fra")

    def test_dict_b_closes_it_unchanged(self):
        """B closes it as it was: the dictionary, and the text (B is not backspace while it is open); +, 2 and - do
        nothing in it."""
        s = self.dialog("r", "+", "2", "-", "b", "wait:20", initial="ab")
        self.assertTrue(all(x["text"] == "ab" and x["shift"] == 0 for x in s))
        self.assertEqual(len({x["predict"] for x in s}), 1)
        self.assertEqual((s[-1]["modal"], s[-1]["dict"], s[-1]["focus"]), (-1, 0, "W_USEU_prdc_lang"))

    def test_dict_pointer_stays_in_the_dialog(self):
        """Modal: the pointer on a key of the board under it focuses nothing new; on a toggle (its B_ pane) it
        focuses that toggle."""
        s = self.dialog("p:0:0", "p:0:85")
        self.assertEqual([x["focus"] for x in s[1:]], ["P_PRDC_US_US", "P_PRDC_US_US", "P_PRDC_US_Fre"])

    def test_dict_saved_choice(self):
        """The saved byte wins when its dictionary has a word list; else the group's first (the console's)."""
        self.assertEqual(self.dialog(dicts=f"0:{US_ALL}:2")[1]["focus"], "P_PRDC_US_Spa")
        self.assertEqual(self.dialog(dicts=f"0:{US_ALL}:2")[1]["dict"], 2)
        self.assertEqual(self.dialog(dicts=f"0:{0b011}:2")[1]["dict"], 0, "Spanish has no word list")
        self.assertEqual(self.dialog(dicts=f"0:{US_ALL}:4")[1]["dict"], 0, "German is not of the US group")

    def test_dict_without_word_lists(self):
        """No word list at all: Eng says "---", the dialog shows the three greyed with no buttons, and B closes it."""
        tokens = ["dicts:0:0:-1", f"start:{TYPES['normal']}", "wait:20"]
        self.assertEqual(self.text_of(PART_QWERTY, "T_USEU_prdc_lang", *tokens), "---")
        s = self.dialog("b", "wait:20", dicts="0:0:-1")
        self.assertEqual((s[1]["modal"], s[1]["buttons"]), (PART_DICT, 0))
        self.assertEqual(s[-1]["modal"], -1)

    def test_dict_eu_group(self):
        """The EU group: six toggles, English (ENUK) first, the captions in each language."""
        s = self.dialog(dicts=f"1:{EU_ALL}:-1")
        self.assertEqual((s[1]["buttons"], s[1]["focus"], s[1]["dict"]), (6, "P_PRDC_EU_UK", 3))
        tokens = [f"dicts:1:{EU_ALL}:-1", f"start:{TYPES['normal']}", "wait:20", f"p:{ENG_XY[0]}:{ENG_XY[1]}", "a",
                  "wait:20"]
        for d in range(3, 9):
            self.assertEqual(self.text_of(PART_DICT, f"T_PRDC_{DICTS[d]}", *tokens), CAPTIONS[d])

    # ---- the controls (kbdui_setting.controls: KBDUI_CONTROLS_KBDUI 0, KBDUI_CONTROLS_MENU 1) ----

    def menu(self, *tokens, arc=None):
        """A keyboard under the Wii Menu's controls: the steps."""
        return self.run_kbd(arc or self.small, "controls:1", *tokens)

    def test_menu_minus_deletes_and_repeats(self):
        """The Wii Menu's controls: - is backspace; held, it deletes again 29 frames after it went down, then every
        9 (483 ms, 150 ms), and stops when let go. Under kbdui's controls - is T9's next word: the text stays."""
        tokens = [f"start:{TYPES['normal']}:0:abcdefghij", "wait:20", "-", "down:-", "wait:400", "wait:60", "wait:100",
                  "wait:20", "up:-", "wait:1000"]
        s = self.menu(*tokens)
        self.assertEqual([x["text"] for x in s[2:]], ["abcdefghi", "abcdefgh", "abcdefgh", "abcdefg", "abcdefg", "abcdef",
                                                      "abcdef", "abcdef"])
        self.assertTrue(all(x["text"] == "abcdefghij" for x in self.run_kbd(self.small, *tokens)))

    def test_menu_dpad_moves_the_caret(self):
        """The Wii Menu's controls: the D-pad moves the caret, not the focus (the pointer alone moves that), and
        repeats while held; in one line Up and Down stay. Under kbdui's controls it moves the focus."""
        s = self.menu(f"start:{TYPES['normal']}:0:abc", "wait:20", "l", "l", "r", "down:l", "wait:500", "up:l", "u",
                      "d")
        self.assertEqual([x["cursor"] for x in s[2:]], [2, 1, 2, 1, 0, 0, 0, 0])
        self.assertTrue(all(x["focus"] == "P_key_11" and x["text"] == "abc" for x in s[1:]))
        s = self.run_kbd(self.small, f"start:{TYPES['normal']}:0:abc", "wait:20", "r")
        self.assertEqual((s[-1]["focus"], s[-1]["cursor"]), ("P_key_12", 3))

    def test_menu_up_and_down_go_by_lines(self):
        """In a letter (line feeds) Up and Down take the caret to the line before or after, in the same column or at
        the end of a shorter line."""
        s = self.menu(f"start:{TYPES['letter']}:0:abc\nde", "wait:20", "u", "u", "r", "d", "d")
        self.assertEqual(s[1]["cursor"], 6)
        self.assertEqual([x["cursor"] for x in s[2:]], [2, 2, 3, 6, 6])
        self.assertTrue(all(x["text"] == "abc\\nde" for x in s))

    def test_menu_right_at_the_end_types_a_space_in_a_letter(self):
        """Right at the end of the text types a space in a letter (the Menu's mbRightWithSpace), not in a one-line
        field (configNormalWithoutLineFeed clears it)."""
        for kind, text in (("letter", "ab "), ("normal", "ab")):
            s = self.menu(f"start:{TYPES[kind]}:0:ab", "wait:20", "r")
            self.assertEqual((s[-1]["text"], s[-1]["cursor"]), (text, len(text)), kind)

    def test_menu_b_held_is_shift(self):
        """The Wii Menu's controls: B held on QWERTY is Shift for every key pressed meanwhile (the Shift layer), and
        off once let go; B itself presses nothing there. Under kbdui's controls B is backspace."""
        s = self.menu(f"start:{TYPES['normal']}:0:x", "wait:20", "down:b", "a", "a", "up:b", "a")
        self.assertEqual([(x["layer"], x["text"]) for x in s[2:]],
                         [(2, "x"), (2, "xQ"), (2, "xQQ"), (0, "xQQ"), (0, "xQQq")])
        self.assertTrue(all(x["shift"] == 0 for x in s))
        self.assertEqual(self.run_kbd(self.small, f"start:{TYPES['normal']}:0:x", "wait:20", "b")[-1]["text"], "")

    def test_menu_b_on_a_phone_key_goes_back(self):
        """The Wii Menu's controls: B on a phone pad key steps back through its characters, from its last (key 2:
        2, C, B), and A steps forward again. Under kbdui's controls B is backspace."""
        tokens = ["memo:-1:1:0:2:0", "opt:first=-1", f"start:{TYPES['normal']}", "wait:20", "b", "b", "b", "a"]
        s = self.menu(*tokens)
        self.assertEqual((s[1]["board"], s[1]["focus"], s[1]["mode"]), (PHONE, "W_CPkey_01", 0))
        self.assertEqual([x["text"] for x in s[2:]], ["2", "C", "B", "C"])
        self.assertTrue(all(x["text"] == "" for x in self.run_kbd(self.small, *tokens)[:-1]))

    def test_menu_dialog_takes_the_dpad_and_b(self):
        """A dialog is the same under the Wii Menu's controls: the D-pad moves its focus, B closes it (no backspace,
        no Shift), and a B still held after it has gone is not Shift on the board under it."""
        s = self.menu(f"dicts:0:{0b011}:-1", f"start:{TYPES['normal']}:0:ab", "wait:20", f"p:{ENG_XY[0]}:{ENG_XY[1]}",
                      "a", "wait:20", "r", "down:b", "wait:600", "up:b")
        self.assertEqual((s[4]["modal"], s[4]["focus"]), (PART_DICT, "P_PRDC_US_US"))
        self.assertEqual(s[5]["focus"], "P_PRDC_US_Fre")
        self.assertEqual(s[6]["modal"], PART_DICT, "fading out")
        self.assertEqual((s[7]["modal"], s[7]["layer"], s[7]["dict"]), (-1, 0, 0))
        self.assertTrue(all(x["text"] == "ab" and x["cursor"] == 2 for x in s))

    @REAL
    def test_real_menu_b_held_lights_shift(self):
        """On the Wii's QWERTY board B held lights the Shift key by its own animations: toggleON_Focus-OUT to the lit
        rest (normal_toggle-ON: the white's blue 32, scale 1); let go, toggle-OFF back to the blue 255. B going down
        again over a Shift its key lit plays toggleON_Focus-OUT again (the Menu's updateInput, event 10), and let go
        while that plays, it plays on to rest. No tint."""
        sh = self.SHIFT
        got = self.toggle_looks(sh, "down:b", sh, "wait:300", sh, "scene", "up:b", sh, "wait:300", sh, "scene",
                                controls=1)
        self.assertEqual(got, [("P_key_SHIFT", "normal"), ("P_key_SHIFT", "on_focus_out"), ("P_key_SHIFT", "on_normal"),
                               ("look", "P_key_SHIFT", 32, 94.0, "00000000"), ("P_key_SHIFT", "toggle_off"),
                               ("P_key_SHIFT", "normal"), ("look", "P_key_SHIFT", 255, 94.0, "00000000")])
        # Shift's own key lights it (the pointer on it), the pointer goes, then B
        got = self.toggle_looks("p:-227:55", "a", "wait:400", "p:-232:-15", "wait:300", sh, "down:b", sh, "up:b", sh,
                                "wait:300", sh, controls=1)
        self.assertEqual([s for _, s in got], ["on_normal", "on_focus_out", "on_focus_out_off", "normal"])

    @REAL
    def test_real_menu_symbols_window_takes_the_dpad_and_minus_deletes(self):
        """Under the Wii Menu's controls the symbols window's D-pad moves its focus (kbdui's addition: the Menu's
        does nothing there) and never the caret; - still deletes, repeating, as the Menu's EditMemoState::updateInput
        runs updateInputCommon before the window (issue #31); B closes nothing."""
        s = self.menu(f"start:{TYPES['normal']}:0:abcd", "wait:20", "p:186:129", "a", "wait:1000", "r", "l", "u", "-",
                      "down:-", "wait:400", "wait:60", "up:-", "b", arc=MENU_U8)
        self.assertEqual((s[4]["board"], s[4]["focus"]), (1, "P_SGNkey_00"))
        self.assertNotEqual(s[5]["focus"], "P_SGNkey_00")
        self.assertEqual(s[6]["focus"], "P_SGNkey_00")
        self.assertTrue(all(x["text"] == "abcd" and x["cursor"] == 4 for x in s[:8]))
        self.assertEqual([x["text"] for x in s[8:]], ["abc", "ab", "ab", "a", "a", "a"])
        self.assertTrue(all(x["board"] == 1 for x in s[4:]), "the window stays open")

    # ---- A held on a key: Backspace and Space repeat (KU_KEY_REPEAT_*: 36 frames, then every 9) ----

    def held_a(self, arc, setup, steps, controls=1):
        """A goes down after the `setup` tokens (frame 0), and stays held through `steps`: (frame, token, query...),
        each token one update on that frame after A went down ("wait" for just the update; another token such as
        p:X:Y or up:a gets a wait before it to bring the clock there), then its queries (st:P:PANE). Returns a
        record for A's going down and for each step: {"text", "focus", "st": {pane: state}, "fb": [name:arg]}."""
        args, rel = [f"controls:{controls}", *setup, "fb", "down:a", "fb"], 20   # the host adds 20 ms an update
        for frame, token, *queries in steps:
            ms = frame * 1000 // 60 + 1   # just past the frame's start, so the float clock counts it
            if token == "wait":
                args.append(f"wait:{ms - rel}")
            else:
                self.assertGreaterEqual(ms - 20 - rel, 0, "steps too close")
                args += [f"wait:{ms - 20 - rel}", token]
            rel = ms + 20
            args += [*queries, "fb"]
        records, cur = [], {"st": {}}
        for line in self.host("run", arc, *args).splitlines():
            m = STATE_RE.match(line)
            if m:
                cur["text"], cur["focus"] = m.group(21), m.group(4)
            elif line.startswith("st "):
                cur["st"][line.split()[1]] = line.split()[2]
            elif line.startswith("fb"):
                cur["fb"] = [] if line == "fb -" else line.split()[1:]
                records.append(cur)
                cur = {"st": {}}
        return records[1:]   # the setup's fb dropped

    # The Wii's QWERTY Backspace and Space (centres in the plane), and the frames the tests look at: the one before
    # the first repeat, the first, then each of the next two and the frame before it.
    REAL_DELETE, REAL_SPACE = "p:236:-50", "p:21:90"
    REPEAT_FRAMES = (35, 36, 44, 45, 53, 54)

    @REAL
    def test_real_held_a_repeats_backspace_and_space(self):
        """On the Wii's QWERTY board A held on Backspace deletes again 36 frames after it went down (not at 35),
        then every 9 (45, 54), each repeat a DELETE; on Space it types a space each time, a TYPE. Under both
        controls."""
        steps = [(f, "wait") for f in self.REPEAT_FRAMES]
        for controls in (1, 0):
            start = [f"start:{TYPES['normal']}:0:abcdefgh", "wait:20", self.REAL_DELETE]
            got = self.held_a(MENU_U8, start, steps, controls=controls)
            self.assertEqual([len(r["text"]) for r in got], [7, 7, 6, 6, 5, 5, 4], controls)
            self.assertEqual([r["fb"] for r in got], [["delete:0"], [], ["delete:0"], [], ["delete:0"], [],
                                                      ["delete:0"]], controls)
            got = self.held_a(MENU_U8, [f"start:{TYPES['normal']}", "wait:20", self.REAL_SPACE], steps,
                              controls=controls)
            self.assertEqual([r["text"].count(" ") for r in got], [1, 1, 2, 2, 3, 3, 4], controls)
            self.assertEqual([r["fb"] for r in got], [["type:0"], [], ["type:0"], [], ["type:0"], [], ["type:0"]],
                             controls)

    @REAL
    def test_real_held_a_restarts_pushed_each_repeat(self):
        """Each repeat presses the key again from its Pushed's frame 0 (the Menu's changeAnimation): the first
        press's Pushed (20 frames) has ended in Roll-over by frame 35, the repeat at 36 is Pushed again, and the
        one at 54 runs its own 20 frames after A is let go (Pushed at 72, Roll-over by 76), where the one at 36
        would have ended at 56."""
        k = f"st:{PART_QWERTY}:P_key_DELETE"
        got = self.held_a(MENU_U8, [f"start:{TYPES['normal']}:0:abcdefgh", "wait:20", self.REAL_DELETE],
                          [(35, "wait", k), (36, "wait", k), (45, "wait", k), (54, "wait", k), (57, "up:a", k),
                           (72, "wait", k), (76, "wait", k)])
        self.assertEqual([r["st"].get("P_key_DELETE") for r in got[1:]],
                         ["roll_over", "pushed", "pushed", "pushed", "pushed", "pushed", "roll_over"])
        self.assertEqual(len(got[-1]["text"]), 4, "three repeats, then none after A is let go")

    def test_held_a_letter_presses_once(self):
        """A held on a letter types it once, under both controls; so does a digit of the number pad."""
        steps = [(f, "wait") for f in (36, 45, 54, 100)]
        for controls in (1, 0):
            got = self.held_a(self.small, [f"start:{TYPES['normal']}", "wait:20", "p:-40:0"], steps, controls=controls)
            self.assertEqual([r["text"] for r in got], ["q"] * 5, controls)
            self.assertEqual([r["fb"] for r in got], [["type:0"]] + [[]] * 4, controls)
            x, y = DIGIT_XY[3]
            got = self.held_a(self.small, [f"start:{TYPES['numeric']}", "wait:20", f"p:{x}:{y}"], steps,
                              controls=controls)
            self.assertEqual([r["text"] for r in got], ["3"] * 5, controls)

    def test_held_a_number_and_phone_pad_backspace_repeat(self):
        """The number pad's Backspace (W_CPkey_DELETE) repeats at 36, 45, 54 under both controls, and so does the
        phone pad's."""
        x, y = DELETE_XY
        steps = [(f, "wait") for f in self.REPEAT_FRAMES]
        for controls in (1, 0):
            got = self.held_a(self.small, [f"start:{TYPES['numeric']}:0:987654321", "wait:20", f"p:{x}:{y}"], steps,
                              controls=controls)
            self.assertEqual([r["text"] for r in got], ["98765432", "98765432", "9876543", "9876543", "987654",
                                                        "987654", "98765"], controls)
            phone = ["memo:-1:1:0:2:0", "opt:first=-1", f"start:{TYPES['normal']}:0:abcdefgh", "wait:20", f"p:{x}:{y}"]
            got = self.held_a(self.small, phone, steps, controls=controls)
            self.assertEqual(got[0]["focus"], "W_CPkey_DELETE")
            self.assertEqual([len(r["text"]) for r in got], [7, 7, 6, 6, 5, 5, 4], controls)

    def test_held_a_backspace_on_empty_text_refuses_each_repeat(self):
        """Backspace held with nothing to delete is REFUSED (the Menu's SE 8) at each repeat, every 9 frames, and
        nothing else: no FOCUS (no rumble)."""
        x, y = DELETE_XY
        got = self.held_a(self.small, [f"start:{TYPES['numeric']}:0:1", "wait:20", f"p:{x}:{y}"],
                          [(f, "wait") for f in (35, 36, 44, 45, 54, 63)])
        self.assertEqual([r["fb"] for r in got], [["delete:0"], [], ["refused:0"], [], ["refused:0"], ["refused:0"],
                                                  ["refused:0"]])

    def test_held_a_pointer_leaving_stops_and_returning_restarts(self):
        """The pointer leaving the held key (over no button) stops the repeats; back on it with A still held, they
        start again 36 frames after it came back (106 for 70), then every 9, and coming back is a point-in (FOCUS:
        the Menu's SE 4 and rumble). The pointer lost (the remote turned away) stops them too, but the key stays
        pointed: back on it is no FOCUS. Under kbdui's controls the D-pad taking the focus away and back does the
        same."""
        x, y = DELETE_XY
        start = [f"start:{TYPES['numeric']}:0:987654321", "wait:20", f"p:{x}:{y}"]
        got = self.held_a(self.small, start, [(36, "wait"), (40, f"p:{x}:100"), (45, "wait"), (60, "wait"),
                                              (70, f"p:{x}:{y}"), (105, "wait"), (106, "wait"), (115, "wait")])
        self.assertEqual([len(r["text"]) for r in got], [8, 7, 7, 7, 7, 7, 7, 6, 5])
        self.assertEqual((got[2]["fb"], got[5]["fb"], got[-1]["fb"]), ([], ["focus:1"], ["delete:0"]))
        got = self.held_a(self.small, start, [(36, "wait"), (40, "p:-"), (45, "wait"), (60, "wait"),
                                              (70, f"p:{x}:{y}"), (105, "wait"), (106, "wait"), (115, "wait")])
        self.assertEqual([len(r["text"]) for r in got], [8, 7, 7, 7, 7, 7, 7, 6, 5])
        self.assertEqual(got[5]["fb"], [], "lost, the key stayed pointed: no FOCUS back on it")
        got = self.held_a(self.small, start, [(36, "wait"), (40, "l"), (45, "wait"), (60, "wait"), (70, "r"),
                                              (105, "wait"), (106, "wait")], controls=0)
        self.assertEqual([r["focus"] for r in got[2:4]], ["W_CPkey_02"] * 2)
        self.assertEqual([len(r["text"]) for r in got], [8, 7, 7, 7, 7, 7, 7, 6])

    def test_held_a_sliding_onto_another_key_presses_nothing(self):
        """With A held, only the key it went down on repeats: slid from Backspace onto 3, nothing is typed or
        deleted, and back on Backspace the repeats start again; slid from 3 onto Backspace, nothing is deleted."""
        x, y = DELETE_XY
        tx, ty = DIGIT_XY[3]
        start = [f"start:{TYPES['numeric']}:0:987654321", "wait:20"]
        got = self.held_a(self.small, start + [f"p:{x}:{y}"],
                          [(36, "wait"), (40, f"p:{tx}:{ty}"), (45, "wait"), (100, "wait"), (110, f"p:{x}:{y}"),
                           (146, "wait")])
        self.assertEqual(got[2]["focus"], "W_CPkey_02")
        self.assertEqual([r["text"] for r in got], ["98765432", "9876543", "9876543", "9876543", "9876543", "9876543",
                                                    "987654"])
        got = self.held_a(self.small, start + [f"p:{tx}:{ty}"], [(10, f"p:{x}:{y}"), (36, "wait"), (45, "wait"),
                                                                 (100, "wait")])
        self.assertEqual(got[1]["focus"], "W_CPkey_DELETE")
        self.assertEqual([r["text"] for r in got], ["9876543213"] * 5)

    # ---- the pointer leaving a key (the Menu's ON_LEFT and ON_POINT) ----

    def looks(self, arc, *tokens):
        """kbdui_host's "st" and "fb" answers in order: ("st", pane, state) and ("fb", [name:arg])."""
        got = []
        for line in self.host("run", arc, *tokens).splitlines():
            if line.startswith("st "):
                got.append(("st", *line.split()[1:3]))
            elif line.startswith("fb"):
                got.append(("fb", [] if line == "fb -" else line.split()[1:]))
        return got

    @REAL
    def test_real_pointer_leaving_a_key_and_coming_back(self):
        """On the Wii's QWERTY board the pointer leaving Backspace for no button, or off the picture, plays its
        Focus-OUT with no feedback, and back on it its Focus-IN with FOCUS 1 (the Menu's SE 4 and rumble, 4.3U
        0x81415b44); the focus is kept (the D-pad's). A over no button presses nothing (the Menu sends ON_TRIG only
        to a pointed component). The pointer lost leaves the key pointed: no Focus-OUT, and A presses it."""
        k = f"st:{PART_QWERTY}:P_key_DELETE"
        for away in ("p:0:-215", "p:400:0"):
            got = self.looks(MENU_U8, f"start:{TYPES['normal']}:0:ab", "wait:20", self.REAL_DELETE, "wait:300", k,
                             "fb", away, k, "fb", "a", "fb", "wait:300", self.REAL_DELETE, k, "fb", "wait:300", k)
            self.assertEqual(got, [("st", "P_key_DELETE", "roll_over"), ("fb", ["open:0", "focus:1"]),
                                   ("st", "P_key_DELETE", "focus_out"), ("fb", []), ("fb", []),
                                   ("st", "P_key_DELETE", "focus_in"), ("fb", ["focus:1"]),
                                   ("st", "P_key_DELETE", "roll_over")], away)
            s = self.run_kbd(MENU_U8, f"start:{TYPES['normal']}:0:ab", "wait:20", self.REAL_DELETE, away, "a")
            self.assertEqual((s[-1]["focus"], s[-1]["text"]), ("P_key_DELETE", "ab"), away)
        got = self.looks(MENU_U8, f"start:{TYPES['normal']}:0:ab", "wait:20", self.REAL_DELETE, "wait:300", "fb",
                         "p:-", k, "fb", "a", "fb", self.REAL_DELETE, "fb")
        self.assertEqual(got[1:], [("st", "P_key_DELETE", "roll_over"), ("fb", []), ("fb", ["delete:0"]),
                                   ("fb", [])])

    def test_pointer_left_dpad_shows_the_focus_first(self):
        """kbdui's controls: with the pointer on no button nothing is shown and A presses nothing; the first D-pad
        step shows the focus where it was (q, FOCUS 0: no rumble), the next moves it, and A presses it. Under the
        Menu's controls the D-pad moves the caret and the focus stays unshown, as on the Menu."""
        s = self.run_kbd(self.small, "controls:0", f"start:{TYPES['normal']}", "wait:20", "fb", "p:-40:0", "p:100:100",
                         "a", "r", "r", "a")
        self.assertEqual([(x["focus"], x["text"]) for x in s[-5:]],
                         [("P_key_11", ""), ("P_key_11", ""), ("P_key_11", ""), ("P_key_12", ""), ("P_key_12", "w")])
        got = self.fb("controls:0", f"start:{TYPES['normal']}", "wait:20", "p:-40:0", "p:100:100", "fb", "a", "fb",
                      "r", "fb", "r", "fb")
        self.assertEqual(got, [["open:0"], [], ["focus:0"], ["focus:0"]])   # q was the first focus already
        s = self.menu(f"start:{TYPES['normal']}:0:ab", "wait:20", "p:-40:0", "p:100:100", "l", "a")
        self.assertEqual((s[-1]["focus"], s[-1]["text"], s[-1]["cursor"]), ("P_key_11", "ab", 1))

    def test_pointer_lost_off_a_button_stays_off(self):
        """The pointer on no button, then lost (the remote turned away): still nothing is pointed, so A presses
        nothing (lost keeps a pointed key pointed, not an unpointed one); back on the key, A presses it."""
        s = self.run_kbd(self.small, "controls:0", f"start:{TYPES['normal']}", "wait:20", "p:-40:0", "p:100:100",
                         "p:-", "a", "p:-40:0", "a")
        self.assertEqual([(x["focus"], x["text"]) for x in s[-2:]], [("P_key_11", ""), ("P_key_11", "q")])

    # ---- the phone pad's multi-tap letter: 90 frames pointed, or the key left ----

    PHONE_TAP = ["memo:-1:1:0:2:0", "opt:first=-1", f"start:{TYPES['normal']}", "wait:20"]

    def test_multitap_ends_after_90_frames_on_the_key(self):
        """A multi-tap letter goes on with the same key pressed within 90 frames (1.5 s, the Menu's flight == 90,
        4.3U 0x8141b988) of the last press, and ends at 90: the key then starts a new letter. The pointer on the
        key, or the D-pad's focus (kbdui's controls), alike."""
        x, y = DIGIT_XY[2]
        for controls, point in ((1, [f"p:{x}:{y}"]), (0, [])):
            for wait, text in ((1440, "B"), (1460, "Aa")):   # the second A 1480 and 1500 ms after the first
                s = self.run_kbd(self.small, f"controls:{controls}", *self.PHONE_TAP, *point, "a", f"wait:{wait}",
                                 "a")
                self.assertEqual((s[-1]["focus"], s[-1]["text"]), ("W_CPkey_01", text), (controls, wait))

    def test_multitap_ends_when_the_key_is_left(self):
        """The pointer leaving the key ends its letter at once (the Menu's ON_LEFT: onKey(1), 4.3U 0x8141b830,
        which ends the letter of the key left, 0x81417ad4), for another key or for no button: back on it, A starts
        a new letter. Lost (the remote turned away), the key stays pointed and the letter goes on. kbdui's
        controls: the D-pad's focus stepping off the key ends it too."""
        x, y = DIGIT_XY[2]
        on = f"p:{x}:{y}"
        for away, text in ((f"p:{DIGIT_XY[3][0]}:{DIGIT_XY[3][1]}", "Aa"), (f"p:{x}:100", "Aa"), ("p:-", "B")):
            s = self.run_kbd(self.small, "controls:1", *self.PHONE_TAP, on, "a", away, on, "a")
            self.assertEqual(s[-3]["text"], "A", away)
            self.assertEqual((s[-1]["focus"], s[-1]["text"]), ("W_CPkey_01", text), away)
        s = self.run_kbd(self.small, "controls:0", *self.PHONE_TAP, "a", "r", "l", "a")
        self.assertEqual([x["focus"] for x in s[-3:]], ["W_CPkey_02", "W_CPkey_01", "W_CPkey_01"])
        self.assertEqual(s[-1]["text"], "Aa")

    def test_multitap_ending_while_disappearing_is_a_change(self):
        """A multi-tap letter whose 90 frames end while the keyboard disappears (the app closed it) is a change the
        update reports (KBDUI_EV_CHANGED), as at any other time."""
        s = self.run_kbd(self.small, "controls:0", *self.PHONE_TAP, "a", "wait:1200", "close", "wait:400")
        self.assertEqual(s[-1]["state"], "disappearing")
        self.assertEqual(s[-1]["ret"] & 16, 16)   # KBDUI_EV_CHANGED

    # ---- kbdui's repeat_typing option (ours, not the Menu's): A held repeats every key that types ----

    def test_repeat_typing_is_off_in_every_preset(self):
        """repeat_typing is kbdui's own: no preset has it (each keeps the Menu's rule), and a caller turns it on for
        either base."""
        for name, (_, o) in self.presets().items():
            self.assertEqual(o["repeat"], 0, name)
        for preset in ("predict", "letter", "numeric"):
            words = self.host("options", PRESETS[preset], "repeat=1").split()
            self.assertEqual(self.options_of(words[1:])["repeat"], 1, preset)

    def test_held_a_repeat_typing_repeats_what_types(self):
        """With repeat_typing, A held on a letter types it again at 36, 45 and 54 (a TYPE each), under both controls;
        so does a digit of the number pad, and Enter where it types a line feed. Backspace repeats as it does
        without the option."""
        steps = [(f, "wait") for f in self.REPEAT_FRAMES]
        typed = [1, 1, 2, 2, 3, 3, 4]
        on = "opt:repeat=1"
        for controls in (1, 0):
            got = self.held_a(self.small, [on, f"start:{TYPES['normal']}", "wait:20", "p:-40:0"], steps,
                              controls=controls)
            self.assertEqual([r["text"] for r in got], ["q" * n for n in typed], controls)
            self.assertEqual([r["fb"] for r in got], [["type:0"], [], ["type:0"], [], ["type:0"], [], ["type:0"]],
                             controls)
            x, y = DIGIT_XY[3]
            got = self.held_a(self.small, [on, f"start:{TYPES['numeric']}", "wait:20", f"p:{x}:{y}"], steps,
                              controls=controls)
            self.assertEqual([r["text"] for r in got], ["3" * n for n in typed], controls)
            enter = f"p:{-ENG_XY[0]}:{ENG_XY[1]}"   # P_key_LF, shown with the default preset's line feed
            got = self.held_a(self.small, [on, f"start:{PRESETS['default']}", "wait:20", enter], steps,
                              controls=controls)
            self.assertEqual([r["text"].count("\\n") for r in got], typed, controls)
            x, y = DELETE_XY
            got = self.held_a(self.small, [on, f"start:{TYPES['numeric']}:0:987654321", "wait:20", f"p:{x}:{y}"],
                              steps, controls=controls)
            self.assertEqual([len(r["text"]) for r in got], [8, 8, 7, 7, 6, 6, 5], controls)

    def test_held_a_repeats_after_hours(self):
        """The repeat counts do not wrap: A held for 2.7 hours (65,536 repeats of 9 frames) still repeats every 9
        frames, not on every frame."""
        s = self.run_kbd(self.small, "opt:repeat=1", "controls:0", f"start:{TYPES['normal']}", "wait:20", "down:a",
                         "wait:9831000", *["wait:17"] * 5)
        typed = [len(x["text"]) for x in s[-6:]]
        self.assertGreater(typed[0], 1, "it repeats at all")
        self.assertLessEqual(typed[-1] - typed[0], 1)

    def test_held_a_repeat_typing_by_the_dpad_alone(self):
        """A GameCube pad or a Classic Controller has no pointer: under kbdui's controls the D-pad moves the focus,
        and with repeat_typing A held on the focused key repeats it at 36, 45, 54 as with the pointer; the D-pad
        taking the focus off stops the repeats, and back on the key they wait 36 frames again."""
        on = "opt:repeat=1"
        got = self.held_a(self.small, [on, f"start:{TYPES['normal']}", "wait:20", "r"],
                          [(f, "wait") for f in self.REPEAT_FRAMES], controls=0)
        self.assertEqual(got[0]["focus"], "P_key_12")
        self.assertEqual([r["text"] for r in got], ["w", "w", "ww", "ww", "www", "www", "wwww"])
        x = self.held_a(self.small, [on, f"start:{TYPES['normal']}", "wait:20", "r"],
                        [(36, "wait"), (40, "r"), (45, "wait"), (60, "wait"), (70, "l"), (105, "wait"), (106, "wait")],
                        controls=0)
        self.assertEqual([r["focus"] for r in x[2:4]], ["P_key_13"] * 2)
        self.assertEqual([r["text"] for r in x], ["w", "ww", "ww", "ww", "ww", "ww", "ww", "www"])
        # Without the option the same hold types the letter once.
        got = self.held_a(self.small, [f"start:{TYPES['normal']}", "wait:20", "r"], [(f, "wait") for f in (36, 54)],
                          controls=0)
        self.assertEqual([r["text"] for r in got], ["w"] * 3)

    def test_held_a_repeat_typing_leaves_ok_and_phone_letters(self):
        """With repeat_typing, OK presses once; a phone key on a letter tab types its letter once (a repeat would
        only step on through the key's letters), while on the 123 tab it types its digit again at 36, 45, 54."""
        steps = [(f, "wait") for f in (36, 45, 54)]
        on = "opt:repeat=1"
        got = self.held_a(self.small, [on, f"start:{TYPES['normal']}:0:ab", "wait:20", SMALL_OK], steps)
        self.assertEqual(got[0]["focus"], "P_BT_confirm")
        self.assertEqual([r["fb"] for r in got[1:]], [[]] * 3, "OK once")
        x, y = DIGIT_XY[2]
        for mode, texts in ((0, ["A"] * 4), (1, ["a"] * 4), (3, ["2", "22", "222", "2222"])):
            phone = [on, f"memo:-1:0:0:{PHONE}:{mode}", "opt:first=-1", f"start:{TYPES['normal']}", "wait:20",
                     f"p:{x}:{y}"]
            got = self.held_a(self.small, phone, steps)
            self.assertEqual(got[0]["focus"], "W_CPkey_01")
            self.assertEqual([r["text"] for r in got], texts, mode)

    @REAL
    def test_real_held_a_repeat_typing_leaves_shift_and_repeats_symbols(self):
        """On the Wii's files with repeat_typing: A held on Shift turns it on once, no repeat after; a key of the
        symbols window types again at 36, 45, 54, under the Menu's controls too (the window takes the dialog's
        table there)."""
        steps = [(f, "wait") for f in (36, 45, 54)]
        on = "opt:repeat=1"
        for controls in (1, 0):
            got = self.held_a(MENU_U8, [on, f"start:{TYPES['normal']}", "wait:20", "p:-227:55"], steps,
                              controls=controls)
            self.assertEqual(got[0]["focus"], "P_key_SHIFT")
            self.assertNotEqual(got[0]["fb"], [], controls)
            self.assertEqual([r["fb"] for r in got[1:]], [[]] * 3, controls)
            symbols = [on, f"start:{TYPES['normal']}", "wait:20", "p:186:129", "a", "wait:400", "p:-215:-42"]
            got = self.held_a(MENU_U8, symbols, steps, controls=controls)
            self.assertEqual(got[0]["focus"], "P_SGNkey_00")
            self.assertEqual([r["text"] for r in got], [".", "..", "...", "...."], controls)

    # ---- the feedback (kbdui_feedback_next): what happened, for the app's sounds and rumble ----

    def fb(self, *tokens, arc=None):
        """The feedback queued between the "fb" tokens among `tokens` (kbdui_host drains it after every start,
        update and close): a list for each "fb", of "name:arg" (kbdui_feedback_name, the event's arg)."""
        return [[] if line == "-" else line.split() for line in self.lines(arc or self.small, "fb", *tokens)]

    def test_feedback_open_focus_type_ok(self):
        """kbdui_start queues OPEN; the pointer moving the focus is FOCUS 1, the D-pad's FOCUS 0 (the Wii Menu's
        SE_SELECT for both); a key that types is TYPE; OK is OK, kbdui_close as Cancel CANCEL; a frame where nothing
        happens queues nothing."""
        got = self.fb(f"start:{TYPES['normal']}", "fb", "wait:20", "fb", SMALL_W, "fb", "a", "fb", "r", "fb",
                      SMALL_OK, "a", "fb", "wait:20", "fb")
        self.assertEqual(got, [["open:0"], [], ["focus:1"], ["type:0"], ["focus:0"], ["focus:1", "ok:0"], []])
        got = self.fb(f"start:{TYPES['normal']}", "wait:20", "a", "close", "fb", "wait:20", "fb")
        self.assertEqual(got, [["open:0", "type:0", "cancel:0"], []])

    def test_feedback_delete_and_refused(self):
        """A backspace that deletes is DELETE, one with nothing before the caret REFUSED 0 (the Menu's
        SE_CHAR_DELETE_ERROR); a key the text does not take (the limit) is TYPE then REFUSED 1 (the Menu's SE 10, then
        SE 8). B and the number entry's backspace key alike."""
        got = self.fb(f"start:{TYPES['normal']}:0:x", "wait:20", "fb", "b", "fb", "b", "fb")
        self.assertEqual(got, [["open:0"], ["delete:0"], ["refused:0"]])
        x, y = DIGIT_XY[4]
        dx, dy = DELETE_XY
        got = self.fb(f"start:{TYPES['numeric']}:4:123", "wait:20", f"p:{x}:{y}", "fb", "a", "fb", "a", "fb",
                      f"p:{dx}:{dy}", "fb", "a", "fb", "b", "b", "b", "fb", "b", "fb")
        self.assertEqual(got, [["open:0", "focus:1"], ["type:0"], ["type:0", "refused:1"], ["focus:1"], ["delete:0"],
                               ["delete:0"] * 3, ["refused:0"]])

    def test_feedback_limit_is_type_then_refused(self):
        """The Wii Menu's field limit: the key that reaches it is TYPE alone, the key that would go past it TYPE then
        REFUSED 1 (SE 10, then SE 8: 4.3U inputform::LayoutByNW4R::onCommand), at the end and mid-text alike, under
        either controls and either limit rule (refuse_past_limit). Mid-text the Menu's rule keeps the key and drops
        the last character; kbdui's other rule refuses the key."""
        for controls in (0, 1):
            tokens = [f"controls:{controls}", f"start:{TYPES['normal']}:3:ab", "wait:20", "fb", "a", "fb", "a", "fb"]
            self.assertEqual(self.fb(*tokens)[1:], [["type:0"], ["type:0", "refused:1"]], controls)
            self.assertEqual(self.run_kbd(self.small, *tokens)[-1]["text"], "abq", controls)
        for refuse, text, cursor in ((0, "abq", 3), (1, "abc", 2)):
            tokens = ["controls:1", f"opt:refuse={refuse}", f"start:{TYPES['normal']}:3:abc", "wait:20", "l", "fb",
                      "a", "fb"]
            self.assertEqual(self.fb(*tokens)[1:], [["type:0", "refused:1"]], refuse)
            s = self.run_kbd(self.small, *tokens)
            self.assertEqual((s[-1]["text"], s[-1]["cursor"]), (text, cursor), refuse)

    # ---- the limit's rule (refuse_past_limit: 0 the Menu's, 1 kbdui's own) ----

    def test_refuse_past_limit_is_off_in_every_preset(self):
        """refuse_past_limit is kbdui's own: every preset keeps the Menu's rule (0), and a caller turns it on for
        either base."""
        for name, (_, o) in self.presets().items():
            self.assertEqual(o["refuse"], 0, name)
        for preset in ("big", "letter", "pin"):
            words = self.host("options", PRESETS[preset], "refuse=1").split()
            self.assertEqual(self.options_of(words[1:])["refuse"], 1, preset)

    def test_limit_mid_text_the_menus_rule(self):
        """The Menu's Console Nickname in Dolphin (the big box, limit 10): "dolphinabc", the caret left 5, a key
        typed: it goes in, the caret after it, and the last character falls off ("dolphzinab" in the Menu; q here,
        the small layouts' first key). The same key at the end then changes nothing. Each is TYPE then REFUSED."""
        start = ["controls:1", f"start:{TYPES['big']}:10:dolphinabc", "wait:20", *["l"] * 5]
        s = self.run_kbd(self.small, *start, "a")
        self.assertEqual((s[-1]["text"], s[-1]["cursor"]), ("dolphqinab", 6))
        self.assertEqual(self.fb(*start, "fb", "a", "fb")[1:], [["type:0", "refused:1"]])
        end = [f"start:{TYPES['big']}:10:dolphinabc", "wait:20", "fb", "a", "fb"]
        self.assertEqual(self.run_kbd(self.small, *end)[-1]["text"], "dolphinabc")
        self.assertEqual(self.fb(*end)[1:], [["type:0", "refused:1"]])

    def test_limit_mid_text_refused_with_the_option(self):
        """refuse_past_limit 1: the same key mid-text is refused whole, the text and caret as they were; TYPE then
        REFUSED as under the Menu's rule."""
        start = ["controls:1", "opt:refuse=1", f"start:{TYPES['big']}:10:dolphinabc", "wait:20", *["l"] * 5]
        s = self.run_kbd(self.small, *start, "a")
        self.assertEqual((s[-1]["text"], s[-1]["cursor"]), ("dolphinabc", 5))
        self.assertEqual(self.fb(*start, "fb", "a", "fb")[1:], [["type:0", "refused:1"]])

    def test_limit_cut_keeps_whole_characters(self):
        """The cut drops whole characters, never half of one's UTF-8: "aéé" (limit 3) with a key after the a gives
        "aqé" (the caret after the q); at the end of "a→" (limit 2, the arrow 3 bytes) a key changes nothing."""
        s = self.run_kbd(self.small, "controls:1", f"start:{TYPES['big']}:3:a%C3%A9%C3%A9", "wait:20", "l", "l", "a")
        self.assertEqual((s[-1]["text"], s[-1]["cursor"]), ("aqé", 2))
        s = self.run_kbd(self.small, f"start:{TYPES['big']}:2:a%E2%86%92", "wait:20", "a")
        self.assertEqual((s[-1]["text"], s[-1]["cursor"]), ("a→", 4))

    def test_feedback_rumbles_for_every_focus(self):
        """kbdui_feedback_rumbles (0.13.0): the focus coming to a button rumbles, by the pointer (the Wii Menu's
        point-in, FOCUS 1) and by the D-pad (FOCUS 0: kbdui's controls, a dialog; our rule, as the Menu has no D-pad
        focus), so the app pulses the controller that moved it. With no pointer at all (a GameCube pad, a Classic
        Controller) the D-pad moves the focus, each step rumbles, and A types with no rumble."""
        got = self.lines(self.small, "rumbles", f"start:{TYPES['normal']}", "wait:20", "rumbles", SMALL_W, "rumbles",
                         "r", "rumbles", "a", "rumbles")
        self.assertEqual(got, ["0", "1", "1", "0"])
        tokens = [f"start:{TYPES['normal']}", "wait:20", "fb", "r", "d", "l", "a", "fb", "rumbles"]
        self.assertEqual(self.fb(*tokens)[1:], [["focus:0", "focus:0", "focus:0", "type:0"]])
        self.assertEqual(self.lines(self.small, "rumbles", *tokens), ["3"])
        self.assertNotEqual(self.run_kbd(self.small, *tokens)[-1]["text"], "")
        eng = f"p:{ENG_XY[0]}:{ENG_XY[1]}"
        got = self.lines(self.small, "rumbles", f"dicts:0:{0b011}:-1", f"start:{TYPES['normal']}", "wait:20", eng,
                         "a", "wait:20", "rumbles", "r", "rumbles")
        self.assertEqual(got, ["1", "1"], "the pointer onto Eng rumbles, and so does the dialog's D-pad")

    def test_feedback_caret_under_the_menus_controls(self):
        """Under the Wii Menu's controls the D-pad's caret moves are CARET, and CARET_EDGE where it cannot move (the
        Menu's SE_CHAR_CURSOR_FIX); Right at the end of a letter types a space: TYPE."""
        got = self.fb("controls:1", f"start:{TYPES['normal']}:0:ab", "wait:20", "fb", "r", "fb", "l", "l", "fb", "l",
                      "fb")
        self.assertEqual(got[1:], [["caret_edge:0"], ["caret:0", "caret:0"], ["caret_edge:0"]])
        got = self.fb("controls:1", f"start:{TYPES['letter']}:0:ab", "wait:20", "fb", "r", "fb")
        self.assertEqual(got[1:], [["type:0"]])

    def test_feedback_shift(self):
        """SHIFT says the QWERTY layer now: B held under the Wii Menu's controls is 2 (Shift) and its release 0, with
        each key typed meanwhile TYPE alone; + (kbdui's Shift) is 2, and the letter that uses up a one-shot Shift is
        TYPE alone, not a Shift of its own."""
        got = self.fb("controls:1", f"start:{TYPES['normal']}:0:x", "wait:20", "fb", "down:b", "fb", "a", "fb",
                      "up:b", "fb")
        self.assertEqual(got[1:], [["shift:2"], ["type:0"], ["shift:0"]])
        got = self.fb(f"start:{TYPES['normal']}", "wait:20", "fb", "+", "fb", "a", "fb")
        self.assertEqual(got[1:], [["shift:2"], ["type:0"]])
        self.assertEqual(self.run_kbd(self.small, f"start:{TYPES['normal']}", "wait:20", "+", "a")[-1]["text"], "Q")

    def test_feedback_phone_key_next_letter_is_type(self):
        """A phone pad key pressed again changes its letter (A, then B) without changing the text's length: TYPE
        each time."""
        tokens = ["memo:-1:1:0:2:0", "opt:first=-1", f"start:{TYPES['normal']}", "wait:20", "fb", "a", "fb", "a", "fb"]
        self.assertEqual(self.fb(*tokens)[1:], [["type:0"], ["type:0"]])
        self.assertEqual([x["text"] for x in self.run_kbd(self.small, *tokens)[-2:]], ["A", "B"])

    def test_feedback_dictionary_dialog(self):
        """Eng opens the dictionary dialog: WINDOW_OPEN 7 (KBDUI_PART_DICT); a pick is DICT with the dictionary now
        (1, French); B closes it with nothing picked: WINDOW_CLOSE 7."""
        eng = f"p:{ENG_XY[0]}:{ENG_XY[1]}"
        got = self.fb(f"dicts:0:{0b011}:-1", f"start:{TYPES['normal']}", "wait:20", eng, "fb", "a", "fb", "wait:20",
                      "fb", "r", "fb", "a", "fb", "wait:20", "fb")
        self.assertEqual(got, [["open:0", "focus:1"], [f"window_open:{PART_DICT}"], [], ["focus:0"], ["dict:1"], []])
        got = self.fb(f"dicts:0:{0b011}:-1", f"start:{TYPES['normal']}", "wait:20", eng, "a", "wait:20", "fb", "b",
                      "fb")
        self.assertEqual(got[1:], [[f"window_close:{PART_DICT}"]])

    @REAL
    def test_real_feedback_symbols_window(self):
        """The Wii's symbols window: More opens it (WINDOW_OPEN 4, KBDUI_PART_SYMBOLS), its next page arrow is PAGE
        with the page now, a symbol TYPE (the Menu's SE 10), and its close button WINDOW_CLOSE 4 (the Menu's SE 9,
        signwindow::LayoutByNW4R::onKey) with nothing else."""
        got = self.fb(f"start:{TYPES['normal']}:0:ab", "wait:20", "p:186:129", "fb", "a", "fb", "wait:1000", "a", "fb",
                      "p:-107:168", "a", "fb", "p:160:168", "a", "fb", "wait:1000", "fb", arc=MENU_U8)
        self.assertEqual(got, [["open:0", "focus:1"], [f"window_open:{PART_SYMBOLS}"], ["type:0"],
                               ["focus:1", "page:1"], ["focus:1", f"window_close:{PART_SYMBOLS}"], []])

    @REAL
    def test_real_feedback_board_tab_and_prediction(self):
        """The Wii's keyboard switch is BOARD with the board now (2, the phone pad; 0, QWERTY), the phone pad's tab
        MODE with the tab (2), the prediction switch PREDICT 1 (on)."""
        got = self.fb(f"start:{TYPES['normal']}", "wait:20", "fb", "p:32:184", "a", "fb", "wait:1000", "p:-235:65",
                      "a", "fb", "p:-32:184", "a", "fb", "wait:1000", "p:239:-88", "a", "fb", arc=MENU_U8)
        self.assertEqual(got[1:], [["focus:1", f"board:{PHONE}"], ["focus:1", "mode:2"], ["focus:1", f"board:{QWERTY}"],
                                   ["focus:1", "predict:1"]])

    @REAL
    def test_real_feedback_phone_tab_is_always_mode(self):
        """Every press of a phone pad tab is MODE with the tab now, the lit tab's too (the Wii Menu's
        cellphonetype::LayoutByNW4R::onKey plays SE 13 on each); kbdui's + going round Abc, abc, ABC is MODE the
        same way."""
        got = self.fb(f"start:{TYPES['normal']}", "wait:20", "p:32:184", "a", "wait:1000", "p:-235:65", "fb", "a",
                      "fb", "a", "fb", "+", "fb", "+", "fb", arc=MENU_U8)
        self.assertEqual(got[1:], [["mode:2"], ["mode:2"], ["mode:0"], ["mode:1"]])

    @REAL
    def test_real_feedback_strip(self):
        """The Wii's candidate strip: 2 turns prediction on (PREDICT 1); an arrow's press is SCROLL with its way (1
        right, -1 left); a word picked is WORD."""
        right = self.arrow_xy(self.LONG, "P_prdc_scrl_Rght")
        left = self.arrow_xy(self.LONG, "P_prdc_scrl_Left", right, "a", "wait:300")
        x, y = wii_kbdtest.STRIP_WORD_XY
        got = self.fb(f"start:{TYPES['normal']}", "wait:20", "fb", "2", "fb", "wait:1000", f"cands:{','.join(self.LONG)}",
                      "wait:20", right, "a", "fb", "wait:300", left, "a", "fb", "wait:300", f"p:{x}:{y}", "a", "fb",
                      arc=MENU_U8)
        self.assertEqual(got[1:], [["predict:1"], ["focus:1", "scroll:1"], ["focus:1", "scroll:-1"], ["word:0"]])

    @REAL
    def test_real_feedback_word_at_the_limit(self):
        """A candidate picked into a field at its limit (sdk/kbd's kbd_pick): "th" and "them" at limit 4 is "them",
        the space after it refused; at limit 3 the word is cut to "the". Each is WORD then REFUSED 1."""
        x, y = wii_kbdtest.STRIP_WORD_XY
        for limit, text in ((4, "them"), (3, "the")):
            tokens = [f"start:{TYPES['normal']}:{limit}:th", "wait:20", "2", "wait:1000", "cands:them", "wait:20",
                      f"p:{x}:{y}", "fb", "a", "fb"]
            self.assertEqual(self.fb(*tokens, arc=MENU_U8)[-1], ["word:0", "refused:1"], limit)
            s = self.run_kbd(MENU_U8, *tokens)
            self.assertEqual((s[-1]["text"], s[-1]["cursor"]), (text, len(text)), limit)

    # ---- the caller's settings: the hint, suspend, presets and rules, the memo ----

    def lines(self, arc, word, *tokens):
        """What kbdui_host prints after `word` ("hint", "memo", "suspended", ...) for the tokens, in order."""
        out = self.host("run", arc, *tokens).splitlines()
        return [line[len(word) + 1:] for line in out if line.startswith(word + " ")]

    # q, then w, then OK: a word the keyboard learns where it learns.
    TYPE_QW_OK = ("a", SMALL_W, "a", SMALL_OK, "a", "wait:20")

    def test_hint_while_the_text_is_empty(self):
        """The setting's hint shows while the text is empty (kbdui_hint): a letter takes it away, deleting it brings
        it back; an initial text hides it; a start without one has none, and a hidden keyboard shows none."""
        normal = f"start:{TYPES['normal']}"
        got = self.lines(self.small, "hint", "hint:Type here", normal, "wait:20", "hint", "a", "hint", "b", "hint",
                         "close", "wait:20", "stop", "hint")
        self.assertEqual(got, ['"Type here"', '""', '"Type here"', '""'])
        self.assertEqual(self.lines(self.small, "hint", "hint:Type here", f"{normal}:0:ab", "wait:20", "hint"), ['""'])
        self.assertEqual(self.lines(self.small, "hint", normal, "wait:20", "hint"), ['""'])

    def test_hidden_after_the_disappear_answers_as_hidden(self):
        """Once the disappear has ended (HIDDEN_AFTER_DISAPPEAR, until the caller stops it) the queries answer as for
        a hidden keyboard: no hint, no focus, no modal part."""
        normal = f"start:{TYPES['normal']}"
        self.assertEqual(self.lines(self.small, "hint", "hint:Type here", normal, "wait:20", "close", "wait:600",
                                    "hint"), ['""'])
        s = self.run_kbd(self.small, normal, "wait:20", "close", "wait:600")
        self.assertEqual((s[-1]["state"], s[-1]["focus"], s[-1]["modal"]), ("hidden_after", "-", -1))

    @REAL
    def test_real_hint_in_the_title(self):
        """On the Wii's files the hint is the box's title text (T_title_text, the file's grey, over the text's place):
        the letter box's from the start, cleared by a key; the number box's for a Wii number (its title group is at
        alpha 0 in the file, drawn here as the Menu shows it), cleared by a digit."""
        tokens = ["hint:Type here", f"start:{TYPES['normal']}", "wait:20"]
        self.assertEqual(self.text_of_arc(MENU_U8, PART_TEXTBOX, "T_title_text", *tokens), "Type here")
        self.assertEqual(self.text_of_arc(MENU_U8, PART_TEXTBOX, "T_title_text", *tokens, "a"), "")
        start = ["hint:Wii Number", f"preset:{PRESETS['wii_number']}", "wait:20"]
        title = [it for it in self.run_kbd(MENU_U8, *start, "scene")[-1]["scene"] if it["pane"] == "T_title_text"]
        self.assertEqual([(it["part"], it["text"]) for it in title], [("bigbox", "Wii Number")])
        self.assertGreater(title[0]["alpha"], 0.9)
        title = [it for it in self.run_kbd(MENU_U8, *start, *self.digits("1"), "scene")[-1]["scene"]
                 if it["pane"] == "T_title_text"]
        self.assertEqual([it["text"] for it in title], [""])

    def test_suspend_takes_no_input(self):
        """kbdui_suspend: the D-pad, A and the pointer do nothing; resume takes input with the focus and the text as
        they were. Only an open keyboard is suspended, and a close ends it."""
        out = self.host("run", self.small, f"start:{TYPES['normal']}", "wait:20", "r", "a", "suspend:1", "l", "a",
                        "p:-40:40", "wait:20", "p:-", "resume", "a").splitlines()
        got =[(m.group(1), m.group(2)) for m in (re.search(r"focus (\S+) .* text \"(.*)\" cands", line)
                                                  for line in out if " -> " in line) if m]
        # start, wait, r, a | suspend, l, a, p, wait, p:- (the remote turned away) | resume, a
        self.assertEqual(got[3:9], [("P_key_12", "w")] * 6, "nothing moves or types while suspended")
        self.assertEqual(got[-1], ("P_key_12", "ww"), "resumed: A types the focused key again")
        self.assertEqual([line for line in out if line.startswith("suspended ")], ["suspended 2", "suspended 0"])
        self.assertEqual(self.lines(self.small, "suspended", "suspend:0", f"start:{TYPES['normal']}", "wait:20",
                                    "suspend:0", "close", "resume"), ["0", "1", "0"])

    def test_resume_points_at_once(self):
        """After kbdui_resume the first update with the pointer on the picture gives the focus to what it points at,
        moved or not (the Menu's sendRelease is an update with no point), where an unmoved pointer otherwise leaves
        the D-pad's focus alone."""
        s = self.run_kbd(self.small, f"start:{TYPES['normal']}", "wait:20", "p:200:0", "l", "p:200:0", "suspend:0",
                         "resume", "p:200:0")
        self.assertEqual(s[2]["focus"], "P_key_13")
        self.assertNotEqual(s[3]["focus"], "P_key_13", "the D-pad moved the focus off the pointed key")
        self.assertEqual(s[4]["focus"], s[3]["focus"], "the pointer, unmoved, leaves it there")
        self.assertEqual(s[-1]["focus"], "P_key_13", "resumed: the first update points at once")

    @REAL
    def test_real_suspend_keeps_the_keyboard(self):
        """On the Wii's files: the pointed key goes back to rest when the keyboard is suspended (the Menu's
        sendRelease) and is pointed again at resume; suspended hidden, nothing is drawn, and resumed, all of it again;
        the board, the symbols page and the text stay as they were."""
        start = [f"start:{TYPES['normal']}", "wait:20"]
        drawn = self.lines(MENU_U8, "scene", *start, "scene", "suspend:0", "scene", "suspend:1", "scene", "resume",
                           "scene")
        self.assertEqual(drawn[2], "0", "hidden")
        self.assertEqual({drawn[0], drawn[1], drawn[3]}, {drawn[0]}, "suspended but shown, and resumed: as before")
        self.assertGreater(int(drawn[0]), 0)
        k15 = f"st:{PART_QWERTY}:P_key_15"
        got = self.real_states("wait:20", "p:-60:-15", "wait:300", k15, "suspend:0", k15, "wait:300", k15, "resume",
                               k15, "wait:300", k15)
        self.assertEqual([s for _, s in got], ["roll_over", "focus_out", "normal", "focus_in", "roll_over"])
        s = self.real("p:-60:-15", "a", "p:186:129", "a", "wait:300", "p:-107:168", "a", "wait:300", "suspend:1",
                      "a", "u", "wait:300", "resume", "wait:300")
        before, after = s[9], s[-1]   # after the next arrow's press; after the resume
        self.assertEqual((before["board"], before["page"], before["text"]), (SYMBOLS, 1, "t"))
        for key in ("board", "page", "text", "focus", "modal"):
            self.assertEqual(after[key], before[key], key)

    def test_preset_mii_name(self):
        """KBDUI_PRESET_MII_NAME: one line of 10 characters with no prediction: no strip, nothing learned (where the
        text preset learns the word)."""
        mii = f"preset:{PRESETS['mii_name']}"
        s = self.run_kbd(self.small, f"{mii}:abcdefghijklm", "wait:20")
        self.assertEqual(s[-1]["text"], "abcdefghij")
        self.assertEqual(self.lines(self.small, "strip", mii, "wait:20", "strip"), ["-"])
        self.assertEqual(self.lines(self.small, "learned", mii, "wait:20", *self.TYPE_QW_OK, "learned"), ["4"])
        self.assertEqual(self.lines(self.small, "learned", f"preset:{PRESETS['predict']}", "wait:20", *self.TYPE_QW_OK,
                                    "learned"), ["5"])
        self.assertEqual(self.lines(self.small, "strip", f"preset:{PRESETS['predict']}", "wait:20", "strip")[0][:5],
                         "count")

    @REAL
    def test_real_preset_mii_name_buttons(self):
        """A Mii's name on the Wii's files: no Eng button on QWERTY nor the phone pad, no strip drawn; the board switch
        and the symbols stay."""
        mii = f"preset:{PRESETS['mii_name']}"
        qwerty = self.nav(MENU_U8, mii, "wait:20")
        phone = self.nav(MENU_U8, mii, "wait:20", "p:32:184", "a", "wait:300")
        self.assertNotIn("W_USEU_prdc_lang", qwerty)
        self.assertNotIn("W_prdcModeBT_EU", phone)
        for name in ("W_USEU_Chng_sign", "P_kyChng_CP", "P_kyChng_QWERTY"):
            self.assertIn(name, qwerty)
        self.assertIn("W_othersBT_EU", phone)
        scene = self.run_kbd(MENU_U8, mii, "wait:20", "scene")[-1]["scene"]
        self.assertNotIn("strip", {it["part"] for it in scene})

    def test_options_after_the_preset(self):
        """Options changed after the preset narrow it: learn off predicts (the strip) but learns nothing; secret
        predicts nothing either; kbdui_options_get gives the effective options."""
        normal = f"start:{TYPES['normal']}"
        self.assertEqual(self.lines(self.small, "learned", "opt:learn=0", normal, "wait:20",
                                    *self.TYPE_QW_OK, "learned"), ["4"])
        self.assertEqual(self.lines(self.small, "strip", "opt:learn=0", normal, "wait:20", "strip")[0][:5],
                         "count")
        got = self.options_of(self.lines(self.small, "options", "opt:secret=1", normal, "wait:20", "options")[0].split())
        self.assertEqual((got["secret"], got["predict"], got["learn"]), (1, 0, 0))
        secret = ["opt:secret=1", normal, "wait:20"]
        self.assertEqual(self.lines(self.small, "strip", *secret, "strip"), ["-"])
        self.assertEqual(self.lines(self.small, "learned", *secret, *self.TYPE_QW_OK, "learned"), ["4"])
        self.assertEqual(self.run_kbd(self.small, *secret, "a")[-1]["text"], "q", "the text is the letters")
        # secret wins over a caller who asks for prediction and learning outright, on the preset that learns.
        forced = ["opt:predict=1", "opt:dict=1", "opt:learn=1", "opt:secret=1", f"preset:{PRESETS['predict']}",
                  "wait:20"]
        got = self.options_of(self.lines(self.small, "options", *forced, "options")[0].split())
        self.assertEqual((got["secret"], got["predict"], got["dict"], got["learn"]), (1, 0, 0, 0))
        self.assertEqual(self.lines(self.small, "strip", *forced, "strip"), ["-"])
        self.assertEqual(self.lines(self.small, "learned", *forced, *self.TYPE_QW_OK, "learned"), ["4"])

    @REAL
    def test_real_options_after_the_preset(self):
        """secret masks a letter field's text and has no Eng button; the board switch off (QWERTY and the symbols
        alone) leaves out its buttons, the phone pad's place does nothing, and a memo on the phone pad opens QWERTY
        and stays."""
        secret = ["opt:secret=1", f"start:{TYPES['normal']}", "wait:20"]
        self.assertEqual(self.text_of_arc(MENU_U8, PART_TEXTBOX, "T_2l_TextBox", *secret, "p:-60:-15", "a", "a"),
                         "**")
        self.assertNotIn("W_USEU_prdc_lang", self.nav(MENU_U8, *secret))
        boards = ["opt:switch=0", "opt:first=-1", f"memo:-1:1:0:{PHONE}:0", f"start:{TYPES['normal']}", "wait:20"]
        graph = self.nav(MENU_U8, *boards)
        self.assertFalse({"P_kyChng_CP", "P_kyChng_QWERTY"} & set(graph), "no board switch")
        self.assertIn("W_USEU_Chng_sign", graph)
        s = self.run_kbd(MENU_U8, *boards, "p:32:184", "a")
        self.assertEqual([x["board"] for x in s], [QWERTY] * len(s))
        self.assertEqual(self.lines(MENU_U8, "memo", *boards, "close", "memo"), [f"-1 1 0 {PHONE} 0"],
                         "a field that cannot show the phone pad leaves the memo's board")

    def test_memo_opens_where_the_user_left_it(self):
        """A letter field starts on the memo's board, phone pad tab and symbols page; Cancel takes the memo as the user
        left it (a tab picked with +), and the next start opens there."""
        normal = f"start:{TYPES['letter']}"
        s = self.run_kbd(self.small, f"memo:-1:1:3:{PHONE}:2", normal, "wait:20", "+", "close", "wait:20")
        self.assertEqual((s[1]["board"], s[1]["mode"], s[1]["page"]), (PHONE, 2, 3))
        self.assertEqual(s[2]["mode"], 0)
        tokens = [f"memo:-1:1:3:{PHONE}:2", normal, "wait:20", "+", "close", "wait:20"]
        self.assertEqual(self.lines(self.small, "memo", *tokens, "memo"), [f"-1 1 3 {PHONE} 0"], "Cancel takes it too")
        s = self.run_kbd(self.small, *tokens, "memo:get", "stop", normal, "wait:20")
        self.assertEqual((s[-1]["board"], s[-1]["mode"], s[-1]["page"]), (PHONE, 0, 3))
        self.assertEqual(self.lines(self.small, "memo", normal, "wait:20", "close", "memo"), [f"-1 1 0 {QWERTY} 0"],
                         "no memo: the defaults, and nothing changed")
        s = self.run_kbd(self.small, f"memo:-1:1:3:{PHONE}:2", f"start:{TYPES['normal']}", "wait:20")
        self.assertEqual(s[1]["board"], QWERTY, "a text field opens on QWERTY whatever the memo says (the Menu's "
                         "DEFAULT and PREDICT)")
        s = self.run_kbd(self.small, f"memo:-1:1:3:{PHONE}:2", "opt:first=-1", f"start:{TYPES['normal']}", "wait:20")
        self.assertEqual(s[1]["board"], PHONE, "unless it asks for the saved board (KBDUI_FIRST_SAVED)")

    def test_memo_number_entry_changes_nothing(self):
        """The number entry and the PIN open on the digits whatever the memo says, and leave it as it was."""
        memo = f"memo:-1:0:5:{PHONE}:3"
        for kind in ("numeric", "pin"):
            s = self.run_kbd(self.small, memo, f"start:{TYPES[kind]}:4", "wait:20", *self.digits("12"), "close",
                             "wait:20")
            self.assertEqual(s[1]["board"], DIGITS, kind)
            self.assertEqual(self.lines(self.small, "memo", memo, f"start:{TYPES[kind]}:4", "wait:20",
                                        *self.digits("12"), "close", "memo"), [f"-1 0 5 {PHONE} 3"], kind)

    def test_memo_prediction_and_dictionary(self):
        """Prediction is the memo's where the dictionary has a word list, and the memo takes the user's 2; without a
        word list it keeps the memo's. The dictionary changes only when the user picks another in the dialog: a memo
        on the console's goes on following it; a field without prediction (a Mii's name) keeps both."""
        normal = f"start:{TYPES['normal']}"
        lists = f"dicts:0:{0b011}:-1"
        s = self.run_kbd(self.small, lists, normal, "wait:20", "2")
        self.assertEqual((s[1]["predict"], s[2]["predict"]), (1, 0))
        self.assertEqual(self.lines(self.small, "memo", lists, normal, "wait:20", "2", "close", "memo"),
                         [f"-1 0 0 {QWERTY} 0"])
        self.assertEqual(self.run_kbd(self.small, lists, f"memo:-1:0:0:{QWERTY}:0", normal, "wait:20")[1]["predict"], 0)
        self.assertEqual(self.lines(self.small, "memo", "dicts:0:0:-1", normal, "wait:20", "2", "close", "memo"),
                         [f"-1 1 0 {QWERTY} 0"], "no word list: the memo's prediction stays")
        pick_french = [f"p:{ENG_XY[0]}:{ENG_XY[1]}", "a", "wait:20", "r", "a", "wait:20"]
        self.assertEqual(self.lines(self.small, "memo", lists, normal, "wait:20", *pick_french, "close", "memo"),
                         [f"1 1 0 {QWERTY} 0"])
        pick_english = [f"p:{ENG_XY[0]}:{ENG_XY[1]}", "a", "wait:20", "l", "a", "wait:20"]
        self.assertEqual(self.lines(self.small, "memo", lists, normal, "wait:20", *pick_french, *pick_english, "close",
                                    "memo"), [f"-1 1 0 {QWERTY} 0"], "English picked back: the console's still")
        mii = f"preset:{PRESETS['mii_name']}"
        self.assertEqual(self.lines(self.small, "memo", f"dicts:0:{0b011}:1", f"memo:1:0:0:{QWERTY}:0", mii,
                                    "wait:20", "close", "memo"), [f"1 0 0 {QWERTY} 0"])

    def test_memo_bytes(self):
        """kbdui_memo_pack and unpack: revision 1, the dictionary (0xFF for the console's), prediction, the page, the
        board and the mode, two zeros. A short blob, another revision, a value out of range or a non-zero pad gives
        -1, with the defaults for what it could not read; packing writes only good values."""
        cases = {"0103010402010000": ["0 3 1 4 2 1", "0103010402010000"],
                 "01ff000000000000": ["0 -1 0 0 0 0", "01ff000000000000"],
                 "0203010402010000": ["-1 -1 1 0 0 0", "01ff010000000000"],
                 "010301": ["-1 -1 1 0 0 0", "01ff010000000000"],
                 "0103012002010000": ["-1 3 1 0 2 1", "0103010002010000"],
                 "0103010401010000": ["-1 3 1 4 0 1", "0103010400010000"],
                 "0103010402010001": ["-1 3 1 4 2 1", "0103010402010000"]}
        for blob, (unpacked, packed) in cases.items():
            out = self.host("run", self.small, f"pack:{blob}").splitlines()
            self.assertEqual(out, [f"unpack {unpacked}", f"pack {packed}"], blob)

    # ---- the user's files (kbdui_user) ----

    MEMO = bytes.fromhex("0103010402010000")   # dictionary 3, prediction on, page 4, the phone pad, mode 1
    MEMO_FIELDS = "3 1 4 2 1"
    DEFAULT_FIELDS = "-1 1 0 0 0"

    def user(self, d, *tokens):
        """kbdui_user on d/learned.txt and d/memo.bin, from d/shared.txt: (the memo loaded "D P PG B M", the words
        loaded, the saves' results)."""
        out = self.host("user", d / "learned.txt", d / "memo.bin", d / "shared.txt", *tokens).splitlines()
        self.assertTrue(out[0].startswith("load "), out)
        fields = out[0][5:].split(" ", 5)
        saves = [int(line[5:]) for line in out[1:] if line.startswith("save ")]
        return " ".join(fields[:5]), [w for w in fields[5].split(",") if w], saves

    def user_dir(self):
        return pathlib.Path(tempfile.mkdtemp(dir=self.dir))

    def files(self, d):
        return {p.name: p.read_bytes() for p in d.iterdir()}

    def test_user_files_kept_when_unchanged(self):
        """The user's own files are read (the older shared file is not), and with nothing changed none is written:
        a memo the keyboard left as loaded, or a keyboard that never ran, leaves the card as it was."""
        d = self.user_dir()
        (d / "learned.txt").write_bytes(b"3 2 own\r\n")      # CRLF: a rewrite would give LF
        (d / "shared.txt").write_bytes(b"1 1 shared\n")
        (d / "memo.bin").write_bytes(self.MEMO + b"x")       # a byte past the memo: a rewrite would drop it
        before = self.files(d)
        self.assertEqual(self.user(d), (self.MEMO_FIELDS, ["own"], [0]))
        self.assertEqual(self.user(d, "memo:" + self.MEMO_FIELDS.replace(" ", ":")), (self.MEMO_FIELDS, ["own"], [0]))
        self.assertEqual(self.files(d), before)
        empty = self.user_dir()
        self.assertEqual(self.user(empty), (self.DEFAULT_FIELDS, [], [0]))
        self.assertEqual(self.files(empty), {}, "no files and nothing changed: none written")

    def test_user_files_from_the_shared_file_once(self):
        """Without a learned file of the user's own the words come from the shared one and go to the user's file at
        the save, once: the next load reads the user's file and leaves it as it is. The shared file is not
        changed; one with no words gives nothing to write."""
        d = self.user_dir()
        (d / "shared.txt").write_bytes(b"2 5 hello\n1 6 world\n")
        self.assertEqual(self.user(d), (self.DEFAULT_FIELDS, ["hello", "world"], [0]))
        self.assertEqual(self.files(d), {"shared.txt": b"2 5 hello\n1 6 world\n",
                                         "learned.txt": b"2 5 hello\n1 6 world\n"})
        (d / "shared.txt").write_bytes(b"1 1 other\n")
        (d / "learned.txt").write_bytes(b"2 5 hello\r\n1 6 world\r\n")
        before = self.files(d)
        self.assertEqual(self.user(d)[1], ["hello", "world"])
        self.assertEqual(self.files(d), before, "the user's own file now: nothing moved again")
        bare = self.user_dir()
        (bare / "shared.txt").write_bytes(b"not a word list\n")
        self.assertEqual(self.user(bare)[1], [])
        self.assertEqual(sorted(self.files(bare)), ["shared.txt"])

    def test_user_files_saved_when_changed(self):
        """A word learned (learned.clock moved) writes the learned file; a memo that packs to other bytes than the one
        loaded writes the memo, each only itself."""
        d = self.user_dir()
        self.assertEqual(self.user(d, "learn:zork")[2], [0])
        self.assertEqual(self.files(d), {"learned.txt": b"1 1 zork\n"})
        self.assertEqual(self.user(d, "memo:1:0:2:0:1")[2], [0])
        self.assertEqual(self.files(d), {"learned.txt": b"1 1 zork\n", "memo.bin": bytes.fromhex("0101000200010000")})
        self.assertEqual(self.user(d, "memo:" + self.DEFAULT_FIELDS.replace(" ", ":"), "learn:zork")[2], [0])
        self.assertEqual(self.files(d), {"learned.txt": b"2 2 zork\n", "memo.bin": bytes.fromhex("01ff010000000000")})

    def test_user_files_part_put_in_place(self):
        """A save cut off between its two steps left only the .part: it is read (not the shared file) and the save
        puts it in place, unchanged or not."""
        d = self.user_dir()
        (d / "learned.txt.part").write_bytes(b"4 9 parted\n")
        (d / "memo.bin.part").write_bytes(self.MEMO)
        (d / "shared.txt").write_bytes(b"1 1 shared\n")
        self.assertEqual(self.user(d), (self.MEMO_FIELDS, ["parted"], [0]))
        self.assertEqual(self.files(d), {"learned.txt": b"4 9 parted\n", "memo.bin": self.MEMO,
                                         "shared.txt": b"1 1 shared\n"})

    # ---- the real keyboard ----

    def real(self, *tokens, wide=False):
        return self.run_kbd(MENU_U8, f"start:{TYPES['normal']}", "wait:20", *tokens, wide=wide)

    def real_states(self, *tokens):
        """The "st:P:PANE" answers after the tokens on the Wii's files: [(pane, state)]."""
        out = self.host("run", MENU_U8, f"start:{TYPES['normal']}", *tokens)
        return [tuple(line.split()[1:3]) for line in out.splitlines() if line.startswith("st ")]

    SHIFT, CAPS = f"st:{PART_QWERTY}:P_key_SHIFT", f"st:{PART_QWERTY}:P_key_CAPS"

    def toggle_looks(self, *tokens, controls=0, look="P_key_SHIFT"):
        """Shift and Caps on the Wii's files under the controls (0 kbdui's: the D-pad moves the focus, as on a Classic
        Controller or a GameCube pad; 1 the Wii Menu's): the "st:" answers as (pane, state), and for each "scene"
        pane look's look as ("look", pane, the white's blue, its width, its tint)."""
        out = self.host("run", MENU_U8, f"controls:{controls}", f"start:{TYPES['normal']}", "wait:20", *tokens)
        got = []
        for line in out.splitlines():
            if line.startswith("st "):
                got.append(tuple(line.split()[1:3]))
                continue
            m = ITEM_RE.match(line)
            if m and m.group(2) == look:
                got.append(("look", m.group(2), int(m.group(14)), float(m.group(7)), m.group(11)))
        return got

    @REAL
    def test_real_shift_one_shot_by_the_dpad(self):
        """The D-pad (no pointer) to Shift and A: Pushed (its white's blue 255 to 32), then the lit pointed rest
        (toggle-ON: blue 32, grown); the focus off it: toggleON_Focus-OUT, the lit rest (scale 1); back on it:
        toggleON_Focus-IN. A letter uses Shift up: a quiet off, toggle-OFF from the lit rest. A again on a lit Shift:
        toggleON_Pushed (its own key: off), then Roll-over."""
        sh = self.SHIFT
        got = self.toggle_looks("d", "d", "wait:200", "a", sh, "wait:400", sh, "scene", "u", sh, "wait:300", sh,
                                "scene", "d", sh, "wait:300", sh, "u", "u", "wait:300", "a", sh, "wait:300", sh, "scene")
        self.assertEqual(got, [("P_key_SHIFT", "pushed"), ("P_key_SHIFT", "toggle_on"),
                               ("look", "P_key_SHIFT", 32, 122.2, "00000000"),
                               ("P_key_SHIFT", "on_focus_out"), ("P_key_SHIFT", "on_normal"),
                               ("look", "P_key_SHIFT", 32, 94.0, "00000000"),
                               ("P_key_SHIFT", "on_focus_in"), ("P_key_SHIFT", "toggle_on"),
                               ("P_key_SHIFT", "toggle_off"), ("P_key_SHIFT", "normal"),
                               ("look", "P_key_SHIFT", 255, 94.0, "00000000")])
        s = self.real("d", "d", "wait:200", "a", "wait:400", "u", "u", "wait:300", "a", "a")
        self.assertEqual([(x["layer"], x["text"]) for x in s[-2:]], [(0, "Q"), (0, "Qq")])
        # A again on a lit Shift: off by its own key
        got = self.toggle_looks("d", "d", "wait:200", "a", "wait:400", "a", sh, "wait:400", sh, "scene")
        self.assertEqual(got, [("P_key_SHIFT", "on_pushed"), ("P_key_SHIFT", "roll_over"),
                               ("look", "P_key_SHIFT", 255, 122.2, "00000000")])

    @REAL
    def test_real_shift_and_caps_turn_each_other_off(self):
        """The Wii Menu's onKey: Shift turns a lit Caps off, Caps a lit Shift, quietly (toggle-OFF from the lit rest,
        not toggleON_Pushed: not its own key); Shift after Caps gives one capital, then small letters."""
        cp, sh = self.CAPS, self.SHIFT
        quiet = ["toggle_off", "normal"]
        got = self.toggle_looks("d", "wait:200", "a", "wait:400", "d", "wait:300", cp, "a", cp, "wait:400", cp,
                                "scene", look="P_key_CAPS")
        self.assertEqual(got, [("P_key_CAPS", "on_normal")] + [("P_key_CAPS", s) for s in quiet] +
                         [("look", "P_key_CAPS", 255, 84.0, "00000000")])
        got = self.toggle_looks("d", "d", "wait:200", "a", "wait:400", "u", "wait:300", sh, "a", sh, "wait:400", sh,
                                "scene")
        self.assertEqual(got, [("P_key_SHIFT", "on_normal")] + [("P_key_SHIFT", s) for s in quiet] +
                         [("look", "P_key_SHIFT", 255, 94.0, "00000000")])
        s = self.real("d", "wait:200", "a", "wait:400", "d", "a", "u", "u", "a", "a")
        self.assertEqual([(x["layer"], x["text"]) for x in s[-2:]], [(0, "Q"), (0, "Qq")])

    @REAL
    def test_real_shift_used_up_while_it_shrinks(self):
        """A letter typed while the lit Shift's toggleON_Focus-OUT still plays: that animation plays on (the Menu's
        state 9 with its lit flag cleared) and ends at the unlit rest."""
        sh = self.SHIFT
        got = self.toggle_looks("d", "d", "wait:200", "a", "wait:400", "u", "u", "a", sh, "wait:300", sh, "scene")
        self.assertEqual(got, [("P_key_SHIFT", "on_focus_out_off"), ("P_key_SHIFT", "normal"),
                               ("look", "P_key_SHIFT", 255, 94.0, "00000000")])

    @REAL
    def test_real_caps_stays_lit(self):
        """Caps by the D-pad and A stays lit while letters are typed (capitals), across the symbols window (a new
        board: it settles lit at rest), and its own key puts it out; A held on Caps presses it once."""
        cp = self.CAPS
        got = self.toggle_looks("d", "wait:200", "a", "wait:400", "u", "a", "a", "wait:300", cp, "scene",
                                "p:186:129", "a", "wait:1000", "p:160:168", "a", "wait:1000", cp, "scene",
                                look="P_key_CAPS")
        self.assertEqual(got, [("P_key_CAPS", "on_normal"), ("look", "P_key_CAPS", 32, 84.0, "00000000"),
                               ("P_key_CAPS", "on_normal"), ("look", "P_key_CAPS", 32, 84.0, "00000000")])
        s = self.real("d", "wait:200", "a", "wait:400", "u", "a", "a", "d", "a")
        self.assertEqual([x["text"] for x in s[-4:]], ["Q", "QQ", "QQ", "QQ"])
        self.assertEqual(s[-1]["layer"], 0, "Caps off")
        got = self.toggle_looks("d", "wait:200", "down:a", "wait:1000", "wait:400", "up:a", cp)
        self.assertEqual(got, [("P_key_CAPS", "toggle_on")])

    @REAL
    def test_real_pane_states(self):
        """The machine on the Wii's files and clock: Focus-IN (5 frames) ends in Roll-over; the D-pad's move is out
        for one key and in for the next; Pushed ends in Roll-over; Cancel takes the focused key out (Focus-OUT), and
        there it stays: the disappear runs no pane's animation (the Menu's DisappearMemoState)."""
        k11, k12 = f"st:{PART_QWERTY}:P_key_11", f"st:{PART_QWERTY}:P_key_12"
        got = self.real_states(k11, "wait:200", k11, "r", k11, k12, "wait:300", k11, k12, "a", k12, "wait:400", k12,
                               "close", k12, "wait:300", k12)
        self.assertEqual([s for _, s in got], ["focus_in", "roll_over", "focus_out", "focus_in", "normal", "roll_over",
                                               "pushed", "roll_over", "focus_out", "focus_out"])
        # The phone pad's tabs are toggles: a press lights one (Pushed, then lit), the lit one goes off, and the
        # pointer leaving the lit tab leaves it lit.
        t0, t2 = "st:3:W_ChngTag_00", "st:3:W_ChngTag_02"
        got = self.real_states("wait:20", "p:32:184", "a", "wait:1000", t0, "p:-235:65", t2, "a", t2, t0, "wait:1000",
                               t2, t0, "p:-235:118", "wait:500", t2)
        self.assertEqual([s for _, s in got], ["toggle_on", "focus_in", "pushed", "toggle_off", "toggle_on", "normal",
                                               "toggle_on"])

    @REAL
    def test_real_steering_targets_do_what_the_wii_test_expects(self):
        """The panes tests/wii/wii_kbdtest.py steers to, by their places in its docstrings, and what A on each does;
        at 4:3 and at 16:9 alike, since the pointer is in the plane and the hit panes follow the widescreen rule."""
        want = [("W_USEU_Chng_sign", "board", 1), ("P_SGNkey_close", "board", 0), ("P_kyChng_CP", "board", 2),
                ("W_ChngTag_02", "mode", 2), ("W_ChngTag_03", "mode", 3), ("W_ChngTag_00", "mode", 0),
                ("W_othersBT_EU", "board", 1), ("P_SGNkey_next", "page", 1), ("P_SGNkey_close", "board", 2),
                ("P_kyChng_QWERTY", "board", 0), ("W_USEU_prdc_lang", "modal", PART_DICT)]
        for wide in (False, True):
            s = self.real("p:186:129", "a", "wait:1000", "p:160:168", "a", "p:32:184", "a", "p:-235:65", "a",
                          "p:-235:118", "a", "p:-235:-41", "a", "p:123:118", "a", "wait:1000", "p:-107:168", "a",
                          "p:160:168", "a", "p:-32:184", "a", "p:-187:130", "a", wide=wide)
            presses = [x for x in s if x["token"] == "a"]
            points = [x for x in s if x["token"].startswith("p:")]
            self.assertEqual(len(points), len(want))
            for (name, field, value), at, pressed in zip(want, points, presses):
                self.assertEqual(at["focus"], name, (wide, at["token"]))
                self.assertEqual(pressed[field], value, (wide, name))

    @REAL
    def test_real_ok_learns_the_word(self):
        """The Wii test's last step on the Wii's files: LEARN_WORD typed on QWERTY and A on the toolbar's OK (at
        OK_XY) closes the keyboard as OK and learns the word OK ends (the learned words go from four to five)."""
        taps = [t for ch in _W.LEARN_WORD for t in ("p:%d:%d" % _W.key_xy(ch), "a")]
        ok = "p:%d:%d" % _W.OK_XY
        for wide in (False, True):
            s = self.real(*taps, ok, "a", wide=wide)
            self.assertEqual(s[-3]["text"], _W.LEARN_WORD, wide)
            self.assertEqual(s[-2]["focus"], _W.OK_BUTTON, wide)
            self.assertEqual((s[-1]["state"], s[-1]["ok"]), ("disappearing", 1), wide)
        self.assertEqual(self.lines(MENU_U8, "learned", f"start:{TYPES['normal']}", "wait:20", *taps, ok, "a",
                                    "learned"), ["5"])

    # ---- the D-pad on the real keyboard (ku_focus_step) ----

    # Each board as the D-pad sees it: the tokens that show it (after the start). The phone pad's are typed with
    # prediction on (the strip's button), so the strip's words stand over the tabs and the keys.
    BOARDS = {
        "qwerty": (),
        "qwerty, words": ("p:239:-88", "a", "wait:1000", "p:-60:-15", "a", "wait:1500"),
        "phone": ("p:32:184", "a", "wait:20"),
        "phone, words": ("p:32:184", "a", "wait:20", "p:239:-88", "a", "wait:1000", "p:7:65", "a", "wait:1500"),
        "symbols": ("p:186:129", "a", "wait:1000"),
    }

    def real_nav(self, board, wide, kind="normal"):
        """The nav graph of a board of the normal keyboard (or another preset's), and the focus it shows the board
        with."""
        tokens = [f"start:{TYPES[kind]}", "wait:20", *self.BOARDS[board]]
        return self.nav(MENU_U8, *tokens, wide=wide), self.real(*tokens[2:], wide=wide)[-1]["focus"]

    @REAL
    def test_real_dpad_from_the_abc_tab_goes_to_the_keys(self):
        """The phone pad's Abc tab (W_ChngTag_00, centre -247, -41) and right: the 1 (W_CPkey_00, -109, -41) in
        its row, not the strip's word over the tab's right end (lrwii at 16:9 went to T_prdc_Text_01, -236, -88, by
        its centre 11 right and 47 up). Up goes to the word over it, and the word's right is the next word."""
        for wide in (False, True):
            graph, _ = self.real_nav("phone, words", wide)
            tab = graph["W_ChngTag_00"]
            self.assertEqual((tab["r"], tab["l"], tab["u"]), ("W_CPkey_00", None, "T_prdc_Text_00"), wide)
            self.assertEqual(graph["T_prdc_Text_00"]["r"], "T_prdc_Text_01", wide)
            self.assertEqual(graph["T_prdc_Text_01"]["d"], "W_ChngTag_00", wide)

    @REAL
    def test_real_dpad_wide_keys(self):
        """The wide keys by their rectangles: Space under the bottom letters, between [ ] and ' (its row), over the
        board switch; a letter beside Space goes on along its own row; Shift and Caps start their rows (the row
        before's right wraps to them); the toolbar's Back and OK under Eng and More, and along their row. A letter's
        board, which has Enter (a field without line feed has none)."""
        want = {
            "P_key_SPACE": {"u": "P_key_35", "d": "P_kyChng_CP", "l": "P_key_45", "r": "P_key_46"},
            "P_key_35": {"d": "P_key_SPACE", "r": "P_key_36"},
            "P_key_30": {"r": "P_key_SHIFT"}, "P_key_SHIFT": {"r": "P_key_31", "d": "W_USEU_prdc_lang", "l": "P_key_30"},
            "P_key_LF": {"r": "P_key_CAPS", "l": "P_key_20"}, "P_key_CAPS": {"r": "P_key_21", "l": "P_key_LF"},
            "P_key_20": {"r": "P_key_LF"}, "P_key_48": {"r": "P_key_49"},
            "W_USEU_prdc_lang": {"r": "W_USEU_Chng_sign", "d": "P_BT_cancel"},
            "P_BT_cancel": {"u": "W_USEU_prdc_lang", "l": None, "r": "P_kyChng_QWERTY"},
            "P_BT_confirm": {"u": "W_USEU_Chng_sign", "l": "P_kyChng_CP", "r": None},
        }
        for wide in (False, True):
            graph, _ = self.real_nav("qwerty", wide, kind="letter")
            for name, moves in want.items():
                for d, to in moves.items():
                    self.assertEqual(graph[name][d], to, (wide, name, d))

    @REAL
    def test_real_dpad_reaches_every_button(self):
        """From the focus each board opens on, the D-pad alone reaches every button, at 4:3 and 16:9; the number
        entry and the dictionary dialog too."""
        for wide in (False, True):
            for board in self.BOARDS:
                graph, first = self.real_nav(board, wide)
                self.assert_reaches_all(graph, first, (board, wide))
            graph = self.nav(MENU_U8, f"start:{TYPES['numeric']}", "wait:20", wide=wide)
            self.assertEqual(len(graph), 13)
            self.assert_reaches_all(graph, "W_CPkey_01", ("numeric", wide))
            for dicts, first in ((f"0:{US_ALL}:-1", "P_PRDC_US_US"), (f"1:{EU_ALL}:-1", "P_PRDC_EU_UK")):
                graph = self.nav(MENU_U8, f"dicts:{dicts}", f"start:{TYPES['normal']}", "wait:20",
                                 f"p:{REAL_ENG_XY[0]}:{REAL_ENG_XY[1]}", "a", "wait:1000", wide=wide)
                self.assert_reaches_all(graph, first, (dicts, wide))

    @REAL
    def test_real_dpad_stays_in_a_modal_part(self):
        """The symbols window and the dictionary dialog keep the focus: their buttons are the only ones, and no
        move from any of them leaves (a step to another part would need its button)."""
        for wide in (False, True):
            graph, _ = self.real_nav("symbols", wide)
            self.assertEqual(({b["part"] for b in graph.values()}, len(graph)), ({PART_SYMBOLS}, 23), wide)
            self.assert_reaches_all(graph, "P_SGNkey_00", wide)
            graph = self.nav(MENU_U8, f"dicts:1:{EU_ALL}:-1", f"start:{TYPES['normal']}", "wait:20",
                             f"p:{REAL_ENG_XY[0]}:{REAL_ENG_XY[1]}", "a", "wait:1000", wide=wide)
            self.assertEqual(({b["part"] for b in graph.values()}, len(graph)), ({PART_DICT}, 6), wide)
            self.assert_reaches_all(graph, "P_PRDC_EU_UK", wide)

    # ---- tests/wii/wii_kbdtest.py's steering on the real keyboard's D-pad ----

    # Each screen the Wii test steers on: the type started, the tokens that show it, and the buttons it steers to
    # there (STEER_TARGETS).
    STEER_SCENES = {
        "qwerty": ("normal", (), "qwerty"),
        "qwerty, words": ("normal", ("p:-60:-15", "a", "wait:1500"), "qwerty"),
        "qwerty, a word": ("normal", ("p:-60:-15", "a", "wait:1500"), "words"),
        "qwerty, strip button": ("normal", BOARDS["qwerty, words"], "qwerty"),
        "phone": ("normal", BOARDS["phone"], "phone"),
        "phone, words": ("normal", BOARDS["phone, words"], "phone"),
        "symbols": ("normal", BOARDS["symbols"], "symbols"),
        "symbols from the phone": ("normal", ("p:32:184", "a", "wait:20", "p:123:118", "a", "wait:1000"), "symbols"),
        "dictionaries": ("normal", (f"p:{REAL_ENG_XY[0]}:{REAL_ENG_XY[1]}", "a", "wait:1000"), "dict"),
        "numeric": ("numeric", (), "digits"),
        "pin": ("pin", (), "digits"),
    }

    @staticmethod
    def steer_walk(graph, start, want, xy):
        """wii_kbdtest.steer on a nav graph: the presses it takes from `start` to `want`, None if it gives up
        after STEER_STEPS. The focus's place is its button's centre, as HBC's status gives it."""
        at, visits = start, {}
        for step in range(wii_kbdtest.STEER_STEPS):
            if at == want:
                return step
            x, y, w, h = graph[at]["rect"]
            visits[at] = visits.get(at, 0) + 1
            at = graph[at][wii_kbdtest.steer_key({"x": x + w / 2, "y": y + h / 2}, xy, visits[at])] or at
        return None

    @REAL
    def test_real_wii_test_steers_from_every_button(self):
        """tests/wii/wii_kbdtest.py's steer() (steer_key's choice of D-pad way, the same tries) reaches each button
        it steers to from every button of that screen within STEER_STEPS, at 4:3 and 16:9: a Wii run then never
        gives up on a steer whatever the focus it starts from. The dictionary dialog with English and French only
        (the word lists a card may hold), and with all three."""
        for wide in (False, True):
            for scene, (kind, tokens, targets) in self.STEER_SCENES.items():
                for dicts in ((0b011, US_ALL) if targets == "dict" else (US_ALL,)):
                    graph = self.nav(MENU_U8, f"dicts:0:{dicts}:-1", f"start:{TYPES[kind]}", "wait:20", *tokens,
                                     wide=wide)
                    for want, xy in STEER_TARGETS[targets]:
                        self.assertIn(want, graph, (scene, wide))
                        for start in graph:
                            self.assertIsNotNone(self.steer_walk(graph, start, want, xy),
                                                 (scene, wide, dicts, start, want))

    # ---- the widescreen rule (lytgx's lg_set_aspect) ----

    def widths(self, scene):
        return {it["pane"]: it["rect"] for it in scene}

    @REAL
    def test_real_widescreen_keeps_the_flagged_panes_width(self):
        """At 16:9 the panes the files flag (location adjust) are NARROW as wide in the plane as at 4:3, and keep
        their centres: the letters on the keys, the toolbar's plates and labels, the text box; the key plates, the
        toolbar's back and the background are as wide at both. The dictionary dialog's title and captions too."""
        rects = {}
        for wide in (False, True):
            s = self.real("scene", wide=wide)
            rects[wide] = self.widths(s[-1]["scene"])
            fill = s[-1]["scene"][0]
            self.assertEqual((fill["fill"], fill["rect"]), (1, (-304.0, -228.0, 608.0, 456.0)), "the whole plane")
            d = self.dialog("scene", dicts=f"0:{US_ALL}:-1", arc=MENU_U8, wait=400, wide=wide)
            rects[wide].update(self.widths([it for it in d[1]["scene"] if it["part"] == "dict"]))
        narrow = ["T_key_11", "T_key_SPACE", "T_USEU_prdc_lang", "P_BT_cancel", "P_BT_confirm", "T_BT_cancel",
                  "T_BT_confirm", "W_TextBox_00", "T_PRDC_title", "T_PRDC_US_US", "T_PRDC_US_Fre"]
        same = ["P_key_11", "P_key_SPACE", "W_USEU_prdc_lang", "P_toolbar_back", "P_PRDC_US_US", "W_PRDCkeytop_all"]
        # A pane inside an adjusted group: its offset from the group narrows too (W_TextBox_00 is 8 right of
        # N_TextBox, the flagged one).
        offset_in_group = {"W_TextBox_00": 8}
        for name in narrow + same:
            r4, r16 = rects[False][name], rects[True][name]
            want = NARROW if name in narrow else 1.0
            self.assertAlmostEqual(r16[2] / r4[2], want, 3, name)
            self.assertAlmostEqual(r16[3], r4[3], 3, f"{name}: the height is not adjusted")
            # The centre stays (a label 1 off its plate's centre moves by 1 - NARROW with the plate).
            shift = offset_in_group.get(name, 0) * (NARROW - 1)
            self.assertAlmostEqual(r16[0] + r16[2] / 2, r4[0] + r4[2] / 2 + shift, delta=0.5, msg=f"{name}: the centre")
        self.assertAlmostEqual(rects[True]["P_BT_cancel"][2], 172 * NARROW, 1, "the toolbar's plates: the file's 172")

    @REAL
    def test_real_widescreen_hit_panes(self):
        """The pointer tests the hit panes after the rule: the toolbar's Back (B_BT_cancel, 172 wide in the file,
        adjusted) takes a point 75 right of its centre at 4:3 but not at 16:9, and its centre at both; a key's plate
        (not adjusted) takes the same points at both. A point off the picture is no pointer: the focus stays."""
        quit_x, quit_y = QUIT_XY
        for wide in (False, True):
            # t's plate, then right of Back's centre (a miss leaves the focus on t), Back's centre, t's plate at
            # its centre and 8 right of it, then off the picture to the right and the left.
            s = self.real("p:-60:-15", f"p:{quit_x + 75}:{quit_y}", f"p:{quit_x}:{quit_y}", "p:-60:-15", "p:-52:-15",
                          "p:400:0", "p:-310:0", wide=wide)[2:]   # from the first point
            self.assertEqual([x["focus"] for x in s],
                             ["P_key_15", "P_key_15" if wide else "P_BT_cancel", "P_BT_cancel"] + ["P_key_15"] * 4,
                             wide)

    @REAL
    def test_real_symbols_window_is_modal(self):
        """Over the phone pad too: only the window's 20 keys, its arrows and Close (until 2026-11-27 the phone
        pad's keys stayed buttons under it, unlike the QWERTY board's)."""
        for board in ("p:186:129", "p:32:184 a p:123:118"):
            s = self.real(*board.split(), "a", "wait:1000")
            self.assertEqual((s[-1]["board"], s[-1]["buttons"]), (1, 23), board)
            self.assertEqual(s[-1]["focus"], "P_SGNkey_00")

    @REAL
    def test_real_phone_pad_keeps_its_labels_under_the_symbols_window(self):
        """The phone pad under the symbols window still reads ".,?@", "ABC", ... (until kbd 0.3.0 its labels came
        from the board shown, the window's symbols)."""
        start = [f"start:{TYPES['normal']}", "wait:20", "p:32:184", "a", "p:123:118", "a", "wait:1000"]
        self.assertEqual([self.text_of_arc(MENU_U8, PART_PHONE, f"T_CPkey_{i:02d}", *start) for i in range(3)],
                         [".,?@", "ABC", "DEF"])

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
        # Each word's box is its text (10 a code point here) and 4 more; the Menu's margin between two words (20 at
        # 4:3, 10 at 16:9) less the box's extra. At 16:9 the words keep their width on the screen (NARROW in the
        # plane) and the margin is the area's own, in its frame that stretches with the window.
        for wide, k, margin in ((False, 1.0, 20.0), (True, NARROW, 10.0)):
            last = self.real("2", "p:-60:-15", "a", "p:48:20", "a", "wait:1000", "scene", wide=wide)[-1]
            words = [it for it in last["scene"] if it["pane"].startswith("T_prdc_Text_") and it["text"]]
            for w in words:
                self.assertAlmostEqual(w["rect"][2], (10 * len(w["text"]) + 4) * k, 1, (wide, w["text"]))
            for a, b in zip(words, words[1:]):
                self.assertAlmostEqual(b["rect"][0] - (a["rect"][0] + a["rect"][2]), margin - 4 * k, 1, wide)
        # the four fit the area: no arrow, so pointing at the right one's place (B_prdc_scrl_Rght with the strip's
        # Predict-ON pose, 34 up from the file's place) leaves the focus where it was
        s = self.real("2", "p:-60:-15", "a", "p:48:20", "a", "wait:1000", "p:180:-88", "strip")
        self.assertEqual(s[-1]["focus"], "P_key_26")
        self.assertEqual((s[-1]["strip"]["left"], s[-1]["strip"]["right"]), (0, 0))
        # a longer list: the right arrow shows there
        s = self.real("2", "wait:1000", f"cands:{','.join(self.LONG)}", "wait:20", "p:180:-88")
        self.assertEqual(s[-1]["focus"], "P_prdc_scrl_Rght")

    # ---- the candidate strip's line, pages and scrolling (the Menu's UITextArea) ----

    # Eight words of ten code points: 100 units each with kbdui_host's metrics (10 a code point), so at 4:3 (margin
    # 20) a page shows three whole and cuts the fourth (0, 120, 240, 360 in a 390 area): pages start at 0, 3, 6.
    LONG = [c * 10 for c in "abcdefgh"]
    # Eight of 25: one whole word a page (the next starts at 270, cut), seven scrolls to the end.
    LONGER = [c * 25 for c in "abcdefgh"]

    def strip_run(self, words, *tokens, wide=False):
        """Prediction on, the strip faded in, the candidates `words`; then the tokens. The steps from the one that
        shows the list (with its "strip") on."""
        return self.real("2", "wait:1000", f"cands:{','.join(words)}", "wait:20", "strip", *tokens, wide=wide)[4:]

    def arrow_xy(self, words, name, *tokens, wide=False):
        """The pointer token for the centre of a strip arrow (its rectangle in the plane) with these words, after
        the tokens."""
        graph = self.nav(MENU_U8, f"start:{TYPES['normal']}", "wait:20", "2", "wait:1000",
                         f"cands:{','.join(words)}", "wait:20", *tokens, wide=wide)
        x, y, w, h = graph[name]["rect"]
        return f"p:{x + w / 2:.1f}:{y + h / 2:.1f}"

    def test_strip_pages_follow_the_widths(self):
        """GetNextPageIdx_ and GetPrevPageIdx_ on measured widths (an area 390 wide, margin 20): a page is as many
        words as fit, the word the area cuts starts the next page, the page before ends where this one starts, a word
        wider than the area is a page of its own, and a list that fits has no next page."""
        def pages(widths):
            out = {}
            for line in self.host("pages", 390, 20, ",".join(map(str, widths))).splitlines():
                v = line.split()
                out[int(v[1])] = {"next": int(v[3]), "prev": int(v[5]), "line": tuple(map(int, v[7:10]))}
            return out

        p = pages([100] * 8)
        self.assertEqual((p[0]["next"], p[0]["line"]), (3, (0, 3, 2)), "three whole, the fourth cut")
        self.assertEqual((p[3]["next"], p[3]["prev"]), (6, 0))
        self.assertEqual((p[6]["next"], p[6]["line"]), (-1, (6, 7, 7)), "the last page: both whole")
        self.assertEqual(p[6]["prev"], 3)
        # short words: all eight on one line (8 x 30 + 7 x 20 = 380), no page after it
        p = pages([30] * 8)
        self.assertEqual((p[0]["next"], p[0]["line"]), (-1, (0, 7, 7)))
        # mixed widths: the pages follow them, not a count
        p = pages([200, 30, 30, 30, 30, 200, 30, 30])
        self.assertEqual(p[0]["line"], (0, 4, 3))
        self.assertEqual(p[0]["next"], 4)
        self.assertEqual(p[5]["prev"], 1, "back from 5: 30 x 4 and 200 fit, the 200 at 0 does not")
        # a word wider than the area alone on its page
        p = pages([500, 50, 50])
        self.assertEqual((p[0]["next"], p[0]["line"]), (1, (0, 0, 0)))
        self.assertEqual((p[1]["prev"], p[2]["prev"]), (0, 1), "the 500 does not fit beside the 50 before 2")

    @REAL
    def test_real_strip_arrows_show_only_when_there_is_more(self):
        """The first page shows no left arrow; a page cut at the right shows the right one; the last page no right
        one. The arrows change when a scroll ends, not while it runs (updateDisplay at the end)."""
        right = self.arrow_xy(self.LONG, "P_prdc_scrl_Rght")
        s = self.strip_run(self.LONG, right, "a", "strip", "wait:300", "strip")
        first, during, after = s[0]["strip"], s[-2]["strip"], s[-1]["strip"]
        self.assertEqual((first["first"], first["last"], first["whole"], first["left"], first["right"]), (0, 3, 2, 0, 1))
        self.assertEqual((during["scrolling"], during["left"]), (1, 0), "the left arrow waits for the end")
        self.assertEqual((after["first"], after["scrolling"], after["left"], after["right"]), (3, 0, 1, 1))
        # the last page: no right arrow, and its focus goes to the last word, so the D-pad stays in the strip
        s = self.strip_run(self.LONG, right, "a", "wait:300", "a", "wait:300", "strip")
        last = s[-1]["strip"]
        self.assertEqual((last["first"], last["last"], last["whole"], last["left"], last["right"]), (6, 7, 7, 1, 0))
        self.assertEqual(s[-1]["focus"], "T_prdc_Text_07")
        # every word fits: no arrow
        s = self.strip_run(["ab", "cd", "ef"])
        self.assertEqual((s[-1]["strip"]["left"], s[-1]["strip"]["right"]), (0, 0))

    @REAL
    def test_real_strip_scroll_takes_15_frames(self):
        """A press on the right arrow slides the line a page (three words, 3 x 120) to the left over 15 frames, eased
        by the smoothstep 3u^2 - 2u^3 (util::Animation::getValue, 4.3U 0x8141F30C: hermiteInterporation with both
        slopes 0, the text box scroll's curve), then the next page is at rest. The left arrow goes back the same
        way."""
        def ease(frames):
            u = frames / 15
            return u * u * (3 - 2 * u)

        right = self.arrow_xy(self.LONG, "P_prdc_scrl_Rght")
        # the press at T; then updates at T + 120 (7.2 frames), T + 240 (14.4) and T + 260 (15.6)
        s = self.strip_run(self.LONG, right, "a", "wait:100", "strip", "wait:100", "strip", "wait:0", "strip")
        mid, late, done = (x["strip"] for x in s[-3:])
        self.assertEqual((mid["scrolling"], mid["first"]), (1, 0))
        self.assertAlmostEqual(mid["offset"], -360 * ease(7.2), 1)
        self.assertEqual(late["scrolling"], 1)
        self.assertAlmostEqual(late["offset"], -360 * ease(14.4), 1)
        self.assertEqual((done["scrolling"], done["first"], done["offset"]), (0, 3, 0.0))
        # back: the left arrow's page ends at the right one's start
        left = self.arrow_xy(self.LONG, "P_prdc_scrl_Left", right, "a", "wait:300")
        s = self.strip_run(self.LONG, right, "a", "wait:300", left, "a", "wait:100", "strip", "wait:200", "strip")
        self.assertEqual(s[-4]["focus"], "P_prdc_scrl_Left")
        self.assertAlmostEqual(s[-2]["strip"]["offset"], 360 * ease(7.2), 1)
        self.assertEqual((s[-1]["strip"]["first"], s[-1]["strip"]["left"]), (0, 0))
        # the words slide in the area: mid-scroll the first word is partly out at the left, still cut to the area
        s = self.strip_run(self.LONG, right, "a", "wait:20", "scene")   # 2.4 frames: offset -24.7
        words = {it["pane"]: it for it in s[-1]["scene"] if it["pane"].startswith("T_prdc_Text_")}
        area = words["T_prdc_Text_01"]["clip"]
        self.assertLess(words["T_prdc_Text_00"]["rect"][0], area[0])
        self.assertTrue(all(w["clip"] == area for w in words.values()), "every word in the area while it scrolls")

    @REAL
    def test_real_strip_pages_follow_the_aspect(self):
        """At 16:9 the words keep their width on the screen (608 / 832 of it in the area's frame) and the margin is
        10, so a page holds more of them: four whole and the fifth cut, against three and the fourth at 4:3."""
        for wide, want in ((False, (0, 3, 2)), (True, (0, 4, 3))):
            st = self.strip_run(self.LONG, wide=wide)[0]["strip"]
            self.assertEqual((st["first"], st["last"], st["whole"]), want, wide)

    @REAL
    def test_real_strip_ignores_presses_while_it_scrolls(self):
        """While the line scrolls, A on an arrow and the 2 button do nothing (the Menu's isInScroll)."""
        right = self.arrow_xy(self.LONG, "P_prdc_scrl_Rght")
        s = self.strip_run(self.LONG, right, "a", "a", "2", "wait:300", "strip")
        self.assertEqual((s[-1]["strip"]["first"], s[-1]["predict"]), (3, 1))

    @REAL
    def test_real_strip_holding_a_repeats(self):
        """A held on the right arrow scrolls on: each time a scroll has ended, on a frame whose pointed time (from
        the press) is not a multiple of 20 (UIButton::onGUIEvent as decompiled). One word a page here: the press at
        T scrolls; holding from T + 20, the next scrolls start at frames 14, 29 and 44 of the hold, each when the one
        before has run its 15; at frame 59 the pointed time is 60 frames, so the fourth waits a frame, to 60. Without
        the hold nothing repeats, and A held on a word does nothing."""
        right = self.arrow_xy(self.LONGER, "P_prdc_scrl_Rght")
        s = self.strip_run(self.LONGER, right, "a", "hold:1100", "wait:300", "strip")
        self.assertEqual(s[-2]["hold"], {"frames": 66, "starts": [14, 29, 44, 60]})
        self.assertEqual(s[-1]["strip"]["first"], 5)
        s = self.strip_run(self.LONGER, right, "a", "wait:1100", "strip")
        self.assertEqual(s[-1]["strip"]["first"], 1, "a press is one page")
        x, y = wii_kbdtest.STRIP_WORD_XY
        s = self.strip_run(self.LONGER, f"p:{x}:{y}", "hold:500", "strip")
        self.assertEqual(s[-1]["focus"], "T_prdc_Text_00")
        self.assertEqual((s[-1]["hold"]["starts"], s[-1]["strip"]["first"]), ([], 0))

    @REAL
    def test_real_strip_word_only_inside_the_text_area(self):
        """A word is pointed only inside the text area (the Menu's mbOnTextArea): the fourth word, cut by the area's
        right edge, is pointed on its part inside and not on its part past the edge; the D-pad sees it cut too."""
        s = self.strip_run(self.LONG, "scene")
        words = {it["pane"]: it for it in s[-1]["scene"] if it["pane"].startswith("T_prdc_Text_")}
        area = words["T_prdc_Text_00"]["clip"]
        x, y, w, h = words["T_prdc_Text_03"]["rect"]
        edge = area[0] + area[2]
        self.assertTrue(x < edge < x + w, "the fourth word crosses the area's right edge")
        inside, outside = f"p:{(x + edge) / 2:.1f}:{y + h / 2:.1f}", f"p:{edge + 5:.1f}:{y + h / 2:.1f}"
        s = self.strip_run(self.LONG, "p:-60:-15", outside, inside, outside)
        self.assertEqual([t["focus"] for t in s[-4:]], ["P_key_15", "P_key_15", "T_prdc_Text_03", "T_prdc_Text_03"])
        graph = self.nav(MENU_U8, f"start:{TYPES['normal']}", "wait:20", "2", "wait:1000",
                         f"cands:{','.join(self.LONG)}", "wait:20")
        gx, _, gw, _ = graph["T_prdc_Text_03"]["rect"]
        self.assertAlmostEqual(gx + gw, edge, 1, "the D-pad's rectangle ends at the area's edge")
        self.assertNotIn("T_prdc_Text_04", graph, "a word past the area is no button")

    @REAL
    def test_real_strip_space_mark_only_for_a_leading_space(self):
        """A candidate's leading space is drawn as the font's space mark U+E057; a space inside a word stays."""
        s = self.strip_run([" lead", "in side", "plain"], "scene")
        texts = [it["text"] for it in s[-1]["scene"] if it["pane"].startswith("T_prdc_Text_")]
        self.assertEqual(texts, ["lead", "in side", "plain"])

    @REAL
    def test_real_pointed_panes_drawn_last(self):
        """The Menu's draw on top (lytgx's lg_draw_last): the pointed key and its label come after the rest of the
        board, so as it grows it covers its neighbours, and the key pointed before stays over the others while it
        shrinks; closing the keyboard and a new start put every key back in its place."""
        def board_tail(step, n):
            return [it["pane"] for it in step["scene"] if it["part"] == "qwerty"][-n:]

        s = self.real("scene", "r", "scene", "close", "scene")
        first, second = s[1]["focus"], s[2]["focus"]
        self.assertNotEqual(first, second)
        self.assertEqual(board_tail(s[1], 2), [first, "T" + first[1:]])
        self.assertEqual(board_tail(s[2], 4), [first, "T" + first[1:], second, "T" + second[1:]])
        self.assertEqual(s[3]["state"], "disappearing")
        self.assertNotIn(second, board_tail(s[3], 4), "closing: nothing drawn on top")
        s = self.run_kbd(MENU_U8, f"start:{TYPES['normal']}", "wait:20", "r", "close", "wait:2000", "stop",
                         f"start:{TYPES['normal']}", "wait:20", "scene")
        self.assertEqual(board_tail(s[-1], 2), [s[-1]["focus"], "T" + s[-1]["focus"][1:]], "only the new focus")

    @REAL
    def test_real_strip_words_clipped_to_the_text_area(self):
        """The strip's words are drawn inside the text area across (UITextArea::Draw's scissor), whole picture high;
        the pointed word is drawn after the others, inside only the area's right edge, so it grows over the window
        to its left and never under the arrows."""
        typed = ("2", "p:-60:-15", "a", "p:48:20", "a", "wait:1000")
        for wide in (False, True):
            words = [it for it in self.real(*typed, "scene", wide=wide)[-1]["scene"]
                     if it["pane"].startswith("T_prdc_Text_") and it["text"]]
            self.assertGreater(len(words), 1)
            area = words[0]["clip"]
            self.assertAlmostEqual(area[2], 390.0, 1, "N_prdcTextArea's width, in the plane at both aspects")
            self.assertEqual((area[1], area[3]), (-KBDUI_H / 2, KBDUI_H), "not cut down or up")
            self.assertTrue(all(w["clip"] == area for w in words))
            # the line fits the area: each word's box is its text and 2 more each side (ku_strip.c's WORD_BOX_PAD),
            # so the text of the first word starts at the area's left edge
            self.assertTrue(all(w["rect"][0] >= area[0] - 2 and w["rect"][0] + w["rect"][2] <= area[0] + area[2] + 2
                                for w in words), "the line fits the area")
            # point at the second word: drawn last in the strip, its clip from the picture's left to the area's right
            w = words[1]
            x, y = w["rect"][0] + w["rect"][2] / 2, w["rect"][1] + w["rect"][3] / 2
            last = self.real(*typed, f"p:{x:.1f}:{y:.1f}", "wait:200", "scene", wide=wide)[-1]
            self.assertEqual(last["focus"], w["pane"])
            strip = [it for it in last["scene"] if it["part"] == "strip"]
            self.assertEqual(strip[-1]["pane"], w["pane"])
            clip = strip[-1]["clip"]
            self.assertEqual(clip[0], -KBDUI_W / 2)
            self.assertAlmostEqual(clip[0] + clip[2], area[0] + area[2], 2)
            self.assertEqual((clip[1], clip[3]), (-KBDUI_H / 2, KBDUI_H))

    @REAL
    def test_real_dict_dialog(self):
        """On the Wii's files, as the US Menu shows it (recording 2026-11-27, 261.5-262 s): the window (552 x 280,
        its middle 63.5 below the layout's) over everything, "Dictionary", English / Français / Español; English in
        use, lit (the white's blue 64: lime) at 1.07; the toggle Français focused pale (blue 160), Español at rest
        (240); the EU group hidden. Picking Français labels Eng "Fra"; B leaves English."""
        # wait:200 after the fade in: English (in use) plays Pushed when the fade ends, then is lit (ToggleOn)
        # (and wait:20 at the end: Eng's Roll-over starts in the update that ends its Focus-IN)
        s = self.dialog("wait:200", "scene", "r", "wait:200", "scene", "a", "wait:400", "wait:1000", "wait:20",
                        dicts=f"0:{US_ALL}:-1", arc=MENU_U8, wait=400)
        self.assertEqual((s[2]["modal"], s[2]["focus"], s[2]["buttons"]), (PART_DICT, "P_PRDC_US_US", 3))
        scene = s[2]["scene"]
        self.assertEqual(scene[-1]["part"], "dict", "drawn last")
        panes = {it["pane"]: it for it in scene if it["part"] == "dict"}
        self.assertEqual(panes["T_PRDC_title"]["text"], "Dictionary")
        self.assertEqual([panes[f"T_PRDC_{d}"]["text"] for d in DICTS[:3]], CAPTIONS[:3])
        self.assertFalse([p for p in panes if "_EU_" in p], "the EU group is hidden")
        window = panes["W_PRDCkeytop_all"]["rect"]
        for got, want in zip(window, (-276.0, -76.5, 552.0, 280.0)):
            self.assertAlmostEqual(got, want, 0)
        self.assertEqual(panes["P_PRDC_US_US"]["white"][2], 64)
        self.assertAlmostEqual(panes["P_PRDC_US_US"]["rect"][2], 160 * 1.07, 0)
        self.assertEqual(panes["P_PRDC_US_Fre"]["white"][2], 240)
        panes = {it["pane"]: it for it in s[4]["scene"] if it["part"] == "dict"}
        self.assertEqual(s[4]["focus"], "P_PRDC_US_Fre")
        self.assertEqual([panes[f"P_PRDC_{d}"]["white"][2] for d in DICTS[:3]], [64, 160, 240])
        self.assertEqual((s[-1]["modal"], s[-1]["dict"], s[-1]["focus"]), (-1, 1, "W_USEU_prdc_lang"))
        self.assertEqual(s[-1]["running"], 0, "the fade out and Eng's focus have ended")
        self.assertEqual(self.text_of_arc(MENU_U8, PART_QWERTY, "T_USEU_prdc_lang", f"dicts:0:{US_ALL}:-1",
                                          f"start:{TYPES['normal']}", "wait:20", "p:-187:130", "a", "wait:400", "r",
                                          "a", "wait:400"), "Fra")
        s = self.dialog("b", "wait:400", dicts=f"0:{US_ALL}:-1", arc=MENU_U8, wait=400)
        self.assertEqual((s[-1]["modal"], s[-1]["dict"]), (-1, 0))

    @REAL
    def test_real_every_part_opens_and_settles(self):
        # Roll-over starts in the update that ends Focus-IN, so it settles one update later
        s = self.real("wait:2000", "wait:20")
        self.assertEqual(s[-1]["running"], 0, "every animation ends")
        self.assertEqual((s[-1]["focus"], s[-1]["ch"]), ("P_key_11", "q"))

    # ---- the cost (the clean-up's step 0: before and after figures) ----

    def test_cost_per_frame(self):
        """What a scripted session costs per update (kbdui_host's count): lg_find, lg_relayout, refresh, the text
        box's wraps and the texts lytgx allocates, for typing (A on the focus, 20 times), a D-pad sweep, a text box
        scroll by its down arrow (A, then 15 frames) and, on the Wii's files, a strip page by its right arrow, and the
        sweep again under a row limit with refuse_past_limit ("refuse": each command counts the rows first). The
        figures are printed (the clean-up's plan compares them before and after; the Wii's own time per frame is
        kbdtest's status, "cost"); checked only that the box lays a text out once (a key wraps at most once, a move or
        a scroll never) and that a key refreshes the keyboard once."""
        arcs = [("small", self.boxed)] + ([("wii", MENU_U8)] if MENU_U8 and os.path.exists(MENU_U8) else [])
        for name, arc in arcs:
            start = ["advance:fake", f"start:{TYPES['normal']}:0:{self.FIVE}", "wait:20"]
            graph = self.nav(arc, *start, *["a"] * 20)
            x, y, w, h = graph["P_txtScrll_UP"]["rect"]   # the caret on the last row: the window can go up
            up = f"p:{x + w / 2:.1f}:{y + h / 2:.1f}"
            sweep = ["r"] * 10 + ["d"] * 3 + ["l"] * 10 + ["u"] * 3
            segs = [("type", ["a"] * 20), ("sweep", sweep), ("box scroll", [up, "a", "hold:250"])]
            if name == "wii":
                graph = self.nav(arc, *start, "2", "wait:1000", f"cands:{','.join(self.LONG)}", "wait:20")
                x, y, w, h = graph["P_prdc_scrl_Rght"]["rect"]
                segs.append(("strip page", [f"p:{x + w / 2:.1f}:{y + h / 2:.1f}", "a", "hold:250"]))
                segs[-1:-1] = [("-", ["p:-", "2", "wait:1000", f"cands:{','.join(self.LONG)}", "wait:20"])]
            tokens = [*start, "count"]
            for _, seg in segs:
                tokens += [*seg, "count"]
            counts = [dict(zip(f[1::2], map(int, f[2::2]))) for f in
                      (line.split() for line in self.host("run", arc, *tokens).splitlines() if line.startswith("count"))]
            segs.append(("refuse", sweep))
            counts += [dict(zip(f[1::2], map(int, f[2::2]))) for f in
                       (line.split() for line in self.host("run", arc, *start[:1], "opt:rows=9", "opt:refuse=1",
                                                           *start[1:], "count", *sweep, "count").splitlines()
                        if line.startswith("count"))][1:]
            print(f"\n{name}: per update   find relayout refresh wrap alloc")
            for (label, _), c in zip(segs, counts[1:]):
                if label == "-":
                    continue
                self.assertGreater(c["updates"], 0, label)
                self.assertLessEqual(c["wrap"], c["updates"] if label == "type" else 0, label)
                if label == "type":   # the key's change and the box's calc: one refresh
                    self.assertLessEqual(c["refresh"], c["updates"], label)
                print(f"  {label:<11} {c['updates']:3} " +
                      " ".join(f"{c[k] / c['updates']:7.1f}" for k in ("find", "relayout", "refresh", "wrap", "alloc")))


if __name__ == "__main__":
    unittest.main()
