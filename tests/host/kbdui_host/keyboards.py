"""Stand-in keyboards for tests/host/test_kbdui.py: U8 archives of layouts and animations made here, with no data
of Nintendo's. small_keyboard is a few keys and the dictionary dialog and number pad; stand_in_keyboard has a
pane of each name kbdui looks for, at the places tests/wii/wii_kbdtest.py steers to (the places the tests press
on the Wii's file too), so one test can run on both."""

import struct

import test_wiifmt

LAYOUTS = ["fs_VK_bg_a", "fs_VK_textBox_a", "fs_VK_ascii_keytop_a", "fs_VK_cellPhone_a", "fs_signWindow_a",
           "fs_VK_predictInput_a", "fs_VK_toolbar_a", "fs_prdicSelWidw_a", "fs_VK_textBox_b"]
# The QWERTY board's Eng button (W_USEU_prdc_lang) in the small layouts.
ENG_XY = (-200, 150)
# The phone pad's key centres (status units, y down): 1-9 in three columns, the 0 under the 8.
DIGIT_XY = {d: (-109 + 116 * ((d - 1) % 3), -41 + 53 * ((d - 1) // 3)) for d in range(1, 10)}
DIGIT_XY[0] = (7, 118)
DOT_XY = (123, 118)
# The small text box's scroll arrows (status units, y down), inside T_2l_TextBox at its right.
BOX_UP_XY, BOX_DOWN_XY = (230.0, -175.0), (230.0, -145.0)
# small_keyboard(fades=True): the arrows' fades' length (half a second), the phone pad switch (status units, y down).
FADE_FRAMES, SMALL_SWITCH = 30, (100, 185)
# stand_in_keyboard: a key's Pushed (fs_VK_ascii_keytop_a_Pushed on P_key_00, every key's), 20 frames as the
# Wii's; the phone pad's tabs' white at rest and lit, and their x in their groups (toggle-ON slides the lit one 12
# towards the keys).
PUSHED_FRAMES, FOCUS_FRAMES = 20, 5
TAB_TEAL, TAB_WHITE = (144, 220, 232, 255), (251, 254, 254, 255)
TAB_X, TAB_LIT_X = -20.0, -8.0
LOCATION_ADJUST = 4   # a pane's flag: lytgx's widescreen rule narrows it at 16:9


def text_pane(font_w, font_h, line_space=0.0, material=0):
    """A txt1 pane's body with no text of its own, centred, at a font size of font_w x font_h."""
    return (struct.pack(">HHHHBBxxI", 0, 0, material, 0, 4, 1, 116) +
            struct.pack(">IIffff", 0, 0, font_w, font_h, 0.0, line_space))


def pic_pane(material=0):
    """A pic1 pane's body: white vertices, the material, no texture coordinates."""
    return struct.pack(">4IHBB", *[0xFFFFFFFF] * 4, material, 0, 0)


def rlyt(secs):
    out = b"RLYT" + struct.pack(">HHIHH", 0xFEFF, 8, 0, 16, len(secs)) + b"".join(secs)
    return out[:8] + struct.pack(">I", len(out)) + out[12:]


def layout(panes):
    """A layout of null panes under the root: [(name, (x, y) in file units, y up, (w, h))]; a bnd1 for B_ names,
    and a text pane for an entry with a font size after the size: (name, at, size, font_w, font_h)."""
    secs = [b"lyt1" + struct.pack(">IB3xff", 20, 1, 608.0, 456.0), test_wiifmt.pane(b"pan1", "RootPane"),
            b"pas1" + struct.pack(">I", 8)]
    for name, at, size, *text in panes:
        tag = b"bnd1" if name.startswith("B_") else b"txt1" if text else b"pan1"
        secs.append(test_wiifmt.pane(tag, name, text_pane(*text) if text else b"", at=at, size=size))
    secs.append(b"pae1" + struct.pack(">I", 8))
    return rlyt(secs)


def P(name, x=0.0, y=0.0, w=10.0, h=10.0, *kids, font=(16.0, 16.0), line=0.0, mat=0, adjust=False, shown=True):
    """A pane for tree(): at (x, y) from its parent's place in status units (y down), w x h. Its kind by its name:
    N_ a group (its kids under it), B_ a hit pane, T_ a text pane (font, line spacing), any other a picture (its
    material: an index into tree()'s materials). adjust: the location adjust flag; shown: the visible flag."""
    return {"name": name, "at": (float(x), -float(y)), "size": (float(w), float(h)), "kids": kids, "font": font,
            "line": line, "mat": mat, "flags": int(shown) | (LOCATION_ADJUST if adjust else 0)}


def tree(panes, materials=((255, 255, 255, 255),)):
    """A layout of P panes under the root, and a material for each white colour in `materials` (no texture)."""
    mats = [f"m{i}".encode().ljust(20, b"\0") + struct.pack(">4h4h4h", 0, 0, 0, 0, *white, 0, 0, 0, 0) + bytes(16) +
            struct.pack(">I", 0) for i, white in enumerate(materials)]
    offs, at = [], 8 + 4 + 4 * len(mats)
    for m in mats:
        offs.append(at)
        at += len(m)
    mat1 = struct.pack(">HH", len(mats), 0) + b"".join(struct.pack(">I", o) for o in offs) + b"".join(mats)
    secs = [b"lyt1" + struct.pack(">IB3xff", 20, 1, 608.0, 456.0), b"mat1" + struct.pack(">I", 8 + len(mat1)) + mat1,
            test_wiifmt.pane(b"pan1", "RootPane")]

    def add(ps):
        secs.append(b"pas1" + struct.pack(">I", 8))
        for p in ps:
            n = p["name"]
            if n.startswith("N_"):
                tag, extra = b"pan1", b""
            elif n.startswith("B_"):
                tag, extra = b"bnd1", b""
            elif n.startswith("T_"):
                tag, extra = b"txt1", text_pane(*p["font"], p["line"], p["mat"])
            else:
                tag, extra = b"pic1", pic_pane(p["mat"])
            secs.append(test_wiifmt.pane(tag, n, extra, flags=p["flags"], at=p["at"], size=p["size"]))
            if p["kids"]:
                add(p["kids"])
        secs.append(b"pae1" + struct.pack(">I", 8))

    add(panes)
    return rlyt(secs)


def hermite(target, *keys):
    """An animation curve: target, Hermite keys (frame, value) with slope 0."""
    return target, b"".join(struct.pack(">fff", f, v, 0.0) for f, v in keys), len(keys)


def brlan(frames, entries):
    """An animation of `frames`: entries [(pane, material, [(tag, [curve])])]: RLPA's targets 0 x, 1 y; RLMC's 8-11
    the material's white."""
    def tag(name, curves):
        head = name + bytes([len(curves), 0, 0, 0])
        at = len(head) + 4 * len(curves)
        offs, body = [], b""
        for target, data, n in curves:
            offs.append(at + len(body))
            body += bytes([0, target]) + struct.pack(">HHHI", 2 << 8, n, 0, 12) + data
        return head + b"".join(struct.pack(">I", o) for o in offs) + body

    def entry(name, material, tags):
        at = 24 + 4 * len(tags)
        offs, body = [], b""
        for t in tags:
            offs.append(at + len(body))
            body += tag(*t)
        return (name.encode().ljust(20, b"\0") + bytes([len(tags), material, 0, 0]) +
                b"".join(struct.pack(">I", o) for o in offs) + body)

    blobs = [entry(*e) for e in entries]
    head = struct.pack(">HBxHHI", frames, 1, 0, len(blobs), 20)
    first = 8 + len(head) + 4 * len(blobs)
    offs = []
    for b in blobs:
        offs.append(first)
        first += len(b)
    pai = b"pai1" + struct.pack(">I", first) + head + b"".join(struct.pack(">I", o) for o in offs) + b"".join(blobs)
    out = b"RLAN" + struct.pack(">HHIHH", 0xFEFF, 8, 0, 16, 1) + pai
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
    files["arc/blyt/fs_prdicSelWidw_a.brlyt"] = layout(dict_dialog())
    # The number entry: the phone pad's keys where the real file has them (file units, y up), the number box's
    # group and text, the toolbar's buttons and labels (left of the QWERTY grid's right column, so the D-pad
    # tests above never step onto them).
    pad = [(f"W_CPkey_{i:02d}", (x, -y), (116.0, 54.0)) for i, (x, y) in
           enumerate(DIGIT_XY[d] for d in (1, 2, 3, 4, 5, 6, 7, 8, 9))]
    pad += [("W_CPkey_10", (7.0, -118.0), (116.0, 54.0)), ("W_CPkey_DELETE", (264.0, 41.0), (116.0, 54.0))]
    # The dot key right of the 0 (shown only for a field with the dot option).
    pad += [("W_CPkey_11", (float(DOT_XY[0]), -float(DOT_XY[1])), (116.0, 54.0))]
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


# The dictionary toggles' places (file units, y up): the US group's three, then the EU group's six.
DICT_PLACES = [("US_US", (-180, -85)), ("US_Fre", (0, -85)), ("US_Spa", (179, -85)), ("EU_UK", (-179, -39)),
               ("EU_Ger", (0, -39)), ("EU_Fre", (179, -39)), ("EU_Spa", (-179, -136)), ("EU_Ita", (0, -136)),
               ("EU_Dut", (179, -136))]


def dict_dialog():
    """The dictionary dialog for layout(): the title, both groups' toggles where the real file has them (file
    units, y up), each with its B_ pane and caption, and the group panes."""
    dialog = [("N_PRDCkeytop_all", (0.0, 0.0), (64.0, 64.0)), ("T_PRDC_title", (0.0, 50.0), (480.0, 48.0)),
              ("N_PRDCkey_US", (0.0, 0.0), (64.0, 64.0)), ("N_PRDCkey_EU", (0.0, 0.0), (64.0, 64.0))]
    for name, (x, y) in DICT_PLACES:
        dialog += [(f"{p}_PRDC_{name}", (float(x), float(y)), (160.0, 80.0)) for p in ("P", "B", "T")]
    return dialog


def key(name, x, y, w=43.0, h=35.0, label=True):
    """A key's plate with its label in it (T_ and the rest of the name)."""
    return [P(name, x, y, w, h, *([P("T" + name[1:], 0, 0, w - 8, h - 8, font=(20.0, 20.0), adjust=True)]
                                  if label else []))]


def stand_in_keyboard():
    """Every part, with the panes kbdui finds by name at the places the Wii's file has them (status units, y down):
    QWERTY's five rows (their keys 43 apart), Backspace, Shift, Caps, Enter, Space, Eng and the symbols button;
    the toolbar's Back and OK (172 wide, location adjusted, as their labels) over a back that is not, and the
    board switches; the phone pad's keys, tabs (each in a group of its own), Enter and the dictionary and symbols
    buttons; the symbols window's 20 keys, its arrows and Close; the strip's text area (390 wide), twenty words,
    arrows and switch; the text box (T_2l_TextBox 488 x 76, a row 37, its window in N_TextBox, location adjusted,
    8 to its left) with its title and arrows; the number box and the dictionary dialog as small_keyboard's; and
    the letters' paper: my_Memo_a (a body a row, 42) and my_LetterL (a body four rows), each with the band's text
    pane (413 wide, a row 42), the hint, the arrows and the Message Board's panes kbdui hides. Animations: a key's
    Pushed (PUSHED_FRAMES) and the tabs' normal (TAB_TEAL at TAB_X) and toggle-ON (TAB_WHITE at TAB_LIT_X)."""
    files = {}
    files["arc/blyt/fs_VK_bg_a.brlyt"] = tree([P("BC_white", 0, 0, 608, 456)])
    files["arc/blyt/fs_VK_textBox_a.brlyt"] = tree([
        P("N_TextBox", -33, -160, 8, 8, P("W_TextBox_00", 8, 0, 556, 100), adjust=True),
        P("T_2l_TextBox", -25, -161.67, 488, 76, font=(32.0, 37.0)),
        P("T_title_text", -2, -155.67, 532, 76, font=(32.0, 37.0)),
        P("P_txtScrll_UP", 245, -185, 20, 20), P("P_txtScrll_DOWN", 245, -135, 20, 20)])
    qwerty = []
    for first, n, x0, y in ((0, 11, -253, -50), (11, 10, -232, -15), (21, 10, -166, 20), (31, 10, -156, 55)):
        for i in range(n):
            qwerty += key(f"P_key_{first + i:02d}", x0 + 43 * i, y)
    for i, x in zip(range(44, 50), (-124, -81, 123, 166, 209, 252)):
        qwerty += key(f"P_key_{i:02d}", x, 90)
    qwerty += key("P_key_DELETE", 236, -50, 70, 32) + key("P_key_LF", 225, -15, 92, 32)
    qwerty += key("P_key_CAPS", -232, 20, 84, 32) + key("P_key_SHIFT", -227, 55, 94, 32)
    qwerty += key("P_key_SPACE", 21, 90, 156, 32)
    qwerty += key("W_USEU_prdc_lang", -187, 130, 174, 40) + key("W_USEU_Chng_sign", 186, 129, 174, 40)
    files["arc/blyt/fs_VK_ascii_keytop_a.brlyt"] = tree(qwerty)
    # A letter's key plays the files' P_key_00 entries; Backspace, Space, Shift and Caps their own.
    for anim, frames in (("Focus-IN", FOCUS_FRAMES), ("Focus-OUT", FOCUS_FRAMES), ("Pushed", PUSHED_FRAMES)):
        files[f"arc/anim/fs_VK_ascii_keytop_a_{anim}.brlan"] = brlan(frames, [
            (name, 0, [(b"RLPA", [hermite(6, (0.0, 1.0), (float(frames), 1.0))])])
            for name in ("P_key_00", "P_key_DELETE", "P_key_SPACE", "P_key_LF")])
    files["arc/blyt/fs_VK_toolbar_a.brlyt"] = tree([
        P("N_UP", 0, 0, 8, 8, P("P_toolbar_mskUP", 0, -211, 608, 38)),
        P("N_DOWN", 0, 0, 8, 8, P("P_toolbar_back", 0, 61, 612, 342),
          P("P_BT_cancel", -195, 185, 172, 52, adjust=True), P("B_BT_cancel", -195, 185, 172, 52, adjust=True),
          P("T_BT_cancel", -195, 185, 120, 30, adjust=True),
          P("P_BT_confirm", 198, 185, 172, 52, adjust=True), P("B_BT_confirm", 198, 185, 172, 52, adjust=True),
          P("T_BT_confirm", 198, 185, 120, 30, adjust=True),
          P("P_kyChng_QWERTY", -33, 184, 60, 38), P("P_kyChng_CP", 32, 184, 58, 38))])
    phone = []
    for i, d in enumerate((1, 2, 3, 4, 5, 6, 7, 8, 9)):
        phone += key(f"W_CPkey_{i:02d}", *DIGIT_XY[d], 116, 54, label=False)
    phone += [P("W_CPkey_09", -109, 118, 116, 54), P("W_CPkey_10", 7, 118, 116, 54), P("W_CPkey_11", 123, 118, 116, 54),
              P("W_CPkey_DELETE", 264, -41, 116, 54), P("W_CPkey_LF", 263, 12, 116, 54),
              P("W_prdcModeBT_EU", -109, 118, 116, 54), P("W_othersBT_EU", 123, 118, 116, 54)]
    phone += [P(f"T_CPkey_{i:02d}", *(DIGIT_XY[i + 1] if i < 9 else (7 + 116 * (i - 10), 118)), 100, 40)
              for i in range(12)]
    # kbdui places the tabs itself (ku_place_phone: 53 apart in their group, the hit pane the tab's child), in a
    # group 3 above the keys' rows as the Wii's.
    phone += [P("N_KeyChange_all", -239, -3, 8, 8, *(
        P(f"W_ChngTag_{i:02d}", TAB_X, -38 + 53 * i, 136, 54, P(f"T_ChngTag_{i:02d}", 0, 0, 128, 40),
          P(f"B_ChngTag_{i:02d}", 0, 0, 136, 54), mat=1 + i) for i in range(4)))]
    files["arc/blyt/fs_VK_cellPhone_a.brlyt"] = tree(phone, materials=((255, 255, 255, 255),) + (TAB_TEAL,) * 4)
    files.update({f"arc/anim/fs_VK_cellPhone_a_{name}.brlan": brlan(2, [
        ("W_ChngTag_00", 0, [(b"RLPA", [hermite(0, (0.0, x), (1.0, x))])]),
        ("W_ChngTag_00", 1, [(b"RLMC", [hermite(8 + c, (0.0, v), (1.0, v)) for c, v in enumerate(white)])])])
        for name, x, white in (("normal", TAB_X, TAB_TEAL), ("toggle-ON", TAB_LIT_X, TAB_WHITE))})
    # A tab's focus, Pushed and going off (the Wii's are W_ChngTag_00's, every tab's).
    files.update({f"arc/anim/fs_VK_cellPhone_a_{name}.brlan": brlan(frames, [
        ("W_ChngTag_00", 0, [(b"RLPA", [hermite(6, (0.0, 1.0), (float(frames), 1.0))])])])
        for name, frames in (("Focus-IN", FOCUS_FRAMES), ("Focus-OUT", FOCUS_FRAMES), ("Pushed", PUSHED_FRAMES),
                             ("toggle-OFF", FOCUS_FRAMES))})
    sign = []
    for i in range(20):
        sign += key(f"P_SGNkey_{i:02d}", -215 + 107.5 * (i % 5), -42.5 + 53 * (i // 5), 102, 48)
    sign += key("P_SGNkey_prev", -215, 168.5, 102, 48) + key("P_SGNkey_next", -107, 168.5, 102, 48)
    sign += key("P_SGNkey_close", 160, 168.5, 210, 52) + [P("T_SGN_pageNumber", 0, -100, 60, 30)]
    files["arc/blyt/fs_signWindow_a.brlyt"] = tree(sign)
    files["arc/blyt/fs_VK_predictInput_a.brlyt"] = tree([
        # The words' group: kbdui places each word KU_STRIP_LEFT (-477) and on in its frame, the text area's left.
        P("N_prdcTextArea", -80, -88, 390, 38),
        P("N_prdc_Texts", 202, -88, 8, 8, *(P(f"T_prdc_Text_{i:02d}", 0, 0, 40, 38, font=(20.0, 20.0), adjust=True)
                                          for i in range(20))),
        P("P_prdc_scrl_Left", -293, -88, 36, 32), P("P_prdc_scrl_Rght", 180, -88, 36, 32),
        P("W_OnOff_Area", 239, -88, 74, 36), P("P_OnBtn", 239, -88, 60, 30), P("P_OffBtn", 239, -88, 60, 30)])
    dialog = [P("W_PRDCkeytop_all", 0, 63.5, 552, 280), P("T_PRDC_title", 0, -50 + 63.5, 480, 48, adjust=True)]
    for group, names in (("US", DICT_PLACES[:3]), ("EU", DICT_PLACES[3:])):
        dialog.append(P(f"N_PRDCkey_{group}", 0, 0, 8, 8, *(
            p for name, (x, y) in names for p in (P(f"P_PRDC_{name}", x, -y, 160, 80),
                                                    P(f"B_PRDC_{name}", x, -y, 160, 80),
                                                    P(f"T_PRDC_{name}", x, -y, 140, 40, adjust=True)))))
    files["arc/blyt/fs_prdicSelWidw_a.brlyt"] = tree([P("N_PRDCkeytop_all", 0, 0, 8, 8, *dialog)])
    files["arc/blyt/fs_VK_textBox_b.brlyt"] = tree([
        P("N_TextBox", 0, -180, 8, 8, P("W_TextBox_00", 0, 0, 504, 80), adjust=True),
        P("T_2l_TextBox", 0, -126, 472, 60, font=(47.0, 57.0)), P("T_title_text", 0, -160, 472, 40),
        P("N_separateBarAll", 0, -126, 8, 8, *(P(f"P_sprtBar_{i:02d}", -117 + 117 * i, 0, 4, 40) for i in range(3)))])
    for name, body, per in (("my_Memo_a", "Body_s", 1), ("my_LetterL", "LetterE", 4)):
        files[f"arc/blyt/{name}.brlyt"] = tree([
            P("N_Memo", 0, 0, 8, 8,
              P("N_TopBtn", 0, -250, 8, 8, P("ArwR", 200, 0, 20, 20), P("ArwL", -200, 0, 20, 20)),
              P("Nigaoe", -200, -220, 40, 40), P("T_Nigaoe", -150, -220, 100, 30), P("T_Header", 0, -220, 300, 30),
              P("N_Pic", 0, -100, 8, 8, P("Pic", 0, 0, 100, 80), P("MaskReply", 0, 0, 100, 80)),
              P("T_Letter", 0, -50, 100, 30),
              P("N_Body", 0, -163, 8, 8, P(body, 8, 0, 516, 42 * per)),
              P("N_Footer", 0, -100 + 42 * per, 8, 8, P("Footer_s", 0, 0, 516, 68)),
              P("T_2l_TextBox", 0, -163, 413, 84, font=(29.24, 30.0), line=12.0),
              P("T_TouchLetter", 0, -163, 413, 42)),
            P("N_txt_scrl", 230, -160, 8, 8, P("P_txtScrll_UP", 0, -15, 20, 20), P("P_txtScrll_DOWN", 0, 15, 20, 20))])
        files.update({f"arc/anim/{name}_{fade}.brlan": brlan(FADE_FRAMES, [
            ("P_txtScrll_UP", 0, [(b"RLVC", [hermite(16, (0.0, a), (float(FADE_FRAMES), b))])])])
            for fade, a, b in (("Fade_IN", 0.0, 255.0), ("Fade_OUT", 255.0, 0.0))})
    return test_wiifmt.u8(files)
