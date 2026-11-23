#!/usr/bin/env python3
"""HOME > HBC > Keyboard test on a Wii, as a queue job: this tree's HBC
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
checking the status shows that state.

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


def key_xy(ch):
    for x0, y, chars in ROWS:
        if ch in chars:
            return x0 + STEP * chars.index(ch), y
    raise KeyError(ch)


def keyboard(wii):
    return hbc.status(wii).get("keyboard", {})


class Closed(SystemExit):
    """The keyboard is not open: nothing more is pressed."""


def send(wii, keys, want=None):
    """Buttons to the Wii, only while the keyboard test is open (and, with
    want, its focus is on that pane). Closed, a D-pad or A press would act on
    HBC's app list and launch an app (devwii sat in USB Loader GX for 70
    minutes that way): the test stops with a FAIL instead. "k" opens it."""
    if keys != "k":
        k = keyboard(wii)
        if k.get("open") is not True:
            print(f"FAIL the keyboard is not open, nothing pressed ({keys!r})", flush=True)
            raise Closed(1)
        if want and k.get("focus", {}).get("name") != want:
            print(f"FAIL the focus is on {k.get('focus', {}).get('name')!r}, not {want!r}: nothing pressed", flush=True)
            raise Closed(1)
    hbc.send_buttons(wii, keys)


def press(wii, keys, settle=1.0, want=None):
    send(wii, keys, want)
    time.sleep(settle + 0.05 * len(keys))
    return keyboard(wii)


def steer(wii, want, xy, check, steps=40):
    """D-pad toward xy until the focused button is `want` (its name).

    xy only picks the direction; the loop ends on the name. When a press
    leaves the focus where it was, the next one tries another direction."""
    skip = 0
    trail = []
    visits = {}
    for _ in range(steps):
        f = keyboard(wii).get("focus", {})
        if f.get("name") == want:
            return True
        if "x" not in f:
            time.sleep(0.5)
            continue
        trail.append(f"{f['name']}({f['x']},{f['y']})")
        dx, dy = xy[0] - f["x"], xy[1] - f["y"]
        vert, horiz = "d" if dy > 0 else "u", "r" if dx > 0 else "l"
        dirs = [vert, horiz] if abs(dy) > abs(dx) else [horiz, vert]
        dirs += [d for d in "udlr" if d not in dirs]
        visits[f["name"]] = visits.get(f["name"], 0) + 1
        key = dirs[(skip + visits[f["name"]] - 1) % 4]
        send(wii, key)
        time.sleep(0.5)
        g = keyboard(wii).get("focus", {})
        skip = skip + 1 if g.get("name") == f.get("name") else 0
    print(f"steer to {want} failed, trail: {' '.join(trail)}", flush=True)
    return False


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
    print(f"look: {k.get('look')}", flush=True)
    if wii_look:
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
    width, height, data = hbc.screen(wii)
    (out / "keyboard.png").write_bytes(hbc.yuyv_png(width, height, data))
    print(f"keyboard.png: {width}x{height}", flush=True)
    k = press(wii, "b")
    check(k.get("text") == "th", f"B deletes a letter ({k.get('text')!r})")
    check(len(k.get("candidates", [])) > 1 and all(c.startswith("th") for c in k["candidates"]),
          f"completions of 'th' ({k.get('candidates')})")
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
        ok = steer(wii, "W_ChngTag_01", (-235, 12), None)
        check(ok, "steered to the ABC tab")
        if not ok:
            break
        k = press(wii, "a", 1.5, want="W_ChngTag_01")
        check(k.get("shift") == 2, f"the ABC tab sets upper case ({k.get('shift')})")
        snap(wii, out, "keyboard_phone_tabs.png")
        # The prediction button (bottom left of the phone pad): its state flips and back.
        was = k.get("predict")
        ok = steer(wii, "W_prdcModeBT_EU", (-109, 118), None)
        check(ok, "steered to the phone pad's prediction button")
        if not ok:
            break
        k = press(wii, "a", 2, want="W_prdcModeBT_EU")
        check(k.get("predict") == (0 if was else 1), f"the prediction button flips predict ({was} -> {k.get('predict')})")
        snap(wii, out, "keyboard_phone_predict_off.png" if was else "keyboard_phone_predict_on.png")
        k = press(wii, "a", 2, want="W_prdcModeBT_EU")
        check(k.get("predict") == was, f"and flips it back ({k.get('predict')})")
        # The symbols button (bottom right): board 1, Close returns to the phone pad.
        ok = steer(wii, "W_othersBT_EU", (123, 118), None)
        check(ok, "steered to the phone pad's symbols button")
        if not ok:
            break
        k = press(wii, "a", 2, want="W_othersBT_EU")
        check(k.get("board") == 1, f"the symbols button opens the symbols board ({k.get('board')})")
        snap(wii, out, "keyboard_phone_symbols.png")
        ok = steer(wii, "P_SGNkey_close", (160, 105), None)
        check(ok, "steered to Close")
        if not ok:
            break
        k = press(wii, "a", 2, want="P_SGNkey_close")
        check(k.get("board") == 2, f"Close goes back to the phone pad ({k.get('board')})")
        # + on the phone pad is the case key: it moves round abc, Abc, ABC.
        seen = {k.get("shift")}
        for _ in range(3):
            k = press(wii, "+", 1.2)
            seen.add(k.get("shift"))
        check(seen == {0, 1, 2}, f"+ cycles the phone pad's case through 0, 1, 2 ({sorted(seen)})")
        for _ in range(3):
            if k.get("shift") == 0:
                break
            k = press(wii, "+", 1)
        # QWERTY: the prediction button (bottom left) toggles predict; restore it.
        ok = steer(wii, "P_kyChng_QWERTY", (-32, 184), None)
        check(ok, "steered to the QWERTY button")
        if not ok:
            break
        k = press(wii, "a", 2, want="P_kyChng_QWERTY")
        check(k.get("board") == 0, f"the QWERTY button goes back to QWERTY ({k.get('board')})")
        was = k.get("predict")
        ok = steer(wii, "W_USEU_prdc_lang", (-187, 130), None)
        check(ok, "steered to the QWERTY prediction button")
        if not ok:
            break
        k = press(wii, "a", 2, want="W_USEU_prdc_lang")
        check(k.get("predict") == (0 if was else 1), f"W_USEU_prdc_lang flips predict ({was} -> {k.get('predict')})")
        snap(wii, out, "keyboard_qwerty_predict_off.png" if was else "keyboard_qwerty_predict_on.png")
        k = press(wii, "a", 2, want="W_USEU_prdc_lang")
        check(k.get("predict") == was, f"and flips it back ({k.get('predict')})")
        break
    # Last: 1 goes back (only while the keyboard is open); then nothing more is pressed.
    k = press(wii, "1", 2)
    check(k.get("open") is False, "1 goes back to the app list")
    for f in failed:
        print("FAIL", f)
    if failed:
        raise SystemExit(1)
    print("PASS")


if __name__ == "__main__":
    main()
