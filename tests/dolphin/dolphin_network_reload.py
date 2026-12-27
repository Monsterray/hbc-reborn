#!/usr/bin/env python3
"""A network that never starts: HBC starts itself again once, then only retries.

Requires a WAD built with HBC_TEST_INIT_FAILURE=2, which fails every network
start. Never put that build on a Wii. After two failed starts and 10 s with no
button, Dolphin's log must show one fresh IOS and one more launch of the
installed channel, then none while the slow retries go on for 80 s.
With --no-connection the Wii Menu's settings have no connection in use: the
retries go on and HBC must not start itself again at all.
Usage: python3 tests/dolphin/dolphin_network_reload.py [--no-connection] TEST-WAD
"""
import pathlib
import sys
import time

import dolphin_smoke as smoke

LAUNCH = "BootstrapPPC: /title/00010001/4f484243/"
NET_OPEN = "Opening /dev/net/ip/top"
CONFIG = "Wii/shared2/sys/net/02/config.dat"
# Three connections of 0x91c bytes after 8, none with flag 0x80, and the end.
NO_CONNECTION = bytes(0x1b5c)


def log(run):
    path = run.profile / "Logs/dolphin.log"
    return path.read_text(errors="replace") if path.exists() else ""


def wait_for(run, text, times, seconds):
    seconds *= smoke.SLOW
    end = time.monotonic() + seconds
    while time.monotonic() < end:
        if log(run).count(text) >= times:
            return
        assert run.running(), "Dolphin stopped"
        time.sleep(0.5)
    raise AssertionError(f"{text!r} came {log(run).count(text)} time(s) in {seconds} s, not {times}")


def main():
    no_connection = sys.argv[1] == "--no-connection"
    image = pathlib.Path(sys.argv[-1]).resolve()
    assert image.suffix == ".wad", "requires an installed channel"
    run = smoke.Dolphin(image, extra=smoke.CPU_CACHE,
                        files={CONFIG: NO_CONNECTION} if no_connection else None)
    result = 1
    try:
        wait_for(run, LAUNCH, 1, 60)
        started = time.monotonic()
        if no_connection:
            # Well past the second failure and the 10 s without a button.
            wait_for(run, NET_OPEN, 4, 120)
            time.sleep(30)
            assert log(run).count(LAUNCH) == 1, "HBC started itself again with no connection set up"
            said = f"no restart, {log(run).count(NET_OPEN)} starts tried"
        else:
            wait_for(run, LAUNCH, 2, 120)
            took = time.monotonic() - started
            before = log(run).count(NET_OPEN)
            assert before >= 2, f"restarted after {before} start(s)"
            time.sleep(80)
            text = log(run)
            assert text.count(LAUNCH) == 2, f"{text.count(LAUNCH) - 1} restarts, not one"
            after = text.count(NET_OPEN) - before
            assert after >= 3, f"only {after} start(s) tried after the restart"
            said = f"one restart, {took:.0f} s after the launch, then {after} starts tried and no more restarts"
        assert not run.faults(), run.faults()[:10]
        print(f"PASS: {said}", flush=True)
        result = 0
    except AssertionError as exc:
        print(f"FAIL: {exc}", flush=True)
        for line in [l for l in log(run).splitlines() if "/dev/net" in l or "config.dat" in l][-12:]:
            print("   ", line[:200])
    finally:
        run.close()
    sys.exit(result)


if __name__ == "__main__":
    main()
