#!/usr/bin/env python3
"""Read-only probe of IOS's signature-check sites on the bench Wii.

Runs tests/apps/sigscan_probe (see its main.c): scans MEM2 for the patterns of
channel/channelapp/source/sigscan.c and near variants, writes nothing to
IOS's memory and nothing to the NAND (its one write is the MEM2_PROT
register, put back). The report goes to sd:/sigscan_probe/report.txt and
is copied to $WII_BENCH_OUT/sigscan_report.txt. The script then prints the
line for sigscan.c's table of checked IOS builds (sigscan_sites[]): the IOS
version and revision, and each exact site above IOS's heap start with the 16
bytes before it and the 16 from it, as the cached scan read them. Add it
only after checking, on that IOS, that the update install test passes.

queue: wiibench.py add --wii dev --name "sigscan probe (read-only)" --cwd REPO -- <venv python> tests/wii/wii_sigscan_probe.py
Build the probe first: make -C tests/apps/sigscan_probe
(The script itself refuses anything but 192.168.8.213.)
"""

import os
import pathlib
import re
import subprocess
import sys
import time

root = pathlib.Path(__file__).resolve().parents[2]
BENCH_WII = "192.168.8.213"
PY = sys.executable
HBC = str(root / "tools" / "hbc.py")
REL = "tests/apps/sigscan_probe/sigscan_probe.dol"


def table_lines(report):
    """sigscan.c table entries for the IOS the report was made on: one per
    exact site above the heap start in scan C (cached, MEM2_PROT open)."""
    m = re.search(r"IOS (\d+) v(\d+)", report)
    if not m or "SCAN C" not in report:
        return []
    ios, rev = int(m[1]), int(m[2])
    scan_c = report.split("SCAN C", 1)[1]
    out = []
    for hit in re.finditer(r"hit 20 xx 4B 0B at 0x([0-9a-f]{8}) \(above heap start\): .*EXACT\n"
                           r"\s+-32: [0-9a-f ]+\n\s+-16: ([0-9a-f ]+)\n\s+\+0: ([0-9a-f ]+)\n", scan_c):
        around = (hit[2] + " " + hit[3]).split()
        if len(around) != 32:
            continue
        rows = [", ".join("0x" + b for b in around[i:i + 16]) for i in (0, 16)]
        out.append("\t{ %d, %d, 0x%sul, {\n\t\t%s,\n\t\t%s } }," % (ios, rev, hit[1].upper(), rows[0], rows[1]))
    return out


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
        sys.exit(f"refusing: {dol} is not built (make -C tests/apps/sigscan_probe)")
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
    lines = table_lines(text)
    print("-- sigscan.c table lines for this IOS (sigscan_sites[]) --")
    print("\n".join(lines) if lines else "(no exact site above the heap start)")
    return 0 if text.rstrip().endswith("done") else 1


if __name__ == "__main__":
    sys.exit(main())
