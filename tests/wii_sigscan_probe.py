#!/usr/bin/env python3
"""Read-only probe of IOS's signature-check sites on the bench Wii.

Runs tests/sigscan_probe (see its main.c): scans MEM2 for the patterns of
channel/channelapp/source/sigscan.c and near variants, writes nothing to
IOS's memory and nothing to the NAND (its one write is the MEM2_PROT
register, put back). The report goes to sd:/sigscan_probe/report.txt and
is copied to $WII_BENCH_OUT/sigscan_report.txt.

queue: python C:/tools/wii-bench/wiibench.py add --wii dev --name "PR16 sigscan probe (read-only)" \
         --cwd C:/projects/hbc-pr16 -- C:/projects/hbc-reborn/.venv/Scripts/python.exe tests/wii_sigscan_probe.py
(--wii dev is a group; the script itself refuses anything but 192.168.8.213.)
"""

import os
import pathlib
import subprocess
import sys
import time

root = pathlib.Path(__file__).resolve().parents[1]
BENCH_WII = "192.168.8.213"
PY = sys.executable
HBC = str(root / "tools" / "hbc.py")
MAIN_CHECKOUT = pathlib.Path("C:/projects/hbc-reborn")
REL = "tests/sigscan_probe/sigscan_probe.dol"


def tool(*args, check=True):
    print("$ hbc.py " + " ".join(args), flush=True)
    return subprocess.run([PY, HBC, *args], check=check)


def answers():
    return subprocess.run([PY, HBC, "--timeout", "3", "version"], capture_output=True).returncode == 0


def main():
    wii = os.environ.get("WII_BENCH_IP")
    if wii != BENCH_WII or not os.environ.get("WII_BENCH_JOB_START"):
        sys.exit(f"refusing: run this as a wii-bench queue job on {BENCH_WII} (WII_BENCH_IP is {wii!r})")
    dol = root / REL
    if not dol.exists():
        sys.exit(f"refusing: {dol} is not built (make -C tests/sigscan_probe)")
    out = pathlib.Path(os.environ.get("WII_BENCH_OUT", "."))
    tool("send", str(dol), check=False)
    deadline = time.monotonic() + 30
    while answers() and time.monotonic() < deadline:
        time.sleep(0.5)
    tool("wait", "300")
    path = out / "sigscan_report.txt"
    tool("get", "sd:/sigscan_probe/report.txt", str(path))
    text = path.read_text(errors="replace")
    print(text)
    return 0 if text.rstrip().endswith("done") else 1


if __name__ == "__main__":
    sys.exit(main())
