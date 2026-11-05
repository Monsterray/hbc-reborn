#!/usr/bin/env python3
"""sdk/wiiupdate's HTTPS on the bench Wii, read-only (tests/wiiupdate_app).

The app brings up the network, seeds the TLS random generator, opens a
session on a MEM2 region, GETs GitHub's latest release of Monsterray/hbc-reborn
and the SHA256SUMS of v1.15.0 through the redirect chain, checks the RTC and
that a host off the allowlist is refused before any connect. No update
signature is checked, nothing is installed, nothing is written to the NAND.
Its report is sd:/wiiupdate_test/result.txt; each step is checked here.

IOS's net_poll(POLLOUT) waits its whole timeout on a real Wii (Dolphin does
not): a TLS step that takes 15-20 s means the 10 ms poll slices stopped
working. Each TLS step must finish within a few seconds.

usage: tests/wii_wiiupdate.py            (a wii-bench queue job on 192.168.8.213)
       tests/wii_wiiupdate.py --dolphin  (in Dolphin, after make -C tests/wiiupdate_app)
queue: wiibench.py add --wii dev --name "PR16 wiiupdate read-only" --cwd REPO -- C:/Python312/python.exe tests/wii_wiiupdate.py
"""

import os
import pathlib
import re
import subprocess
import sys
import time

root = pathlib.Path(__file__).resolve().parents[1]
BENCH_WII = "192.168.8.213"
PY = sys.executable
HBC = str(root / "tools" / "hbc.py")
APP = root / "tests" / "wiiupdate_app" / "wiiupdate_app.dol"
RESULT = "sd:/wiiupdate_test/result.txt"

# Seconds (ms in the report) each step may take. The two TLS GETs include a
# DNS lookup, a connect, a handshake and the transfer.
LIMITS_MS = {1: 15000, 3: 8000, 4: 6000, 5: 8000, 7: 200}


def check_report(text):
    """True when every step passed in time and the report ended in done."""
    ok = True
    steps = {}
    for m in re.finditer(r"^RESULT (\d+) (.+?) (PASS|FAIL) ms=(\d+)", text, re.M):
        n, name, verdict, ms = int(m[1]), m[2], m[3], int(m[4])
        steps[n] = verdict
        limit = LIMITS_MS.get(n)
        slow = limit is not None and ms > limit
        print(f"step {n} {name}: {verdict} {ms} ms" + (f" TOO SLOW (limit {limit})" if slow else ""))
        ok = ok and verdict == "PASS" and not slow
    for n in (1, 2, 3, 4, 5, 6, 7, 8):
        if n not in steps:
            print(f"step {n}: missing from the report")
            ok = False
    if not text.rstrip().endswith("done"):
        print("report does not end in done")
        ok = False
    mem = re.findall(r"^MEM (\w+): .*malloc in use (\d+)", text, re.M)
    if len(mem) == 2 and int(mem[1][1]) > int(mem[0][1]) + 32768:
        print(f"malloc in use grew from {mem[0][1]} to {mem[1][1]}: a leak?")
        ok = False
    return ok


def tool(*args, check=True):
    print("$ hbc.py " + " ".join(args), flush=True)
    return subprocess.run([PY, HBC, *args], check=check)


def answers():
    return subprocess.run([PY, HBC, "--timeout", "3", "version"], capture_output=True).returncode == 0


def on_wii():
    wii = os.environ.get("WII_BENCH_IP")
    if wii != BENCH_WII or not os.environ.get("WII_BENCH_JOB_START"):
        sys.exit(f"refusing: run this as a wii-bench queue job on {BENCH_WII} (WII_BENCH_IP is {wii!r})")
    out = pathlib.Path(os.environ.get("WII_BENCH_OUT", "."))
    tool("send", str(APP), check=False)
    deadline = time.monotonic() + 30
    while answers() and time.monotonic() < deadline:
        time.sleep(0.5)
    tool("wait", "300")
    path = out / "result.txt"
    tool("get", RESULT, str(path))
    return path.read_text(errors="replace")


def in_dolphin():
    sys.path.insert(0, str(root / "tests"))
    import dolphin_smoke

    run = dolphin_smoke.Dolphin(APP, sd=True, net=False)
    result = run.profile / "Load" / "WiiSDSync" / "wiiupdate_test" / "result.txt"
    time.sleep(60)
    # A normal close, so Dolphin copies its SD card back to the folder.
    subprocess.run(["taskkill", "/PID", str(run.proc.pid)], capture_output=True)
    try:
        run.proc.wait(timeout=20)
    except subprocess.TimeoutExpired:
        run.stop()
    text = result.read_text(errors="replace") if result.exists() else ""
    for line in run.faults():
        print("fault: " + line[:160])
    run.close()
    return text


def main():
    if not APP.exists():
        sys.exit(f"{APP} is missing: make -C tests/wiiupdate_app")
    text = in_dolphin() if "--dolphin" in sys.argv else on_wii()
    print("-- result.txt --\n" + (text or "(none)"), flush=True)
    ok = bool(text) and check_report(text)
    print("PASS" if ok else "FAIL")
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())
