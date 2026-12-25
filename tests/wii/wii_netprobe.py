#!/usr/bin/env python3
"""Why a Wii does not join its Wi-Fi (tests/apps/netprobe), as a bench queue job.

Sends tests/apps/netprobe/netprobe.dol (build it first: make -C
tests/apps/netprobe), waits for HBC to come back, and reads the app's timed
log from the SD card. Each round is two network starts after an IOS reload:
the app's, which it logs step by step, and HBC's own afterwards, timed here.

join starts the network once as an app does. With no KIND the rounds take
libogc's own start and sdk/netjoin's by turns, and a table compares them.
--patched DOL adds a third turn: `join libogc` of a netprobe built against a
patched libogc (the Makefile says how), listed as "patched".

watch (the default), info and join make only IOS calls libogc and HBC already make.
scan and apply make new ones: run those with someone at the Wii.

usage: tests/wii/wii_netprobe.py [--rounds N] [watch|info|scan|apply] [SECONDS] [SLOT]
       tests/wii/wii_netprobe.py [--rounds N] join [libogc|netjoin] [SECONDS]
queue: wiibench.py add --wii dev --name netprobe --timeout 1800 --cwd REPO -- \\
           python tests/wii/wii_netprobe.py --rounds 10
"""

import argparse
import os
import pathlib
import re
import statistics
import sys
import tempfile
import time

root = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(root / "tests" / "lib"))
import testenv  # noqa: E402,F401  tools/ and every test layer on sys.path
import hbc  # noqa: E402

DOL = root / "tests" / "apps" / "netprobe" / "netprobe.dol"
KINDS = ["libogc", "netjoin"]
BACK_S = 300        # two starts of 60 s in the app, then HBC's own retries


def results(report):
    """The RESULT lines of a report, without their time."""
    return [l.split("RESULT ", 1)[1] for l in report.splitlines() if "RESULT " in l]


def one_round(wii, dol, args, out):
    """One launch; (its report or None, seconds until HBC answered again)."""
    hbc.send(wii, str(dol), args)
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


def table(rows):
    """What each way of starting did, (kind, ms or None) a round: joins, and their times."""
    lines = ["| Start | Joined | Median | Slowest | Rounds, s |", "| --- | --- | --- | --- | --- |"]
    for kind in KINDS + ["patched"]:
        mine = [ms for k, ms in rows if k == kind]
        got = [ms for ms in mine if ms is not None]
        if mine:
            lines.append(f"| {kind} | {len(got)} of {len(mine)} | "
                         + (f"{statistics.median(got) / 1000:.1f} s | {max(got) / 1000:.1f} s | " if got else "- | - | ")
                         + ", ".join("no" if ms is None else f"{ms / 1000:.1f}" for ms in mine) + " |")
    return "\n".join(lines)


def main():
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--rounds", type=int, default=1)
    ap.add_argument("--patched", type=pathlib.Path, metavar="DOL", help="join: a third arm")
    ap.add_argument("app", nargs="*", help="the app's own arguments")
    opt = ap.parse_args()
    if not DOL.exists():
        sys.exit(f"{DOL} is missing: make -C tests/apps/netprobe")
    if opt.patched and not opt.patched.exists():
        sys.exit(f"{opt.patched} is missing")
    arms = KINDS + (["patched"] if opt.patched else [])
    wii = hbc.wii_address(None)
    print(f"Wii {os.environ.get('WII_BENCH_WII') or wii}: HBC {hbc.version(wii)}", flush=True)
    folder = pathlib.Path(os.environ.get("WII_BENCH_OUT") or tempfile.mkdtemp())
    bad = 0
    rows = []
    try:        # an older run's report must not pass for round 1's
        last = hbc.get_file(wii, "sd:/netprobe/result.txt").decode(errors="replace")
    except (OSError, hbc.HBCError):
        last = None
    for n in range(1, opt.rounds + 1):
        app, dol, arm = opt.app, DOL, None
        if app[:1] == ["join"]:
            if app[1:2] not in ([KINDS[0]], [KINDS[1]]):
                arm = arms[(n - 1) % len(arms)]
                if arm == "patched":
                    dol = opt.patched
                app = ["join", "libogc" if arm == "patched" else arm] + app[1:]
            arm = arm or app[1]
        report, back = one_round(wii, dol, app, folder / f"netprobe_{n:02}.txt")
        if report is None or report == last:
            sys.exit(f"round {n}: no finished report from this round")
        last = report
        found = results(report)
        if app[:1] == ["join"]:
            ms = re.search(r"RESULT join \w+: joined after (\d+) ms", report)
            rows.append((arm, int(ms.group(1)) if ms else None))
            if ms and not all(w in report for w in ("a socket: works", "the address stayed", "stop: 0")):
                found.append("but the network did not work")
        if n == 1 or len(found) != 1 or "joined" not in found[0]:
            print(report, flush=True)
        # One good result is a clean round; info has no result at all.
        ok = all("joined" in r for r in found) and len(found) <= 1
        bad += not ok
        print(f"round {n}{' ' + arm if arm else ''}: {'ok' if ok else 'BAD'}, HBC back after {back:.1f} s; "
              + (" | ".join(found) or "no join in this mode"), flush=True)
    print(f"{opt.rounds - bad} of {opt.rounds} rounds joined at the first start")
    if rows:
        print(table(rows))
    print(f"reports: {folder}")


if __name__ == "__main__":
    main()
