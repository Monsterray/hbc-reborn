#!/usr/bin/env python3
"""HOME > HBC > Keyboard test on a Wii, as a queue job: this tree's HBC
(channel DOL) opens the keyboard test (`hbc.py buttons k`), types "the" on
the QWERTY board with the D-pad and A, and checks through HBC's status that
the text is "the" with the Wii's English dictionary loaded and "the" among
the candidates; B deletes the e; 1 goes back. A picture of the screen goes
to the run folder (keyboard.png).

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


def keyboard(wii):
    return hbc.status(wii).get("keyboard", {})


def press(wii, keys, settle=1.0):
    hbc.send_buttons(wii, keys)
    time.sleep(settle + 0.05 * len(keys))
    return keyboard(wii)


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
    k = press(wii, TYPE_THE, 2)
    print(f"typed: {k}", flush=True)
    check(k.get("text") == "the", f"the text is 'the' ({k.get('text')!r})")
    check("the" in k.get("candidates", []), f"'the' is a candidate ({k.get('candidates')})")
    width, height, data = hbc.screen(wii)
    (out / "keyboard.png").write_bytes(hbc.yuyv_png(width, height, data))
    print(f"keyboard.png: {width}x{height}", flush=True)
    k = press(wii, "b")
    check(k.get("text") == "th", f"B deletes a letter ({k.get('text')!r})")
    check(len(k.get("candidates", [])) > 1 and all(c.startswith("th") for c in k["candidates"]),
          f"completions of 'th' ({k.get('candidates')})")
    k = press(wii, "1", 2)
    check(k.get("open") is False, "1 goes back to the app list")
    for f in failed:
        print("FAIL", f)
    if failed:
        raise SystemExit(1)
    print("PASS")


if __name__ == "__main__":
    main()
