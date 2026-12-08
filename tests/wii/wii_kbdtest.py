#!/usr/bin/env python3
"""The keyboard test (opened from the PC) on a Wii, as a queue job: this tree's HBC
(channel DOL) opens the keyboard test (`hbc.py buttons k`), types "the" on
the QWERTY board with the D-pad and A, and checks through HBC's status that
the text is "the" with the Wii's English dictionary loaded and "the" among
the candidates; B deletes the e; 1 goes back. A picture of the screen goes
to the run folder (keyboard.png).

With the Wii Menu's look (status "look": "wii", when sofkeybd.ash and the
font are on the card) the keys are the Wii's own layout, not a grid of
widgets, so the same path of D-pad presses does not land on the same keys:
the test steers by the status's "focus" (the focused button's name and
centre, in layout units) toward each key's known place, and also saves
keyboard_shift.png, keyboard_symbols.png and keyboard_phone.png, each after
checking the status shows that state, and keyboard_strip_word.png with the
strip's first word pointed (grown, drawn over the rest, cut only at the
text area's right). Shift and Caps are each turned on by A on the key
(keyboard_shift_key.png, keyboard_caps_key.png: lit and pointed), shown lit
at rest with the focus on a (keyboard_shift_lit.png, keyboard_caps_lit.png:
the layout's own toggle animations, kbdui 0.14.0) and turned off again by A
on them. Then "erm..." typed after "th" until the candidates do
not fit the strip's text area (status "strip": "right"): A on the right arrow
scrolls a page (keyboard_strip_scroll.png straight after the press,
keyboard_strip_page2.png at rest: "first" past 0, the left arrow shown), the
left arrow scrolls back to the first word, and B takes the letters away;
holding A on an arrow is checked on the PC only (tests/host/test_kbdui.py).
The status's "aspect" ("4:3" or
"16:9", the console's TV shape) must be there: at 16:9 the layouts follow
the Wii Menu's widescreen rule, while the focus stays in layout units.

The status's "feedback" counts what the keyboard reported for sounds and
rumble (kbdui_feedback_next) by kind: with "th" typed, A on the focused key
is one "type", B one "delete", and a D-pad move one "focus" that asks for a
rumble pulse ("rumble_asks", with the console's rumble on: every focus
rumbles, kbdui 0.13.0) and starts none ("rumbles"): HBC pulses the
controller that moved the focus, and a press from the PC is no controller's.

Back on QWERTY, the Eng button opens the dictionary dialog (status "modal":
7) on English (keyboard_dict.png); Français focused (keyboard_dict_focus.png)
and picked closes it with "dictionary": "FRCA" and the focus on Eng, which
reads "Fra" (keyboard_dict_fra.png); English is picked back, and B closes the
dialog with the dictionary and the text unchanged.

The Wii look opens on a text field (status "preset": "predict", on the board
the memo says) with its hint "Type here" in the empty box (keyboard_hint.png), gone once a letter is
typed. `hbc.py buttons s` suspends the keyboard hidden, as under an app's
dialog (status "suspended": 2, keyboard_suspended.png): a D-pad press then
moves nothing; s again resumes it with the focus, text, board and page as
they were. Before that, `hbc.py buttons c` opens the field again with its
"th" under the Wii Menu's controls (status "controls": "menu"): - deletes the
h, Left and Right move the caret ("cursor") and not the focus
(keyboard_menu_caret.png), Right at the end types no space in this one-line
field, B and + change nothing; c again goes back to kbdui's controls and the
h is typed again. B held as Shift is checked on the PC only (hbc.py's
presses last one frame), as is B on a phone key (tests/host/test_kbdui.py).

Then `hbc.py buttons k` while the keyboard is open goes on to the next
field: the number entry (status "type": "numeric"): 2468 and 0 typed by
steering, + 2 - change nothing, B deletes (keyboard_numeric.png, and
keyboard_numeric_pressed.png straight after a press); then the PIN ("pin"):
five digits give the limit's four (keyboard_pin.png, masked); then a Mii's
name ("mii_name": its hint, no strip, keyboard_mii_name.png), where the
phone pad and its ABC tab are picked; k goes back to the letters, which open
on the phone pad's ABC as the memo kept it (status "memo"), and are set back
to Abc and QWERTY. There "hbc" (LEARN_WORD) is typed and OK pressed: OK
ends the word, so the keyboard learns it, and closes the test (else 1 closes
it). Then the Wii's own files (status "memo_file", "learned_file", named by
its console ID) are read back: the memo's 8 bytes say what the last keyboard
left, and the learned file, read before OK and after, holds "hbc" used once
more (the first time on a Wii, its words come from the shared learned.txt
older HBCs wrote, which stays as it was), with no .part left.

Every press first checks the status shows the keyboard open; A only with
the focus on the button meant. The memo makes a run start where the last
one left the keyboard: a run that opens on the phone pad goes to QWERTY
first, and the symbols page is checked as a step from where it was.

Needs the dictionaries on the card (HOME > HBC > Save Wii Menu art).

queue: wiibench.py add --wii devwii --name kbdtest --cwd REPO --timeout 600 -- <python> tests/wii/wii_kbdtest.py
"""

import os
import pathlib
import sys
import time

root = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(root / "tests" / "lib"))
import testenv  # noqa: E402,F401  tools/ and every test layer on sys.path
import wii_checks  # noqa: E402
import hbc  # noqa: E402

# From the first key ("1", focused on opening): down to q, right to t, A;
# down to g, right to h, A; up to y, left to e, A.
TYPE_THE = "drrrra" + "dra" + "ullla"


# Key centres of the QWERTY board in layout units (608x456, y down), from the
# Wii Menu's fs_VK_ascii_keytop_a: (first x, y, characters, step).
ROWS = [(-232, -15, "qwertyuiop"), (-167, 20, "asdfghjkl'"), (-154, 55, "zxcvbnm,./")]
STEP = 43
# The candidate strip's first word (fs_VK_predictInput_a), at the text area's left edge.
STRIP_WORD, STRIP_WORD_XY = "T_prdc_Text_00", (-250, -88)
# The strip's arrows, both right of the text area (layout units, the same at 4:3 and 16:9; tests/host/test_kbdui.py
# finds them on the Wii's files).
STRIP_RIGHT, STRIP_RIGHT_XY = "P_prdc_scrl_Rght", (180, -88)
STRIP_LEFT, STRIP_LEFT_XY = "P_prdc_scrl_Left", (138, -88)


def key_xy(ch):
    for x0, y, chars in ROWS:
        if ch in chars:
            return x0 + STEP * chars.index(ch), y
    raise KeyError(ch)


def keyboard(wii):
    """HBC's keyboard status. One retry after a transient network error (a
    connect timeout while HBC is busy drawing a page slide ended a run in the
    symbols page-2 step); a second failure still raises. Every press still
    checks keyboard.open first (send), so a retry never presses blind."""
    try:
        return hbc.status(wii).get("keyboard", {})
    except (OSError, hbc.HBCError) as exc:
        print(f"status failed ({exc!r}), retrying once", flush=True)
        time.sleep(2)
        return hbc.status(wii).get("keyboard", {})


class Closed(SystemExit):
    """The keyboard is not open: nothing more is pressed."""


def settled(wii, k=None):
    """The keyboard's status (`k`, else read now) once it is past "appearing":
    while it appears (500 ms) it takes no input and its panes, the focus's
    place with them, are still sliding up (y 185 at the start against -15 at
    rest for q), so one still appearing is waited for once."""
    k = keyboard(wii) if k is None else k
    if k.get("state", "visible") == "appearing":
        time.sleep(0.6)
        k = keyboard(wii)
    return k


def send(wii, keys, want=None):
    """Buttons to the Wii, only while the keyboard test is open (and, with
    want, its focus is on that pane). Closed, a D-pad or A press would act on
    HBC's app list and launch an app (devwii sat in USB Loader GX for 70
    minutes that way): the test stops with a FAIL instead. "k" opens it.
    A key for the keyboard goes only while it is "visible": it takes no input
    while it appears or disappears (500 ms each), so one still appearing is
    waited for once (settled). HBC's own (1: Cancel, c: the other controls,
    s: suspend) go in any state."""
    if keys != "k":
        k = keyboard(wii)
        if k.get("open") is not True:
            print(f"FAIL the keyboard is not open, nothing pressed ({keys!r})", flush=True)
            raise Closed(1)
        if set(keys) - set("1cs"):
            k = settled(wii, k)
        if set(keys) - set("1cs") and k.get("state", "visible") != "visible":
            print(f"FAIL the keyboard is {k.get('state')!r}, not visible: nothing pressed ({keys!r})", flush=True)
            raise Closed(1)
        if want and k.get("focus", {}).get("name") != want:
            print(f"FAIL the focus is on {k.get('focus', {}).get('name')!r}, not {want!r}: nothing pressed", flush=True)
            raise Closed(1)
    hbc.send_buttons(wii, keys)


def press(wii, keys, settle=1.0, want=None):
    send(wii, keys, want)
    time.sleep(settle + 0.05 * len(keys))
    return keyboard(wii)


STEER_STEPS = 40


def steer_key(focus, xy, tries):
    """The D-pad key to press from `focus` (the status's focus: name, x, y)
    toward xy: first the way with the larger gap, then the other, then the
    two away. `tries` counts the times the focus has been on this button
    (1 the first time): each new try takes the next of the four ways, so a
    press that left the focus where it was (a row's end), or a walk back to
    a button seen before, tries another. tests/host/test_kbdui.py runs this
    on the D-pad's moves of the Wii's files."""
    dx, dy = xy[0] - focus["x"], xy[1] - focus["y"]
    vert, horiz = "d" if dy > 0 else "u", "r" if dx > 0 else "l"
    dirs = [vert, horiz] if abs(dy) > abs(dx) else [horiz, vert]
    dirs += [d for d in "udlr" if d not in dirs]
    return dirs[(tries - 1) % 4]


def steer(wii, want, xy, check, steps=STEER_STEPS):
    """D-pad toward xy until the focused button is `want` (its name).

    xy only picks the direction (steer_key); the loop ends on the name. The
    focus's place is read only once the keyboard has appeared (settled): while
    it slides up, the place is not the one xy is measured against."""
    trail = []
    visits = {}
    for _ in range(steps):
        f = settled(wii).get("focus", {})
        if f.get("name") == want:
            return True
        if "x" not in f:
            time.sleep(0.5)
            continue
        trail.append(f"{f['name']}({f['x']},{f['y']})")
        visits[f["name"]] = visits.get(f["name"], 0) + 1
        send(wii, steer_key(f, xy, visits[f["name"]]))
        time.sleep(0.5)
    print(f"steer to {want} failed, trail: {' '.join(trail)}", flush=True)
    return False


# The number entry's keys (fs_VK_cellPhone_a's W_CPkey_*, layout units, y down): 1-9 in three columns, the 0
# under the 8 (W_CPkey_10); tests/host/test_kbdui.py checks the same places on the Wii's files.
DIGIT_XY = {d: (-109 + 116 * ((d - 1) % 3), -41 + 53 * ((d - 1) // 3)) for d in range(1, 10)}
DIGIT_XY[0] = (7, 118)
DIGIT_PANE = {d: f"W_CPkey_{d - 1:02d}" for d in range(1, 10)}
DIGIT_PANE[0] = "W_CPkey_10"


def print_cost(k):
    """The field's CPU time per frame (kbdui_update and kbdui_draw, ms) and lytgx's counts per draw, printed as each
    field ends: the clean-up's before and after, one line a field."""
    print(f"cost {k.get('preset')} board {k.get('board')}: {k.get('cost')}", flush=True)


def next_type(wii, want):
    """HBCB k while the keyboard test is open: the next keyboard type. Only while it is open (closed, k would
    open the test from the app list instead); the status must then name `want`."""
    k = keyboard(wii)
    if k.get("open") is not True:
        print(f"FAIL the keyboard is not open, k not sent (for {want!r})", flush=True)
        raise Closed(1)
    print_cost(k)
    hbc.send_buttons(wii, "k")
    time.sleep(2)
    return keyboard(wii)


def type_digits(wii, digits):
    """Steers to each digit's key and presses A on it (only with the focus on that key)."""
    for ch in digits:
        name = DIGIT_PANE[int(ch)]
        if not steer(wii, name, DIGIT_XY[int(ch)], None):
            return False
        send(wii, "a", want=name)
        time.sleep(0.6)
    return True


def number_entry(wii, out, check):
    """The number entry (KBDUI_PRESET_WII_NUMBER: 16 digits) and the PIN (KBDUI_PRESET_PIN: 4 digits, masked),
    opened in turn with HBCB k from the letter keyboard, each with its hint; then a Mii's name (mii_name)."""
    k = next_type(wii, "numeric")
    check(k.get("type") == "numeric" and k.get("board") == 3,
          f"k opens the number entry on the digits board ({k.get('type')}, {k.get('board')})")
    if k.get("type") != "numeric":
        return
    check(k.get("text") == "" and k.get("focus", {}).get("name") == "W_CPkey_01",
          f"it opens empty, on the 2 ({k.get('text')!r}, {k.get('focus', {}).get('name')})")
    check(k.get("preset") == "wii_number" and k.get("hint") == "Wii Number",
          f"a Wii number with its hint ({k.get('preset')!r}, {k.get('hint')!r})")
    snap(wii, out, "keyboard_numeric_hint.png")
    check(type_digits(wii, "2468"), "steered to 2, 4, 6 and 8")
    time.sleep(1)
    k = keyboard(wii)
    check(k.get("text") == "2468", f"the digits are typed ({k.get('text')!r})")
    snap(wii, out, "keyboard_numeric.png")
    # A key's Pushed animation pops it big and lime at its peak (the recording's 6): the picture straight after.
    ok = steer(wii, DIGIT_PANE[0], DIGIT_XY[0], None)
    check(ok, "steered to the 0")
    if ok:
        send(wii, "a", want=DIGIT_PANE[0])
        snap(wii, out, "keyboard_numeric_pressed.png")
        time.sleep(1.5)
    k = press(wii, "+2-", 1.5)
    check(k.get("text") == "24680" and k.get("shift") == 0 and k.get("predict") == 0,
          f"+, 2 and - change nothing ({k.get('text')!r}, shift {k.get('shift')}, predict {k.get('predict')})")
    k = press(wii, "b")
    check(k.get("text") == "2468", f"B deletes a digit ({k.get('text')!r})")
    k = next_type(wii, "pin")
    check(k.get("type") == "pin" and k.get("text") == "", f"k opens the PIN entry ({k.get('type')}, {k.get('text')!r})")
    if k.get("type") != "pin":
        return
    check(k.get("hint") == "Enter the PIN", f"the PIN's hint ({k.get('hint')!r})")
    check(type_digits(wii, "13579"), "steered to 1, 3, 5, 7 and 9")
    time.sleep(1)
    k = keyboard(wii)
    check(k.get("text") == "1357", f"the PIN holds 4 digits ({k.get('text')!r})")
    snap(wii, out, "keyboard_pin.png")
    mii_name(wii, out, check)


def steer_press(wii, check, name, xy, what, key, want, settle=1.5):
    """Steers to `name` and presses A on it (only with the focus there); then the status's `key` must be `want`."""
    ok = steer(wii, name, xy, None)
    check(ok, f"steered to {what}")
    if not ok:
        return None
    k = press(wii, "a", settle, want=name)
    check(k.get(key) == want, f"{what} gives {key} {want} ({k.get(key)})")
    return k if k.get(key) == want else None


SHIFT_XY, CAPS_XY = (-227, 55), (-232, 20)


def shift_caps(wii, out, check):
    """Shift and Caps by the D-pad and A, lit by the layout's own animations (kbdui 0.14.0): A on Shift lights it
    pointed (keyboard_shift_key.png), the focus moved to a: lit at rest (keyboard_shift_lit.png); A on it again puts
    it out. The same for Caps (keyboard_caps_key.png, keyboard_caps_lit.png)."""
    for name, xy, key, png in (("P_key_SHIFT", SHIFT_XY, "shift", "shift"), ("P_key_CAPS", CAPS_XY, "caps", "caps")):
        if not steer_press(wii, check, name, xy, f"the {png.title()} key", key, 1):
            return
        snap(wii, out, f"keyboard_{png}_key.png")
        ok = steer(wii, "P_key_21", key_xy("a"), None)
        check(ok, "steered to a")
        if not ok:
            return
        time.sleep(1.5)
        k = keyboard(wii)
        check(k.get(key) == 1, f"{png.title()} stays on with the focus off it ({k.get(key)})")
        snap(wii, out, f"keyboard_{png}_lit.png")
        if not steer_press(wii, check, name, xy, f"the {png.title()} key again", key, 0):
            return


def mii_name(wii, out, check):
    """k after the PIN: a Mii's name (KBDUI_PRESET_MII_NAME): its hint, no strip and no prediction. The phone pad and
    its ABC tab picked there are the memo the next field opens with: k goes back to the letters on the phone pad's
    ABC (the status's memo says so), which are then set back to Abc and QWERTY for the next run."""
    k = next_type(wii, "mii_name")
    check(k.get("preset") == "mii_name" and k.get("type") == "normal" and k.get("text") == "",
          f"k opens a Mii's name ({k.get('preset')}, {k.get('type')}, {k.get('text')!r})")
    if k.get("preset") != "mii_name":
        return
    check(k.get("hint") == "Mii name", f"its hint ({k.get('hint')!r})")
    check("strip" not in k and k.get("predict") == 0, f"no strip, no prediction ({k.get('strip')}, {k.get('predict')})")
    snap(wii, out, "keyboard_mii_name.png")
    if k.get("board") != 2 and not steer_press(wii, check, "P_kyChng_CP", (32, 184), "the phone pad button", "board", 2):
        return
    if not steer_press(wii, check, "W_ChngTag_02", (-235, 65), "the ABC tab", "mode", 2):
        return
    k = next_type(wii, "predict")
    memo = k.get("memo", {})
    check(k.get("preset") == "predict" and k.get("board") == 2 and k.get("mode") == 2,
          f"k goes back to the letters, on the phone pad's ABC ({k.get('preset')}, board {k.get('board')}, "
          f"mode {k.get('mode')})")
    check(memo.get("board") == 2 and memo.get("mode") == 2, f"the memo says so ({memo})")
    snap(wii, out, "keyboard_memo_phone.png")
    if k.get("board") != 2:
        return
    if not steer_press(wii, check, "W_ChngTag_00", (-235, -41), "the Abc tab", "mode", 0):
        return
    steer_press(wii, check, "P_kyChng_QWERTY", (-32, 184), "the QWERTY button", "board", 0, 2)


def suspend(wii, out, check):
    """HBCB s: the keyboard suspended and hidden, as under an app's dialog; a D-pad press moves nothing; s again
    resumes it as it was."""
    before = keyboard(wii)
    k = press(wii, "s", 1.5)
    check(k.get("suspended") == 2, f"s suspends it hidden (suspended {k.get('suspended')})")
    snap(wii, out, "keyboard_suspended.png")
    if k.get("suspended") != 2:
        return
    k = press(wii, "r", 1.0)
    check(k.get("focus", {}).get("name") == before.get("focus", {}).get("name") and k.get("text") == before.get("text"),
          f"a D-pad press moves nothing ({k.get('focus', {}).get('name')}, {k.get('text')!r})")
    k = press(wii, "s", 1.5)
    same = all(k.get(key) == before.get(key) for key in ("text", "board", "page", "mode"))
    check(k.get("suspended") == 0 and same and k.get("focus", {}).get("name") == before.get("focus", {}).get("name"),
          f"s resumes it as it was (suspended {k.get('suspended')}, focus {k.get('focus', {}).get('name')}, "
          f"text {k.get('text')!r}, board {k.get('board')}, page {k.get('page')})")
    snap(wii, out, "keyboard_resumed.png")


# The kinds of the keyboard's feedback (kbdui_feedback_name), each counted in the status's "feedback".
FEEDBACK_KINDS = ["open", "focus", "type", "delete", "refused", "caret", "caret_edge", "shift", "mode", "board",
                  "window_open", "window_close", "page", "scroll", "word", "predict", "dict", "ok", "cancel"]


def feedback_delta(before, after):
    """The kinds whose count changed between two statuses, with the change."""
    a, b = before.get("feedback", {}), after.get("feedback", {})
    return {kind: b.get(kind, 0) - a.get(kind, 0) for kind in FEEDBACK_KINDS if b.get(kind, 0) != a.get(kind, 0)}


def feedback(wii, check):
    """The feedback for sounds and rumble (status "feedback": each kind counted since the test opened;
    "rumble_asks": the pulses it asked for, with the console's rumble setting on; "rumbles": those that started a
    motor; "rumble": the console's setting): the keyboard's opening and "the" typed are counted; then, with "th"
    typed and the focus on a key, A is one TYPE, B one DELETE (the text as it was), and a D-pad move one FOCUS that
    asks for one pulse when the console's rumble is on (kbdui 0.13.0: every focus rumbles) and starts none: HBC
    pulses the controller that moved the focus, and a press from the PC is no controller's."""
    k = keyboard(wii)
    fb, name = k.get("feedback", {}), k.get("focus", {}).get("name", "")
    check(sorted(fb) == sorted(FEEDBACK_KINDS), f"the status counts every kind of feedback ({sorted(fb)})")
    check(fb.get("open", 0) >= 1 and fb.get("type", 0) >= 3 and fb.get("delete", 0) >= 1 and fb.get("focus", 0) >= 3,
          f"the opening, the letters, the delete and the focus moves so far are counted ({fb})")
    check(k.get("rumbles", -1) <= k.get("rumble_asks", -1) <= fb.get("focus", 0),
          f"a pulse only for a focus ({k.get('rumbles')} pulses of {k.get('rumble_asks')} asked)")
    if k.get("text") != "th" or not name.startswith("P_key_"):
        check(False, f"feedback: not on a key with 'th' typed ({name!r}, {k.get('text')!r}): nothing pressed")
        return
    a = press(wii, "a", 1.0, want=name)
    check(feedback_delta(k, a) == {"type": 1}, f"A on {name} is one type ({feedback_delta(k, a)})")
    b = press(wii, "b", 1.0)
    check(feedback_delta(a, b) == {"delete": 1} and b.get("text") == "th",
          f"B is one delete ({feedback_delta(a, b)}, {b.get('text')!r})")
    r = press(wii, "r", 1.0)
    moved = r.get("focus", {}).get("name") != name
    asks = r.get("rumble_asks", 0) - b.get("rumble_asks", 0)
    pulses = r.get("rumbles", 0) - b.get("rumbles", 0)
    check(moved and feedback_delta(b, r) == {"focus": 1}, f"a D-pad move is one focus ({feedback_delta(b, r)})")
    want = 1 if r.get("rumble") else 0
    check(asks == want, f"a D-pad focus asks for {want} pulse with the console's rumble "
                        f"{'on' if want else 'off'} ({asks} asked)")
    check(pulses == 0, f"the PC's press rumbles no controller ({pulses} pulses)")
    if moved:
        send(wii, "l", want=r.get("focus", {}).get("name"))   # back to the key it was on
        time.sleep(1.0)


def menu_controls(wii, out, check):
    """HBCB c: the same field again under the Wii Menu's controls, with "th" typed: - deletes the h, the D-pad
    moves the caret and not the focus, Right at the end of a one-line field types no space, a B press and +
    change nothing; c again goes back to kbdui's controls and the h is typed again."""
    k = press(wii, "c", 2)
    check(k.get("controls") == "menu" and k.get("preset") == "predict" and k.get("text") == "th",
          f"c opens the field again under the Menu's controls ({k.get('controls')!r}, {k.get('preset')!r}, "
          f"{k.get('text')!r})")
    if k.get("controls") != "menu":
        return
    focus = k.get("focus", {}).get("name")
    k = press(wii, "-")
    check(k.get("text") == "t", f"- deletes a letter ({k.get('text')!r})")
    k = press(wii, "l")
    check(k.get("cursor") == 0 and k.get("focus", {}).get("name") == focus,
          f"Left moves the caret, not the focus (cursor {k.get('cursor')}, focus {k.get('focus', {}).get('name')})")
    snap(wii, out, "keyboard_menu_caret.png")
    k = press(wii, "r")
    check(k.get("cursor") == 1, f"Right moves it back (cursor {k.get('cursor')})")
    k = press(wii, "r")
    check(k.get("text") == "t" and k.get("cursor") == 1,
          f"Right at the end of a one-line field types no space ({k.get('text')!r}, cursor {k.get('cursor')})")
    k = press(wii, "b")
    check(k.get("text") == "t", f"B is not backspace ({k.get('text')!r})")
    k = press(wii, "+")
    check(k.get("shift") == 0 and k.get("text") == "t", f"+ is not shift (shift {k.get('shift')})")
    k = press(wii, "c", 2)
    check(k.get("controls") == "kbdui" and k.get("text") == "t",
          f"c goes back to kbdui's controls ({k.get('controls')!r}, {k.get('text')!r})")
    if k.get("controls") == "kbdui":
        check(type_wii(wii, "h"), "steered to h")
        time.sleep(1.5)
        k = keyboard(wii)
        check(k.get("text") == "th", f"the h is typed again ({k.get('text')!r})")


KEYBOARD_DIR = "sd:/wiimenu/keyboard"
LEARNED_SHARED = "learned.txt"   # the learned words of older HBCs, shared by every Wii: this Wii's file starts from it
# The word the last field learns: typed, then OK (kbd learns the word OK ends, two letters or more). The toolbar's OK
# (status units; tests/host/test_kbdui.py checks the steering reaches it).
LEARN_WORD = "hbc"
OK_BUTTON, OK_XY = "P_BT_confirm", (198, 185)


def keyboard_files(wii):
    """The files in the keyboard's folder on the card: {name: bytes} of the learned words' (this Wii's, its .part and
    the shared one), read while nothing writes them (the test writes them only as it closes)."""
    names = {name for _, _, name in hbc.list_dir(wii, KEYBOARD_DIR)[0]}
    return {n: hbc.get_file(wii, f"{KEYBOARD_DIR}/{n}") for n in sorted(names)
            if n == LEARNED_SHARED or (n.startswith("learned-") and n.endswith((".txt", ".txt.part")))}


def learned_uses(blob):
    """kbd_learned's text ("uses last word" a line) as {word, lower case: (uses, last)}."""
    words = {}
    for line in (blob or b"").decode("utf-8", "replace").splitlines():
        parts = line.split(" ", 2)
        if len(parts) == 3 and parts[0].isdigit() and parts[1].isdigit():
            words[parts[2].lower()] = (int(parts[0]), int(parts[1]))
    return words


def learn_and_ok(wii, check):
    """The letters field the test ends on (after the number entry, a Mii's name and k): LEARN_WORD typed, and OK,
    which ends the word, so the keyboard learns it, and closes the keyboard and with it the test. The status before
    OK, or None when the field is not the empty letters on QWERTY or the word did not get typed (1 closes it then)."""
    k = keyboard(wii)
    if (k.get("preset"), k.get("board"), k.get("text")) != ("predict", 0, ""):
        check(False, f"learn: not the empty letters field on QWERTY ({k.get('preset')}, board {k.get('board')}, "
                     f"{k.get('text')!r}): nothing typed")
        return None
    check(type_wii(wii, LEARN_WORD), f"steered to the letters of {LEARN_WORD!r}")
    time.sleep(1.5)
    k = keyboard(wii)
    check(k.get("text") == LEARN_WORD, f"{LEARN_WORD!r} typed ({k.get('text')!r})")
    ok = k.get("text") == LEARN_WORD and steer(wii, OK_BUTTON, OK_XY, None)
    check(ok, "steered to OK")
    if not ok:
        return None
    last = keyboard(wii)
    print_cost(last)
    k = press(wii, "a", 2, want=OK_BUTTON)
    check(k.get("open") is False, f"OK closes the keyboard and the test (open {k.get('open')})")
    return last if k.get("open") is False else None


def files(wii, out, check, last, before):
    """After the test closed: this Wii's memo file holds what the last keyboard left (8 bytes: revision 1, the
    dictionary, prediction, the page, the board, the mode, two zeros). With `before` (the learned files as the test
    had them, LEARN_WORD learned at its close): this Wii's learned file is in place, LEARN_WORD used once more than
    before (in this Wii's file, else in the shared one it starts from) and the last word used, no .part is left,
    and the shared file is as it was."""
    memo_file, learned_file = last.get("memo_file", ""), last.get("learned_file", "")
    check(memo_file.startswith(f"{KEYBOARD_DIR}/memo-") and learned_file.startswith(f"{KEYBOARD_DIR}/learned-"),
          f"the status names this Wii's files ({memo_file!r}, {learned_file!r})")
    if not memo_file:
        return
    blob = hbc.get_file(wii, memo_file)
    (out / "memo.bin").write_bytes(blob)
    print(f"memo file: {blob.hex()}", flush=True)
    check(len(blob) == 8 and blob[0] == 1 and blob[6:] == b"\0\0", f"the memo file is revision 1's 8 bytes ({blob.hex()})")
    if len(blob) == 8:
        check((blob[3], blob[4], blob[5]) == (last.get("page"), 0, 0),
              f"it keeps the page, QWERTY and Abc ({blob[3]}, {blob[4]}, {blob[5]}; page was {last.get('page')})")
    if before is None:
        return
    name = learned_file.rsplit("/", 1)[-1]
    after = keyboard_files(wii)
    print(f"learned files before: {sorted(before)}, after: {sorted(after)}", flush=True)
    check(name in after and f"{name}.part" not in after,
          f"this Wii's learned file is in place, no .part left ({sorted(after)})")
    if name not in after:
        return
    (out / "learned.txt").write_bytes(after[name])
    was = learned_uses(before.get(name, before.get(f"{name}.part", before.get(LEARNED_SHARED))))
    now = learned_uses(after[name])
    uses = now.get(LEARN_WORD, (0, 0))[0]
    want = was.get(LEARN_WORD, (0, 0))[0] + 1
    check(uses == want, f"{LEARN_WORD!r} learned: used {uses} times, {want} wanted ({name})")
    check(LEARN_WORD in now and now[LEARN_WORD][1] == max(last for _, last in now.values()),
          f"and the last word used ({now.get(LEARN_WORD)})")
    check(after.get(LEARNED_SHARED) == before.get(LEARNED_SHARED), "the shared learned.txt is as it was")


# The dictionary dialog (fs_prdicSelWidw_a), opened by the QWERTY board's Eng button: status "modal" is
# KBDUI_PART_DICT while it is open, -1 when nothing modal is. The toggles' centres (status, layout units).
ENG = "W_USEU_prdc_lang"
ENG_XY = (-187, 130)
MODAL_DICT = 7
US_ENGLISH, US_FRENCH = "P_PRDC_US_US", "P_PRDC_US_Fre"
US_FRENCH_XY = (0, 85)
US_ENGLISH_XY = (-180, 85)


def open_dict(wii, check):
    """Steers to Eng and presses A (only with the focus on it): the dialog opens on the toggle in use."""
    ok = steer(wii, ENG, ENG_XY, None)
    check(ok, "steered to the Eng button")
    if not ok:
        return None
    k = press(wii, "a", 1.0, want=ENG)
    check(k.get("modal") == MODAL_DICT, f"Eng opens the dictionary dialog (modal {k.get('modal')})")
    return k if k.get("modal") == MODAL_DICT else None


def pick_dict(wii, check, want, xy, dict_name):
    """In the open dialog: steers to the toggle and presses A on it; the dialog closes on Eng."""
    ok = steer(wii, want, xy, None)
    check(ok, f"steered to {want}")
    if not ok:
        return None
    k = press(wii, "a", 1.0, want=want)
    check(k.get("dictionary") == dict_name and k.get("modal") == -1 and k.get("focus", {}).get("name") == ENG,
          f"{want} picks {dict_name} and closes on Eng ({k.get('dictionary')!r}, modal {k.get('modal')}, "
          f"{k.get('focus', {}).get('name')})")
    return k


def dictionary(wii, out, check):
    """The Eng button's dictionary dialog: opens on English (lit and focused), Français picked closes it with
    FRCA in use (the button reads "Fra"), English picked back, and B closes it with nothing changed."""
    before = keyboard(wii)
    k = open_dict(wii, check)
    if not k:
        return
    check(k.get("focus", {}).get("name") == US_ENGLISH, f"it opens on English ({k.get('focus', {}).get('name')})")
    snap(wii, out, "keyboard_dict.png")
    ok = steer(wii, US_FRENCH, US_FRENCH_XY, None)
    check(ok, "steered to Français")
    if not ok:
        return
    time.sleep(0.5)   # the toggle's Focus-IN to its end
    snap(wii, out, "keyboard_dict_focus.png")
    k = press(wii, "a", 1.0, want=US_FRENCH)
    check(k.get("dictionary") == "FRCA" and k.get("modal") == -1 and k.get("focus", {}).get("name") == ENG,
          f"Français picks FRCA and closes on Eng ({k.get('dictionary')!r}, modal {k.get('modal')}, "
          f"{k.get('focus', {}).get('name')})")
    snap(wii, out, "keyboard_dict_fra.png")   # Eng reads "Fra"
    if not open_dict(wii, check):
        return
    if not pick_dict(wii, check, US_ENGLISH, US_ENGLISH_XY, before.get("dictionary")):
        return
    k = open_dict(wii, check)
    if not k:
        return
    k = press(wii, "b", 1.0)
    check(k.get("modal") == -1 and k.get("dictionary") == before.get("dictionary") and k.get("text") == before.get("text"),
          f"B closes it with nothing changed (modal {k.get('modal')}, {k.get('dictionary')!r}, {k.get('text')!r})")


# Typed after "th" a letter at a time until the strip's words no longer fit its text area: "therm..." has long
# completions (the words of "th" fit at 16:9 on lrwii, 2026-11-28).
STRIP_MORE = "ermostat"


def strip_scroll(wii, out, check):
    """The strip's arrows (the Menu's candidate box). Letters of STRIP_MORE are typed until the candidates do not
    fit the text area (the status's strip shows the right arrow); then the right arrow scrolls a page (15 frames:
    keyboard_strip_scroll.png is taken straight after the press, keyboard_strip_page2.png at rest) and shows the
    left arrow, which scrolls back to the first word; B takes the letters away again."""
    k = keyboard(wii)
    st = k.get("strip")
    check(st is not None, f"the status has the strip ({st})")
    if not st:
        return
    text, typed = k.get("text"), 0
    for ch in STRIP_MORE:
        if st.get("right"):
            break
        if not type_wii(wii, ch):
            check(False, f"steered to {ch!r} for a longer list")
            break
        typed += 1
        time.sleep(1)
        st = keyboard(wii).get("strip", {})
    if st.get("right"):
        scroll_pages(wii, out, check)
    else:
        check(False, f"a list the strip cannot hold shows the right arrow ({st})")
    if typed:
        k = press(wii, "b" * typed, 1.5)
        check(k.get("text") == text, f"B takes the {typed} letters away ({k.get('text')!r})")


def scroll_pages(wii, out, check):
    """The right arrow, pressed, scrolls a page and shows the left arrow, which scrolls back."""
    ok = steer(wii, STRIP_RIGHT, STRIP_RIGHT_XY, None)
    check(ok, "steered to the strip's right arrow")
    if not ok:
        return
    send(wii, "a", want=STRIP_RIGHT)
    snap(wii, out, "keyboard_strip_scroll.png")
    time.sleep(1.5)
    st = keyboard(wii).get("strip", {})
    check(st.get("first", 0) > 0 and st.get("left") == 1 and st.get("scrolling") == 0,
          f"the right arrow scrolls a page and shows the left one (first {st.get('first')}, left {st.get('left')}, "
          f"scrolling {st.get('scrolling')})")
    snap(wii, out, "keyboard_strip_page2.png")
    if not st.get("left"):
        return
    ok = steer(wii, STRIP_LEFT, STRIP_LEFT_XY, None)
    check(ok, "steered to the strip's left arrow")
    if not ok:
        return
    k = press(wii, "a", 1.5, want=STRIP_LEFT)
    st = k.get("strip", {})
    check(st.get("first") == 0 and st.get("left") == 0,
          f"the left arrow scrolls back to the first word (first {st.get('first')}, left {st.get('left')})")


def snap(wii, out, name):
    width, height, data = hbc.screen(wii)
    (out / name).write_bytes(hbc.yuyv_png(width, height, data))
    print(f"{name}: {width}x{height}", flush=True)


def type_wii(wii, text):
    for ch in text:
        x, y = key_xy(ch)
        f = [r for r in ROWS if ch in r[2]]
        name = "P_key_%02d" % ({"qwertyuiop": 11, "asdfghjkl'": 21, "zxcvbnm,./": 31}[f[0][2]] + f[0][2].index(ch))
        if not steer(wii, name, (x, y), None):
            return False
        send(wii, "a", want=name)
        time.sleep(0.6)
    return True


def main():
    wii = os.environ.get("WII_BENCH_IP") or sys.exit("no WII_BENCH_IP: run it through the bench queue")
    out = pathlib.Path(os.environ.get("WII_BENCH_OUT", "."))
    failed = []

    def check(cond, what):
        print(("PASS " if cond else "FAIL ") + what, flush=True)
        if not cond:
            failed.append(what)

    wii_checks.ensure_hbc(wii, str(root / "channel/channelapp/channelapp-channel.dol"))
    time.sleep(3)
    k = press(wii, "k", 3)
    print(f"opened: {k}", flush=True)
    check(k.get("open") is True, "the keyboard test opens")
    check(bool(k.get("dictionary")), f"a dictionary is loaded ({k.get('dictionary')!r})")
    wii_look = k.get("look") == "wii"
    print(f"look: {k.get('look')}, aspect: {k.get('aspect')}", flush=True)
    # The console's TV shape (Wii Settings), which sets the Wii Menu's widescreen rule.
    check(k.get("aspect") in ("4:3", "16:9"), f"the status names the aspect ({k.get('aspect')!r})")
    if wii_look:
        check(k.get("preset") == "predict" and k.get("hint") == "Type here",
              f"it opens a text field with its hint ({k.get('preset')!r}, {k.get('hint')!r})")
        snap(wii, out, "keyboard_hint.png")
        # The memo opens the keyboard where the last run left it: the steps below start from QWERTY.
        if k.get("board") == 2:
            steer_press(wii, check, "P_kyChng_QWERTY", (-32, 184), "the QWERTY button (the memo opened the phone pad)",
                        "board", 0, 2)
        check(type_wii(wii, "the"), "steered to t, h and e")
        time.sleep(1.5)
        k = keyboard(wii)
    else:
        k = press(wii, TYPE_THE, 2)
    print(f"typed: {k}", flush=True)
    if wii_look:
        # Every focus move and key press ran the file's animations to the end.
        check(k.get("anims_done", 0) >= 3, f"the keys' animations ran ({k.get('anims_done')})")
        check(k.get("anims") == 0, f"none is left running ({k.get('anims')})")
    check(k.get("text") == "the", f"the text is 'the' ({k.get('text')!r})")
    check("the" in k.get("candidates", []), f"'the' is a candidate ({k.get('candidates')})")
    if wii_look:
        check(k.get("hint") == "", f"the hint goes with the first letter ({k.get('hint')!r})")
    width, height, data = hbc.screen(wii)
    (out / "keyboard.png").write_bytes(hbc.yuyv_png(width, height, data))
    print(f"keyboard.png: {width}x{height}", flush=True)
    k = press(wii, "b")
    check(k.get("text") == "th", f"B deletes a letter ({k.get('text')!r})")
    check(len(k.get("candidates", [])) > 1 and all(c.startswith("th") for c in k["candidates"]),
          f"completions of 'th' ({k.get('candidates')})")
    if wii_look:
        feedback(wii, check)
        menu_controls(wii, out, check)
        suspend(wii, out, check)
        # The pointed word grows and is drawn after the others, inside only the text area's right edge (lytgx's
        # lg_draw_last and lg_clip): it may spread left over the strip's window; the other words stay in the area.
        ok = steer(wii, STRIP_WORD, STRIP_WORD_XY, None)
        check(ok, "steered to the strip's first word")
        if ok:
            time.sleep(1.5)
            snap(wii, out, "keyboard_strip_word.png")
        strip_scroll(wii, out, check)
    while wii_look:
        done = k.get("anims_done", 0)
        send(wii, "r")   # a focus move starts Focus-OUT and Focus-IN: picture in the middle
        snap(wii, out, "keyboard_anim.png")
        time.sleep(1.5)
        k = keyboard(wii)
        check(k.get("anims_done", 0) > done and k.get("anims") == 0,
              f"a focus move ran its animations ({done} -> {k.get('anims_done')}, {k.get('anims')} running)")
        k = press(wii, "+", 1.5)
        check(k.get("shift") == 1, f"+ is shift ({k.get('shift')})")
        snap(wii, out, "keyboard_shift.png")
        for _ in range(3):
            if k.get("shift") == 0:
                break
            k = press(wii, "+", 1)
        check(k.get("shift") == 0, f"shift goes off again ({k.get('shift')})")
        shift_caps(wii, out, check)
        ok = steer(wii, "W_USEU_Chng_sign", (186, 129), None)
        check(ok, "steered to the Symbols button")
        if not ok:
            break
        k = press(wii, "a", 2, want="W_USEU_Chng_sign")
        check(k.get("board") == 1, f"Symbols opens the symbols board ({k.get('board')})")
        snap(wii, out, "keyboard_symbols.png")
        ok = steer(wii, "P_SGNkey_close", (160, 105), None)
        check(ok, "steered to Close")
        if not ok:
            break
        k = press(wii, "a", 2, want="P_SGNkey_close")
        check(k.get("board") == 0, f"Close goes back to QWERTY ({k.get('board')})")
        ok = steer(wii, "P_kyChng_CP", (32, 184), None)
        check(ok, "steered to the phone pad button")
        if not ok:
            break
        k = press(wii, "a", 2, want="P_kyChng_CP")
        check(k.get("board") == 2, f"the phone pad opens ({k.get('board')})")
        snap(wii, out, "keyboard_phone.png")
        # The tabs' centres are at x -235, y -41, 12, 65, 118 (layout units, y down).
        # The tabs are Abc, abc, ABC, 123 (modes 0..3).
        ok = steer(wii, "W_ChngTag_02", (-235, 65), None)
        check(ok, "steered to the ABC tab")
        if not ok:
            break
        k = press(wii, "a", 1.5, want="W_ChngTag_02")
        check(k.get("mode") == 2, f"the ABC tab is mode 2 ({k.get('mode')})")
        snap(wii, out, "keyboard_phone_tabs.png")
        ok = steer(wii, "W_ChngTag_03", (-235, 118), None)
        check(ok, "steered to the 123 tab")
        if not ok:
            break
        k = press(wii, "a", 1.5, want="W_ChngTag_03")
        check(k.get("mode") == 3, f"the 123 tab is mode 3 ({k.get('mode')})")
        snap(wii, out, "keyboard_phone_123.png")
        ok = steer(wii, "W_ChngTag_00", (-235, -41), None)
        check(ok, "steered to the Abc tab")
        if not ok:
            break
        k = press(wii, "a", 1.5, want="W_ChngTag_00")
        check(k.get("mode") == 0, f"the Abc tab is mode 0 ({k.get('mode')})")
        # A key's Pushed animation (the file's: 20 frames, 1/3 s) turns it lime at its
        # peak, frame 7 (the material's blue 255 -> 128 -> 255): the picture is taken
        # straight after the press. W_CPkey_04 is the middle row's middle key (JKL), the 5 of the number
        # entry (DIGIT_XY[5]); a point left of the keys sent the steering back and forth over the tabs at 16:9.
        ok = steer(wii, "W_CPkey_04", DIGIT_XY[5], None)
        check(ok, "steered to the JKL key")
        if not ok:
            break
        send(wii, "a", want="W_CPkey_04")
        snap(wii, out, "keyboard_phone_pressed.png")
        time.sleep(1.5)
        # Button 2 is the strip's toggle: predict flips and back (the Eng
        # buttons open the dictionary dialog, checked on QWERTY below).
        was = k.get("predict")
        k = press(wii, "2", 2)
        check(k.get("predict") == (0 if was else 1), f"2 flips predict ({was} -> {k.get('predict')})")
        snap(wii, out, "keyboard_phone_predict_off.png" if was else "keyboard_phone_predict_on.png")
        k = press(wii, "2", 2)
        check(k.get("predict") == was, f"and flips it back ({k.get('predict')})")
        # The symbols button (bottom right): board 1, Close returns to the phone pad.
        ok = steer(wii, "W_othersBT_EU", (123, 118), None)
        check(ok, "steered to the phone pad's symbols button")
        if not ok:
            break
        k = press(wii, "a", 2, want="W_othersBT_EU")
        check(k.get("board") == 1, f"the symbols button opens the symbols board ({k.get('board')})")
        snap(wii, out, "keyboard_phone_symbols.png")
        page = k.get("page", 0)   # the page the window was left on (kept across boards, and in the memo)
        # The status reports the open window at 4/3 of the file's size: the next arrow is at x -80, y 126 in
        # the file's units, so (-107, 168) here, on the bottom row left of Close (160, 168).
        ok = steer(wii, "P_SGNkey_next", (-107, 168), None)
        check(ok, "steered to the symbols window's next arrow")
        if not ok:
            break
        k = press(wii, "a", 1.5, want="P_SGNkey_next")
        check(k.get("page") == (page + 1) % 10, f"the arrow shows the next page ({page} -> {k.get('page')})")
        snap(wii, out, "keyboard_symbols_page2.png")
        ok = steer(wii, "P_SGNkey_close", (160, 105), None)
        check(ok, "steered to Close")
        if not ok:
            break
        k = press(wii, "a", 2, want="P_SGNkey_close")
        check(k.get("board") == 2, f"Close goes back to the phone pad ({k.get('board')})")
        # + on the phone pad goes round Abc, abc, ABC (modes 0, 1, 2).
        seen = {k.get("mode")}
        for _ in range(3):
            k = press(wii, "+", 1.2)
            seen.add(k.get("mode"))
        check(seen == {0, 1, 2}, f"+ cycles the phone pad's modes through 0, 1, 2 ({sorted(seen)})")
        for _ in range(3):
            if k.get("mode") == 0:
                break
            k = press(wii, "+", 1)
        ok = steer(wii, "P_kyChng_QWERTY", (-32, 184), None)
        check(ok, "steered to the QWERTY button")
        if not ok:
            break
        k = press(wii, "a", 2, want="P_kyChng_QWERTY")
        check(k.get("board") == 0, f"the QWERTY button goes back to QWERTY ({k.get('board')})")
        dictionary(wii, out, check)
        break
    before = last = None
    if wii_look:
        number_entry(wii, out, check)
        before = keyboard_files(wii)   # the learned files the test read: it writes them only as it closes
        last = learn_and_ok(wii, check)
    if last:
        k = keyboard(wii)
    else:
        # Else 1 goes back (only while the keyboard is open); then nothing more is pressed.
        before, last = None, keyboard(wii)
        k = press(wii, "1", 2)
        check(k.get("open") is False, "1 goes back to the app list")
    if wii_look and k.get("open") is False:
        files(wii, out, check, last, before)
    for f in failed:
        print("FAIL", f)
    if failed:
        raise SystemExit(1)
    print("PASS")


if __name__ == "__main__":
    main()
