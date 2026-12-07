#!/usr/bin/env python3
"""HOME > HBC > Keyboard playground on a Wii, as a queue job (lrwii: it writes nothing but the keyboard's own memo
and learned files, as the keyboard test does): this tree's HBC (channel DOL) opens the playground (`hbc.py buttons
y`) and checks its status ("kbdplay"): the Names tab on its first page, sixteen fields with their samples, the
secret ones (the PIN, the wireless key, the secret answer) empty, no keyboard open (playground.png). Then, through
the status alone (each press only with the playground open, the keyboard open or closed as the step needs, and A only
with the focus on the box, tab or key meant):

- the Wii name (a text field in the big box): A opens its keyboard on its sample "Wii" with no hint shown
  (playground_keyboard.png); B deletes the last letter, "z" typed on QWERTY, and the toolbar's OK keeps "Wiz";
- the Mii name: B deletes a letter and the toolbar's Cancel keeps "Mii";
- the Numbers tab (Down to the tabs, Right twice, A): the Wii Number's keyboard on the digits board, B and a 7 make
  "1234567890123457", OK keeps it; the IP address's: B three times, the dot key and a 5 make "192.168.1.5", OK;
- the PIN: its keyboard opens empty with its hint, four digits typed and only their count in the status
  (playground_pin.png, masked); OK, and the box shows "****" with the digits nowhere in the status
  (playground_numbers.png). Every status taken while a secret field's keyboard is open (each step of the steering
  too) has no text and no focus character: the key the focus is on, which the steering needs, is there only because
  this PC alone drives the keyboard (kbdplay_fields.h, kp_focus_show);
- B goes back to the app list.

The pictures come from HBC's own screen grab (`hbc.py screen`), in the run folder."""

import json
import os
import pathlib
import sys
import time

root = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(root / "tests" / "lib"))
import testenv  # noqa: E402,F401  tools/ and every test layer on sys.path
import wii_checks  # noqa: E402
import hbc  # noqa: E402
from wii_kbdtest import DIGIT_PANE, DIGIT_XY, OK_BUTTON, OK_XY, ROWS, key_xy, steer_key  # noqa: E402

CANCEL_BUTTON, CANCEL_XY = "P_BT_cancel", (-195, 185)   # the toolbar's Quit (tests/host/test_kbdui.py's QUIT_XY)
DOT_KEY, DOT_XY = "W_CPkey_11", (123, 118)              # the number pad's '.', right of the 0
PIN = "1357"
STEER_STEPS = 40
SECRET = {"statuses": 0, "leaks": []}   # every status with a secret field's keyboard open, and what any of them leaked


class Stop(SystemExit):
    """The playground is not where the step needs it: nothing more is pressed."""


def play(wii):
    """HBCS's "kbdplay". One retry after a transient network error; a second failure raises."""
    try:
        p = hbc.status(wii).get("kbdplay", {})
    except (OSError, hbc.HBCError) as exc:
        print(f"status failed ({exc!r}), retrying once", flush=True)
        time.sleep(2)
        p = hbc.status(wii).get("kbdplay", {})
    secret_check(p)
    return p


def secret_check(p):
    """A secret field's open keyboard: no text and no focus character in the status (counted, leaks kept)."""
    k = p.get("keyboard", {})
    if k.get("open") is not True or k.get("secret") is not True:
        return
    SECRET["statuses"] += 1
    f = k.get("focus", {})
    if k.get("text") or "ch" in f:
        SECRET["leaks"].append(f"{k.get('field')}: text {k.get('text')!r}, focus {f}")


def settled(wii):
    """HBCS's "kbdplay" once an open keyboard is past "appearing": while it appears (500 ms) it takes no input and
    its panes, the focus's place with them, are still sliding up, so one still appearing is waited for once."""
    p = play(wii)
    k = p.get("keyboard", {})
    if k.get("open") is True and k.get("state") == "appearing":
        time.sleep(0.6)
        p = play(wii)
    return p


def send(wii, keys, keyboard, focus=None):
    """Buttons, only while the playground is open with its keyboard open (keyboard True) or closed (False), and with
    want, its focus on that box or tab (keyboard closed) or key (open). Else the test stops: a press on the app list
    would launch an app. A key for the keyboard goes only while it is "visible": it takes no input while it appears
    or disappears (500 ms each), so one still appearing is waited for once (settled)."""
    p = settled(wii) if keyboard else play(wii)
    k = p.get("keyboard", {})
    if keyboard and k.get("open") is True and k.get("state") != "visible":
        print(f"FAIL the keyboard is {k.get('state')!r}, not visible: nothing pressed ({keys!r})", flush=True)
        raise Stop(1)
    if p.get("open") is not True or k.get("open") is not keyboard:
        print(f"FAIL the playground is {'open' if p.get('open') else 'closed'}, its keyboard "
              f"{'open' if k.get('open') else 'closed'}: nothing pressed ({keys!r})", flush=True)
        raise Stop(1)
    at = (k.get("focus", {}) if keyboard else p.get("focus", {})).get("name")
    if focus is not None and at != focus:
        print(f"FAIL the focus is on {at!r}, not {focus!r}: nothing pressed ({keys!r})", flush=True)
        raise Stop(1)
    hbc.send_buttons(wii, keys)


def press(wii, keys, keyboard, focus=None, settle=1.2):
    send(wii, keys, keyboard, focus)
    time.sleep(settle + 0.05 * len(keys))
    return play(wii)


def field(p, title):
    return next((f for f in p.get("fields", []) if f.get("title") == title), {})


def steer(wii, want, xy):
    """D-pad toward xy until the open keyboard's focus is `want` (wii_kbdtest's steering), its place read only once
    the keyboard has appeared (settled)."""
    trail, visits = [], {}
    for _ in range(STEER_STEPS):
        f = settled(wii).get("keyboard", {}).get("focus", {})
        if f.get("name") == want:
            return True
        if "x" not in f:
            time.sleep(0.5)
            continue
        trail.append(f"{f['name']}({f['x']},{f['y']})")
        visits[f["name"]] = visits.get(f["name"], 0) + 1
        send(wii, steer_key(f, xy, visits[f["name"]]), True)
        time.sleep(0.5)
    print(f"steer to {want} failed, trail: {' '.join(trail)}", flush=True)
    return False


def tap(wii, name, xy):
    """Steers to the key or button `name` and presses A on it (only with the focus there)."""
    if not steer(wii, name, xy):
        return False
    send(wii, "a", True, name)
    time.sleep(0.8)
    return True


def letter(ch):
    row = next(r for r in ROWS if ch in r[2])
    return "P_key_%02d" % ({"qwertyuiop": 11, "asdfghjkl'": 21, "zxcvbnm,./": 31}[row[2]] + row[2].index(ch)), key_xy(ch)


def to_box(wii, title):
    """Down along the list (the keyboard closed) until the focus is on `title`'s box."""
    for _ in range(10):
        p = play(wii)
        if p.get("focus", {}).get("name") == title:
            return True
        send(wii, "d", False)
        time.sleep(0.5)
    return False


def open_box(wii, check, title):
    """A on `title`'s box (with the focus there): its keyboard."""
    if not to_box(wii, title):
        check(False, f"the focus comes to {title}")
        return {}
    p = press(wii, "a", False, title, 2)
    k = p.get("keyboard", {})
    check(k.get("open") is True and k.get("field") == title, f"A opens {title}'s keyboard ({k.get('field')!r})")
    return k


def close(wii, check, title, button, xy, want):
    """OK or Cancel on the toolbar; then the box shows `want`."""
    ok = steer(wii, button, xy)
    check(ok, f"steered to {button}")
    if not ok:
        raise Stop(1)
    p = press(wii, "a", True, button, 2)
    f = field(p, title)
    check(p.get("keyboard", {}).get("open") is False, f"{button} closes {title}'s keyboard")
    check(f.get("shown") == want, f"{title}'s box shows {want!r} ({f.get('shown')!r})")
    return p


def back(wii):
    """After a stop, back to the app list by the two presses that change nothing: 1 on an open keyboard (its
    Cancel), then B on the list. Each only when the status shows that screen; then nothing more."""
    for _ in range(2):
        p = play(wii)
        if p.get("open") is not True:
            return
        hbc.send_buttons(wii, "1" if p.get("keyboard", {}).get("open") is True else "b")
        time.sleep(2)


def snap(wii, out, name):
    width, height, data = hbc.screen(wii)
    (out / name).write_bytes(hbc.yuyv_png(width, height, data))
    print(f"{name}: {width}x{height}", flush=True)


def names(wii, out, check):
    k = open_box(wii, check, "Wii name")
    check((k.get("preset"), k.get("type"), k.get("text"), k.get("hint")) == ("big", "normal", "Wii", ""),
          f"a text keyboard in the big box on 'Wii', no hint ({k.get('preset')}, {k.get('type')}, "
          f"{k.get('text')!r}, {k.get('hint')!r})")
    snap(wii, out, "playground_keyboard.png")
    k = press(wii, "b", True).get("keyboard", {})
    check(k.get("text") == "Wi", f"B deletes a letter ({k.get('text')!r})")
    check(tap(wii, *letter("z")), "steered to z")
    k = play(wii).get("keyboard", {})
    check(k.get("text", "").lower() == "wiz", f"z typed ({k.get('text')!r})")
    close(wii, check, "Wii name", OK_BUTTON, OK_XY, k.get("text"))

    k = open_box(wii, check, "Mii name")
    check(k.get("text") == "Mii" and k.get("preset") == "mii_name", f"the Mii name ({k.get('text')!r})")
    k = press(wii, "b", True).get("keyboard", {})
    check(k.get("text") == "Mi", f"B deletes a letter ({k.get('text')!r})")
    close(wii, check, "Mii name", CANCEL_BUTTON, CANCEL_XY, "Mii")


def numbers_tab(wii, check):
    """Down to the tabs, Right to Numbers, A; then Down to its first box."""
    for _ in range(6):
        if play(wii).get("focus", {}).get("on") == "tab":
            break
        send(wii, "d", False)
        time.sleep(0.5)
    for _ in range(3):
        f = play(wii).get("focus", {})
        if f.get("on") == "tab" and f.get("name") == "Numbers":
            break
        send(wii, "r", False)
        time.sleep(0.5)
    p = press(wii, "a", False, "Numbers")
    check(p.get("tab") == "Numbers" and p.get("pages") == 1, f"the Numbers tab ({p.get('tab')}, {p.get('pages')} pages)")
    send(wii, "d", False, "Numbers")
    time.sleep(0.5)


def numbers(wii, out, check):
    k = open_box(wii, check, "Wii Number")
    check((k.get("type"), k.get("board"), k.get("text")) == ("numeric", 3, "1234567890123456"),
          f"the number pad on its sample ({k.get('type')}, board {k.get('board')}, {k.get('text')!r})")
    snap(wii, out, "playground_wii_number.png")
    press(wii, "b", True)
    check(tap(wii, DIGIT_PANE[7], DIGIT_XY[7]), "steered to 7")
    close(wii, check, "Wii Number", OK_BUTTON, OK_XY, "1234567890123457")

    k = open_box(wii, check, "IP address")
    check(k.get("text") == "192.168.1.10" and k.get("preset") == "numeric_dot_big", f"the IP address ({k.get('text')!r})")
    k = press(wii, "bbb", True).get("keyboard", {})
    check(k.get("text") == "192.168.1", f"B three times ({k.get('text')!r})")
    check(tap(wii, DOT_KEY, DOT_XY), "steered to the dot key")
    check(tap(wii, DIGIT_PANE[5], DIGIT_XY[5]), "steered to 5")
    close(wii, check, "IP address", OK_BUTTON, OK_XY, "192.168.1.5")

    k = open_box(wii, check, "PIN")
    check((k.get("type"), k.get("secret"), k.get("length"), k.get("text"), k.get("hint")) ==
          ("pin", True, 0, "", "Enter your PIN."),
          f"the PIN opens empty with its hint ({k.get('type')}, {k.get('length')}, {k.get('hint')!r})")
    seen = SECRET["statuses"]
    for d in PIN:
        check(tap(wii, DIGIT_PANE[int(d)], DIGIT_XY[int(d)]), f"steered to {d}")
    check(SECRET["statuses"] - seen >= 2 * len(PIN) and not SECRET["leaks"],
          f"no status while typing the PIN ({SECRET['statuses'] - seen}) has a focus character or text "
          f"({SECRET['leaks'][:3]})")
    p = play(wii)
    k = p.get("keyboard", {})
    check(k.get("length") == 4 and k.get("text") == "", f"4 digits, only their count in the status ({k})")
    check(PIN not in json.dumps(p), "the PIN's digits are nowhere in the status")
    snap(wii, out, "playground_pin.png")
    p = close(wii, check, "PIN", OK_BUTTON, OK_XY, "****")
    check(field(p, "PIN").get("length") == 4, f"the PIN holds 4 ({field(p, 'PIN').get('length')})")
    check(PIN not in json.dumps(p), "the PIN's digits are still nowhere in the status")
    snap(wii, out, "playground_numbers.png")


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
    p = play(wii)
    if p.get("open") is not False:
        sys.exit(f"FAIL HBC answers no closed playground ({p}): is this HBC on its app list?")
    hbc.send_buttons(wii, "y")
    time.sleep(3)
    p = play(wii)
    print(f"opened: tab {p.get('tab')}, page {p.get('page')} of {p.get('pages')}, focus {p.get('focus')}", flush=True)
    check(p.get("open") is True, "HBCB y opens the playground")
    if p.get("open") is not True:
        raise SystemExit(1)   # no art on the card: HBC shows a message that closes by itself
    check((p.get("tab"), p.get("page"), len(p.get("fields", []))) == ("Names", 0, 16),
          f"the Names tab's first page, 16 fields ({p.get('tab')}, {p.get('page')}, {len(p.get('fields', []))})")
    check(p.get("focus") == {"on": "box", "name": "Wii name"}, f"the focus on the first box ({p.get('focus')})")
    check(p.get("keyboard", {}).get("open") is False, "no keyboard open")
    shown = {f.get("title"): f.get("shown") for f in p.get("fields", [])}
    check(shown.get("Wii name") == "Wii" and shown.get("IP address") == "192.168.1.10", f"the samples ({shown})")
    check(all(f.get("shown") == "" and f.get("length") == 0 for f in p.get("fields", []) if f.get("secret")),
          "the secret fields start empty")
    snap(wii, out, "playground.png")
    try:
        names(wii, out, check)
        numbers_tab(wii, check)
        numbers(wii, out, check)
        p = press(wii, "b", False, settle=2)
        check(p.get("open") is False, "B goes back to the app list")
    except Stop:
        failed.append("stopped")
    back(wii)   # left open by a failed step: HBC goes back to its app list
    check(not SECRET["leaks"], f"no status of a secret field's keyboard leaked ({len(SECRET['leaks'])} did)")
    for f in failed:
        print("FAIL", f)
    if failed:
        raise SystemExit(1)
    print("PASS")


if __name__ == "__main__":
    main()
