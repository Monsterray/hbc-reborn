#!/usr/bin/env python3
"""Why a Wii does not join its Wi-Fi (tests/apps/netprobe), as a bench queue job.

Sends tests/apps/netprobe/netprobe.dol (build it first: make -C
tests/apps/netprobe), waits for HBC to come back, and reads the app's timed
log from the SD card. Each round is two network starts after an IOS reload:
the app's, which it logs step by step, and HBC's own afterwards, timed here.

watch (the default) and info make only IOS calls libogc and HBC already make.
scan and apply make new ones: run those with someone at the Wii.

usage: tests/wii/wii_netprobe.py [--rounds N] [watch|info|scan|apply] [SECONDS] [SLOT]
queue: wiibench.py add --wii dev --name netprobe --timeout 1800 --cwd REPO -- \\
           python tests/wii/wii_netprobe.py --rounds 10
"""

import argparse
import os
import pathlib
import sys
import tempfile
import time

root = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(root / "tests" / "lib"))
import testenv  # noqa: E402,F401  tools/ and every test layer on sys.path
import hbc  # noqa: E402

DOL = root / "tests" / "apps" / "netprobe" / "netprobe.dol"
BACK_S = 300        # two starts of 60 s in the app, then HBC's own retries


def results(report):
    """The RESULT lines of a report, without their time."""
    return [l.split("RESULT ", 1)[1] for l in report.splitlines() if "RESULT " in l]


def one_round(wii, args, out):
    """One launch; (its report or None, seconds until HBC answered again)."""
    hbc.send(wii, str(DOL), args)
    sent = time.monotonic()
    while time.monotonic() < sent + 15:     # the app takes HBC's place while it runs
        try:
            hbc.version(wii, hbc.POLL_TIMEOUT)
        except (OSError, hbc.HBCError):
            break
        time.sleep(0.3)
    hbc.hbc_wait(wii, BACK_S)
    back = time.monotonic() - sent
    out.write_bytes(hbc.get_file(wii, "sd:/netprobe/result.txt"))
    text = out.read_text(errors="replace")
    return (text if text.rstrip().endswith("done") else None), back


def main():
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--rounds", type=int, default=1)
    ap.add_argument("app", nargs="*", help="the app's own arguments")
    opt = ap.parse_args()
    if not DOL.exists():
        sys.exit(f"{DOL} is missing: make -C tests/apps/netprobe")
    wii = hbc.wii_address(None)
    print(f"Wii {os.environ.get('WII_BENCH_WII') or wii}: HBC {hbc.version(wii)}", flush=True)
    folder = pathlib.Path(os.environ.get("WII_BENCH_OUT") or tempfile.mkdtemp())
    bad = 0
    try:        # an older run's report must not pass for round 1's
        last = hbc.get_file(wii, "sd:/netprobe/result.txt").decode(errors="replace")
    except (OSError, hbc.HBCError):
        last = None
    for n in range(1, opt.rounds + 1):
        report, back = one_round(wii, opt.app, folder / f"netprobe_{n:02}.txt")
        if report is None or report == last:
            sys.exit(f"round {n}: no finished report from this round")
        last = report
        found = results(report)
        if n == 1 or len(found) != 1 or "joined" not in found[0]:
            print(report, flush=True)
        # One good result is a clean round; info has no result at all.
        ok = all("joined" in r for r in found) and len(found) <= 1
        bad += not ok
        print(f"round {n}: {'ok' if ok else 'BAD'}, HBC back after {back:.1f} s; "
              + (" | ".join(found) or "no join in this mode"), flush=True)
    print(f"{opt.rounds - bad} of {opt.rounds} rounds joined at the first start")
    print(f"reports: {folder}")


if __name__ == "__main__":
    main()
