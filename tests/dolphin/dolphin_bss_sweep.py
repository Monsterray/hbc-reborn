#!/usr/bin/env python3
"""HBC starts wherever its .bss ends (#73).

What is left of MEM1 after .bss decides where the zlib pool goes and where
malloc starts. When malloc could start in MEM1 and go on in MEM2, some ends of
.bss made it hand out memory past MEM1's end, and HBC died at its start.

This builds the channel with BSS_PAD=N for N from 0 to 8192 in steps of 1024
(N more bytes of .bss, channel/channelapp/Makefile), boots each in Dolphin and
requires: HBC answers with that build's version, Dolphin's log has no
"Oversized range", "Unknown Pointer" or fault, malloc left MEM1 alone
(arena1_free 0), the zlib pool is in MEM1 exactly when it fits there
(zlib_mem), and mem1_unused is what the link map says it must be, so nothing
took memory before zmem_init. The tree is built without the padding at the end.

usage: tests/dolphin/dolphin_bss_sweep.py [N ...]
One Dolphin at a time on this PC (port 4299); this waits for others to end.
"""

import pathlib
import re
import sys

root = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(root / "tests" / "lib"))
import testenv  # noqa: E402,F401  tools/ and every test layer on sys.path
import dolphin_smoke as smoke  # noqa: E402
import run_all  # noqa: E402
hbc = smoke.hbc

APP = root / "channel/channelapp"
WORKSPACE = 64 * 1024   # libogc's kernel heap, which SYS_Init takes first
POOL = 320 * 1024       # zmem.c's ZMEM_SIZE


def build(pad):
    run_all.make(APP, ["channel", f"BSS_PAD={pad}"])
    smoke.expected = re.search(r'"([^"]+)"', smoke.build_tag.read_text())[1]


def arena1():
    """(start, end) of MEM1's arena in the last link: .bss's end, rounded up."""
    text = (APP / "channelapp.map").read_text(errors="replace")
    return tuple(int(re.search(rf"0x([0-9a-f]+)\s+{name} = ", text)[1], 16)
                 for name in ("__Arena1Lo", "__Arena1Hi"))


def boot(lo, hi):
    """None when this build starts as it must, else why not."""
    bad, st = None, {}
    run = smoke.Dolphin(APP / "channelapp-channel.dol")
    try:
        smoke.wait_version(run, 60)
        st = smoke.status(run)
    except (AssertionError, OSError, hbc.HBCError) as exc:
        bad = f"no start: {exc}"
    finally:
        run.stop()
    log = (run.profile / "Logs/dolphin.log").read_text(errors="replace")
    lines = [line for line in log.splitlines()
             if re.search("Oversized range|Unknown Pointer", line)] + run.faults()
    run.close()
    if lines:
        return f"{bad or 'answered'}; {len(lines)} log lines: {lines[0].strip()}"
    if bad:
        return bad
    room = hi - lo - WORKSPACE
    want = {"arena1_free": 0, "zlib_mem": "MEM1" if room >= POOL else "MEM2",
            "mem1_unused": room - POOL if room >= POOL else room}
    got = {key: st.get(key) for key in want}
    return None if got == want else f"answered, but {got}, expected {want}"


def main():
    pads = [int(a) for a in sys.argv[1:]] or range(0, 8193, 1024)
    rows = []
    try:
        for pad in pads:
            build(pad)
            lo, hi = arena1()
            if any(lo == row[1] for row in rows):
                raise SystemExit("BSS_PAD did not move the end of .bss")
            if not run_all.wait_for_no_dolphin(10):
                raise SystemExit("another Dolphin kept running")
            rows.append((pad, lo, hi - lo - WORKSPACE - POOL, boot(lo, hi)))
            print(f"BSS_PAD={pad}: {rows[-1][3] or 'PASS'}", flush=True)
    finally:
        build(0)
    print(f"\n{'N':>5}  {'.bss end':10}  {'spare':>6}  result")
    for pad, lo, spare, why in rows:
        print(f"{pad:5}  {lo:#010x}  {spare:6}  {'FAIL: ' + why if why else 'PASS'}")
    return 1 if any(r[3] for r in rows) else 0


if __name__ == "__main__":
    sys.exit(main())
