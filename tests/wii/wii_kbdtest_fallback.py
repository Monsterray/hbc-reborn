#!/usr/bin/env python3
"""The keyboard test without the Wii Menu's art, as a queue job: sofkeybd.ash
is renamed on the card (`hbc.py mv`), the keyboard test is opened
(`hbc.py buttons k`), the status must say "look": "widgets", and 1 closes it.
The file is renamed back in a finally block, even when a check fails or the
job is stopped, and the job checks it is back.

queue: wiibench.py add --wii lrwii --name kbd-fallback --cwd REPO --timeout 300 -- <python> tests/wii/wii_kbdtest_fallback.py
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

ASH = "sd:/wiimenu/keyboard/sofkeybd.ash"
SIDE = "sd:/wiimenu/keyboard/sofkeybd.ash.off"


def main():
    wii = os.environ.get("WII_BENCH_IP") or sys.exit("no WII_BENCH_IP: run it through the bench queue")
    failed = []

    def check(cond, what):
        print(("PASS " if cond else "FAIL ") + what, flush=True)
        if not cond:
            failed.append(what)

    wii_checks.ensure_hbc(wii, str(root / "channel/channelapp/channelapp-channel.dol"))
    time.sleep(3)
    hbc.move(wii, ASH, SIDE, False)
    try:
        hbc.send_buttons(wii, "k")
        time.sleep(3)
        k = hbc.status(wii).get("keyboard", {})
        print(f"opened: {k}", flush=True)
        check(k.get("open") is True, "the keyboard test opens without the art")
        check(k.get("look") == "widgets", f"the look is the widgets ({k.get('look')!r})")
        if k.get("open") is True:   # "1" is pressed only while the keyboard is open
            hbc.send_buttons(wii, "1")
        else:
            print("the keyboard is not open: nothing more is pressed", flush=True)
        time.sleep(2)
        k = hbc.status(wii).get("keyboard", {})
        check(k.get("open") is False, "1 closes it")
    finally:
        hbc.move(wii, SIDE, ASH, True)
        print(f"restored {ASH}", flush=True)
        names = [e[2] for e in hbc.list_dir(wii, "sd:/wiimenu/keyboard")[0]]
        check(any(n.endswith("sofkeybd.ash") for n in names) and not any(n.endswith(".off") for n in names),
              f"the art file is back under its name ({names})")
    if failed:
        raise SystemExit(1)
    print("PASS")


if __name__ == "__main__":
    main()
