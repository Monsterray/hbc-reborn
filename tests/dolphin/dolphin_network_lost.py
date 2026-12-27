#!/usr/bin/env python3
"""A lost address starts the network again, and an exit that hangs resets the Wii.

Requires an image built with HBC_TEST_LOST_ADDRESS and HBC_TEST_STUCK_LEAVE.
Never put that build on a Wii. The first says after 15 s that the Wii lost its
address: HBC must start the network again by itself and answer. The second never
returns from the way to the System Menu: about 15 s later (LEAVE_RESET_MS) the
watchdog must ask STM for a reset, and not sooner: an ES launch may take 10 s. Dolphin resets for neither STM nor HW_RESETS, so its log only
shows the attempt; the reset itself needs a Wii.
Usage: python3 tests/dolphin/dolphin_network_lost.py TEST-IMAGE
"""
import pathlib
import sys
import time

import dolphin_smoke as smoke

hbc = smoke.hbc
STM_OPEN = "Opening /dev/stm/immediate"


def count(run, text):
    path = run.profile / "Logs/dolphin.log"
    return path.read_text(errors="replace").count(text) if path.exists() else 0


def main():
    image = pathlib.Path(sys.argv[1]).resolve()
    run = smoke.Dolphin(image, extra=smoke.CPU_CACHE)
    result = 1
    try:
        smoke.wait_version(run, 90)
        assert smoke.status(run)["net_starts"] == 1
        end = time.monotonic() + 90 * smoke.SLOW
        starts = 1
        while starts == 1 and time.monotonic() < end:
            time.sleep(1)
            try:
                starts = smoke.status(run)["net_starts"]
            except (OSError, hbc.HBCError):
                pass
        assert starts == 2, f"net_starts {starts}: the lost address was not noticed"
        time.sleep(5)
        assert smoke.status(run)["net_starts"] == 2, "started again more than once"
        print("PASS: a lost address: the network started again, and HBC answers", flush=True)

        for buttons in ("h", "l", "a", "d"):
            hbc.send_keys(run.address, buttons)
            time.sleep(0.7 * smoke.SLOW)
        state = smoke.status(run)["overlay_ui"]
        assert state["menu"] == 4 and state["focus"] == 205, state   # Exit to System Menu (home.c: 200 + item)
        before = count(run, STM_OPEN)
        hbc.send_keys(run.address, "a")
        pressed = time.monotonic()
        while count(run, STM_OPEN) == before:
            assert time.monotonic() - pressed < 60 * smoke.SLOW, "no reset: the Wii would stay on a black screen"
            time.sleep(0.25)
        took = time.monotonic() - pressed
        assert took >= 15, f"reset after {took:.1f} s: too early"
        assert not run.faults(), run.faults()[:10]
        print(f"PASS: an exit that hangs: a reset asked for {took:.0f} s after Exit to System Menu", flush=True)
        result = 0
    except (AssertionError, OSError, hbc.HBCError) as exc:
        print(f"FAIL: {exc!r}", flush=True)
    finally:
        run.close()
    sys.exit(result)


if __name__ == "__main__":
    main()
