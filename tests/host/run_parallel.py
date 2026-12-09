#!/usr/bin/env python3
"""Run every tests/host/test_*.py at once, one process per file: the same tests
as `python -m unittest discover -s tests/host`, in about the time of the
slowest file (about 35 s against 2 minutes one after another). Each file
already works alone (its own temporary folders and ports). The files that
took longest last time start first (tests/host/.build/durations.json, new
files before them); a file still running after --timeout seconds is stopped
and counts as failed. Prints one line per file, slowest first, then the
output of any that failed and each line the host build helper printed
(tests/lib/hostcc.py: say, a build without AddressSanitizer); exits 1 if any
failed.

usage: python tests/host/run_parallel.py [-j JOBS] [--timeout S] [NAME ...]
  NAME  only the files whose name contains it (e.g. mii, usbguard)
"""

import argparse
import concurrent.futures
import json
import os
import pathlib
import signal
import subprocess
import sys
import time

here = pathlib.Path(__file__).resolve().parent
sys.path.insert(0, str(here.parent / "lib"))
import hostcc  # noqa: E402

DURATIONS = here / ".build" / "durations.json"


def kill_tree(p):
    """Stop the test process and every program it started."""
    if os.name == "nt":
        subprocess.run(["taskkill", "/T", "/F", "/PID", str(p.pid)], capture_output=True)
    else:
        try:
            os.killpg(p.pid, signal.SIGKILL)
        except OSError:
            pass


def run(path, timeout):
    t = time.monotonic()
    p = subprocess.Popen([sys.executable, "-m", "unittest", str(path)], cwd=here.parents[1],
                         stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True, errors="replace",
                         start_new_session=os.name != "nt")
    try:
        out, err = p.communicate(timeout=timeout)
        rc = p.returncode
    except subprocess.TimeoutExpired:
        kill_tree(p)
        try:
            out, err = p.communicate(timeout=10)
        except subprocess.TimeoutExpired:
            p.kill()
            out, err = "", ""
        rc, err = "timeout", (err or "") + f"\ntimed out after {timeout} s"
    return path.name, time.monotonic() - t, rc, (out or "") + (err or "")


def main():
    parser = argparse.ArgumentParser(description=__doc__.split("\n\n")[0],
                                     formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("-j", "--jobs", type=int, default=max(1, (os.cpu_count() or 3) * 2 // 3))
    parser.add_argument("--timeout", type=float, default=300, help="seconds per file (default 300)")
    parser.add_argument("names", nargs="*")
    opts = parser.parse_args()
    try:
        last = json.loads(DURATIONS.read_text())
    except (OSError, ValueError):
        last = {}
    files = [f for f in sorted(here.glob("test_*.py"))
             if not opts.names or any(n in f.name for n in opts.names)]
    files.sort(key=lambda f: -last.get(f.name, float("inf")))
    hostcc.prune()
    start = time.monotonic()
    with concurrent.futures.ThreadPoolExecutor(opts.jobs) as pool:
        results = list(pool.map(lambda f: run(f, opts.timeout), files))
    failed = [r for r in results if r[2]]
    for name, secs, rc, out in sorted(results, key=lambda r: -r[1]):
        tail = (out.strip().splitlines() or ["?"])[-1]
        print(f"{secs:6.1f} s  {'FAIL' if rc else 'ok  '}  {name}  {tail}")
    for name, secs, rc, out in failed:
        print(f"\n===== {name} =====\n{out}")
    notes = sorted({line for _, _, _, out in results for line in out.splitlines() if line.startswith("hostcc:")})
    if notes:
        print("\n" + "\n".join(notes))
    print(f"\n{len(files)} files, {len(failed)} failed, {time.monotonic() - start:.1f} s")
    try:
        last.update({name: round(secs, 1) for name, secs, rc, out in results})
        DURATIONS.parent.mkdir(parents=True, exist_ok=True)
        DURATIONS.write_text(json.dumps(last, indent=1, sort_keys=True) + "\n")
    except OSError:
        pass
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
