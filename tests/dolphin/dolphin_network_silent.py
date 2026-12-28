#!/usr/bin/env python3
"""IOS that goes silent while the network is up: HBC starts itself again once.

Requires a WAD built with HBC_TEST_SILENT_IOS: from 20 s after the network came
up, no accept() returns, in every launch, and while the menu runs no NAND read
does either (a menu that read the NAND froze there on a Wii). Never put that build on a Wii. HBC
stops answering; 30 s later the menu must call that a hang and Dolphin's log
show one fresh IOS and one more launch of the installed channel. The HOME menu is
open meanwhile, which holds that back, and 10 s more once it closes. The new one
answers, goes silent in its turn, and must not restart: not within 10 minutes.
With --address the build has HBC_TEST_SILENT_IOS=2: accept() works, but IOS no
longer answers netjoin's question for the address. The same single restart.
Usage: python3 tests/dolphin/dolphin_network_silent.py [--address] TEST-WAD
"""
import pathlib
import sys
import time

import dolphin_smoke as smoke
from dolphin_meta import PAD_MAP, PAD_SETTINGS, Pad

hbc = smoke.hbc
LAUNCH = "BootstrapPPC: /title/00010001/4f484243/"
IOS_START = "Starting IOS 000000010000003a"  # IOS58


def count(run, text):
    path = run.profile / "Logs/dolphin.log"
    return path.read_text(errors="replace").count(text) if path.exists() else 0


def answers(run):
    try:
        return hbc.version(run.address, timeout=5) == smoke.expected
    except (OSError, hbc.HBCError):
        return False


def main():
    address = sys.argv[1] == "--address"
    image = pathlib.Path(sys.argv[-1]).resolve()
    assert image.suffix == ".wad", "requires an installed channel"
    run = smoke.Dolphin(image, extra=[*smoke.CPU_CACHE, *PAD_SETTINGS],
                        files={"Config/WiimoteNew.ini": PAD_MAP})
    pad = Pad()
    result = 1
    try:
        smoke.wait_version(run, 60)
        up = time.monotonic()
        assert smoke.status(run)["net_hang"] == "reload"
        assert count(run, LAUNCH) == 1, count(run, LAUNCH)
        ios_starts = count(run, IOS_START)

        closed = None
        if not address:
            hbc.send_keys(run.address, "h")
            time.sleep(1.5 * smoke.SLOW)
            assert smoke.status(run)["overlay_ui"], "the HOME menu did not open"
            while answers(run):
                assert time.monotonic() < up + 60 * smoke.SLOW, "accept() never went silent"
                time.sleep(1)
            time.sleep(45)   # past the 30 s and the 10 s
            assert count(run, LAUNCH) == 1, "restarted with the HOME menu open"
            pad.send("press PS")
            closed = time.monotonic()
            pad.done()

        end = time.monotonic() + 120 * smoke.SLOW
        while count(run, LAUNCH) == 1:
            assert run.running(), "Dolphin stopped"
            assert time.monotonic() < end, "IOS went silent and HBC did not start itself again"
            time.sleep(0.5)
        took = time.monotonic() - up
        assert took >= (15 if address else 40), f"restarted after {took:.0f} s: too early"
        assert not closed or time.monotonic() - closed >= 9.5, "restarted as the HOME menu closed"
        assert count(run, IOS_START) == ios_starts + 1, "no fresh IOS before the relaunch"

        smoke.wait_version(run, 60)
        # The new one goes silent too, and is past its 30 s and the idle 10 s.
        time.sleep(90)
        assert count(run, LAUNCH) == 2, "relaunch loop"
        assert answers(run) == address, "the build's accept() is not what the test expects"
        assert not run.faults(), run.faults()[:10]
        print(f"PASS: IOS silent while the network was up: one restart {took:.0f} s after it "
              "came up, and no loop", flush=True)
        result = 0
    except (AssertionError, OSError, hbc.HBCError) as exc:
        print(f"FAIL: {exc!r}", flush=True)
    finally:
        pad.close()
        run.close()
    sys.exit(result)


if __name__ == "__main__":
    main()
