#!/usr/bin/env python3
"""tests/apps/netprobe in Dolphin: every mode runs to its end without a fault, the joins with the CPU cache emulated.

Dolphin's network is the PC's, always up and "wired", and it answers the scan
with one made-up network: this proves the app's calls and buffers, not how a
Wii joins (that is tests/wii/wii_netprobe.py). The made-up network shows as
channel 0: Dolphin's BSSInfo leaves out the 4-byte rate set, so its channel is
not where IOS puts it.

The join modes run with Dolphin's AccurateCPUCache, off by default: without it
a buffer handed to IOS may share a cache line with other data and still work
(sdk/netjoin 1.0.0 before 278b2d7 hung on a Wii that way, and passed here).

usage: tests/dolphin/dolphin_netprobe.py [--wait SECONDS] [watch|info|scan|apply|"join libogc"|"join netjoin" ...]
(after make -C tests/apps/netprobe). A mode gets 40 s; a busy PC needs more."""

import pathlib
import subprocess
import sys
import time

root = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(root / "tests" / "lib"))
import testenv  # noqa: E402,F401  tools/ and every test layer on sys.path
import dolphin_smoke  # noqa: E402

APP = root / "tests" / "apps" / "netprobe" / "netprobe.dol"
WANT = {
    "watch": ["RESULT start 1: joined", "second handle: the same"],
    "info": ["running:", "saved:"],
    "scan": ["scan: 1 networks", "dolphin-emu", "unlock the Wi-Fi driver: 0, 0",
             "RESULT after the scan: joined"],
    "join libogc": ["RESULT join libogc: joined", "a socket: works", "the address stayed", "stop: 0"],
    "join netjoin": ["RESULT join netjoin: joined", "a socket: works", "the address stayed",
                     "netjoin_lost: no, asked 1 times", "stop: 0"],
    "apply": ["set running settings: 0", "RESULT applied settings: joined"],
}


def check(mode, wait):
    files = {"Load/WiiSDSync/netprobe/args.txt": mode + "\n"}
    run = dolphin_smoke.Dolphin(APP, sd=True, net=False, files=files,
                                extra=dolphin_smoke.CPU_CACHE if mode.startswith("join") else ())
    result = run.profile / "Load" / "WiiSDSync" / "netprobe" / "result.txt"
    time.sleep(wait)
    # A normal close, so Dolphin copies its SD card back to the folder.
    subprocess.run(["taskkill", "/PID", str(run.proc.pid)], capture_output=True)
    try:
        run.proc.wait(timeout=20)
    except subprocess.TimeoutExpired:
        run.stop()
    text = result.read_text(errors="replace") if result.exists() else ""
    print(f"-- {mode} --\n" + (text or "(no report)"))
    missing = [w for w in WANT[mode] + ["done"] if w not in text]
    faults = run.faults()
    for line in missing:
        print("missing: " + line)
    for line in faults:
        print("fault: " + line[:160])
    run.close()
    return not missing and not faults


def main():
    if not APP.exists():
        sys.exit(f"{APP} is missing: make -C tests/apps/netprobe")
    args, wait = sys.argv[1:], 40
    if args[:1] == ["--wait"]:
        wait, args = int(args[1]), args[2:]
    bad = [m for m in args or list(WANT) if not check(m, wait)]
    print("FAIL: " + ", ".join(bad) if bad else "PASS")
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main())
