#!/usr/bin/env python3
"""Run tests/apps/nandget on a Wii through HBC, fetch the copy and check it.

usage: nandget_job.py [--unlock] [--depth N | --all] [--list] [--sd SD-DIR] NAND-PATH OUT-DIR

Runs as a bench queue job (it needs WII_BENCH_IP):
  wiibench.py add --wii devwii --name nandget --cwd REPO --timeout 3600 -- \\
      <python> tests/apps/nandget/nandget_job.py --unlock --all /shared1 <OUT-DIR>

Steps: clear SD-DIR (default sd:/nandget_job, this script's own folder) on the Wii, start nandget with the
options, wait for HBC to come back, fetch SD-DIR to OUT-DIR, remove it from
the card, then check:
  - result.txt ends with "done" and the permission check came back (no
    MISMATCH);
  - every file manifest.tsv says was copied is in OUT-DIR with exactly that
    many bytes, and every failed copy is listed;
  - when a content.map was copied (/shared1), every NNNNNNNN.app it names
    matches its SHA-1, and every .app copied is named in it.
Prints what an app can read without --unlock (manifest.tsv's `app` column),
writes OUT-DIR/summary.txt, and ends with PASS or FAIL.

Read-only on the NAND. The files are the Wii's own (Nintendo's titles, the
owner's saves): keep OUT-DIR out of every repository.
"""

import argparse
import csv
import hashlib
import os
import pathlib
import shutil
import subprocess
import sys
import time

ROOT = pathlib.Path(__file__).resolve().parents[3]
HBC = ROOT / "tools" / "hbc.py"
NANDGET = ROOT / "tests" / "apps" / "nandget" / "nandget.dol"


def hbc(*args, timeout=120, quiet=False):
    """tools/hbc.py with these arguments: its exit code (124 on a timeout)."""
    if not quiet:
        print("$ hbc.py " + " ".join(args), flush=True)
    try:
        return subprocess.run([sys.executable, str(HBC), *args], timeout=timeout,
                              capture_output=quiet).returncode
    except subprocess.TimeoutExpired:
        print(f"  (timed out after {timeout} s)", flush=True)
        return 124


def launch(args, nand_args):
    """nandget with these arguments, through HBC; back when HBC is."""
    # Everything after the DOL goes to the app: no "--" before its arguments.
    if hbc("send", "--no-wait", str(NANDGET), *nand_args, timeout=120):
        sys.exit("could not start nandget")
    deadline = time.monotonic() + 30   # until HBC has handed over to it
    while time.monotonic() < deadline and hbc("--timeout", "3", "version", timeout=10, quiet=True) == 0:
        time.sleep(1)
    if hbc("wait", str(args.wait), timeout=args.wait + 60):
        sys.exit(f"HBC did not come back within {args.wait} s")


def run_on_wii(args, sd_dir, out):
    """Start nandget, wait for HBC to come back, fetch SD-DIR into out."""
    nand_args = (["--unlock"] if args.unlock else []) + (["--list"] if args.list else [])
    nand_args += ["--all"] if args.all else ["--depth", str(args.depth)]
    # SD-DIR is this script's own: clear it, read-only files too, and make
    # sure it is gone, so nothing from an earlier run is fetched as new.
    hbc("rm", "-r", "--force", sd_dir, timeout=300, quiet=True)
    if hbc("stat", sd_dir, timeout=60, quiet=True) == 0:
        sys.exit(f"{sd_dir} is still on the card: clear it first")
    launch(args, nand_args + [args.nand, sd_dir])
    if args.unlock:
        # The app column comes from a second launch that never lifts the
        # check (nandget's header says why).
        launch(args, ["--probe", sd_dir])
    # The fetch can be repeated safely; a dropped connection (WinError 10054,
    # job 20261122-111536-9ea9e2) is retried rather than losing the run.
    for attempt in range(1, 4):
        shutil.rmtree(out, ignore_errors=True)
        if hbc("get", "-r", sd_dir, str(out), timeout=args.wait) == 0:
            break
        print(f"fetch {attempt} of 3 failed", flush=True)
        time.sleep(5)
    else:
        sys.exit(f"could not fetch {sd_dir}: it is still on the card")
    hbc("rm", "-r", "--force", sd_dir, timeout=300)


def read_manifest(out):
    with open(out / "manifest.tsv", newline="", encoding="latin1") as f:
        return list(csv.DictReader(f, delimiter="\t"))


def local_path(out, nand_root, nand_path, is_root_file):
    if is_root_file:
        return out / nand_path.rsplit("/", 1)[1]
    rel = nand_path[len(nand_root):].lstrip("/")
    return out / rel


def check(args, out):
    """Every check above: a list of problems (empty: all good)."""
    problems = []
    log = (out / "result.txt").read_text(errors="replace") if (out / "result.txt").exists() else ""
    if not log.rstrip().endswith("done"):
        problems.append("result.txt does not end with done: nandget did not finish")
    if "MISMATCH" in log:
        problems.append("the permission check was not restored at every site")
    if args.unlock:
        probe_log = (out / "probe.txt").read_text(errors="replace") if (out / "probe.txt").exists() else ""
        print(probe_log, flush=True)
        if "\nprobe: " not in probe_log:
            problems.append("the probe did not run: the app column is empty (probe.txt)")
    if not (out / "manifest.tsv").exists():
        return problems + ["no manifest.tsv"]
    rows = read_manifest(out)
    if not rows or rows[0]["path"] != args.nand:
        return problems + [f"the manifest does not start at {args.nand}"]
    if int(rows[0]["size"]) < 0:
        problems.append(f"{args.nand} could not be read ({rows[0]['size']})")
    root_is_file = len(rows) == 1 and rows[0]["kind"] == "f" and rows[0]["path"] == args.nand
    copied = 0
    for r in rows:
        if r["kind"] != "f" or r["copied"] == "-":
            continue
        n = int(r["copied"])
        if n < 0:
            problems.append(f"{r['path']}: copy failed ({n})")
            continue
        p = local_path(out, args.nand, r["path"], root_is_file)
        if not p.is_file():
            problems.append(f"{r['path']}: missing on the PC ({p})")
        elif p.stat().st_size != n or n != int(r["size"]):
            problems.append(f"{r['path']}: {p.stat().st_size} bytes on the PC, copied {n}, NAND {r['size']}")
        else:
            copied += 1
    print(f"sizes: {copied} files match the manifest", flush=True)

    # /shared1: content.map's 28-byte records, an 8-character name and the SHA-1.
    maps = [r for r in rows if r["kind"] == "f" and r["path"].endswith("/content.map")
            and r["copied"] != "-" and int(r["copied"]) >= 0]
    for r in maps:
        cmap = local_path(out, args.nand, r["path"], root_is_file)
        folder = cmap.parent
        data = cmap.read_bytes()
        named = {}
        for i in range(0, len(data) - 27, 28):
            named[data[i:i + 8].decode("latin1") + ".app"] = data[i + 8:i + 28]
        good = 0
        for name, sha in named.items():
            f = folder / name
            if not f.exists():
                problems.append(f"content.map names {name}, not copied")
                continue
            if hashlib.sha1(f.read_bytes()).digest() != sha:
                problems.append(f"{name}: SHA-1 differs from content.map")
            else:
                good += 1
        extra = [p.name for p in folder.glob("*.app") if p.name not in named]
        if extra:
            problems.append(f"in {r['path'].rsplit('/', 1)[0]} but not in content.map: {extra}")
        print(f"content.map: {good} of {len(named)} contents match their SHA-1", flush=True)
    return problems


def summarize(out):
    """What an app can read alone, by top-level folder below the root."""
    rows = read_manifest(out)
    lines = ["kind\tapp-readable\tnot\tpath (first-level folders and their files)"]
    readable = [r for r in rows if r["app"] == "read"]
    for kind in ("f", "d"):
        k = [r for r in rows if r["kind"] == kind]
        ok = sum(r["app"] == "read" for r in k)
        lines.append(f"{kind}\t{ok}\t{len(k) - ok}\t(all)")
    lines.append("")
    lines.append("readable without --unlock:")
    lines += [f"  {r['kind']} {r['perms']} {r['owner']}:{r['group']} {r['path']}" for r in readable]
    text = "\n".join(lines) + "\n"
    (out / "summary.txt").write_text(text)
    print(text, flush=True)


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    ap.add_argument("nand", help="a NAND folder or file, such as /shared1")
    ap.add_argument("out", type=pathlib.Path, help="where the copy goes on the PC")
    ap.add_argument("--unlock", action="store_true", help="lift the NAND permission check (AHBPROT)")
    ap.add_argument("--depth", type=int, default=0, help="folder levels below NAND-PATH (default 0)")
    ap.add_argument("--all", action="store_true", help="every level")
    ap.add_argument("--list", action="store_true", help="only the manifest, no copies")
    ap.add_argument("--sd", default="sd:/nandget_job",
                    help="this script's folder on the Wii's SD card: cleared before and after")
    ap.add_argument("--wait", type=int, default=1800, help="seconds to wait for nandget (default 1800)")
    args = ap.parse_args()
    if not args.nand.startswith("/") or ":" in args.nand:
        # Git Bash turns "/shared1" into "C:/Program Files/Git/shared1"; queue
        # from PowerShell or set MSYS_NO_PATHCONV=1.
        sys.exit(f"{args.nand!r} is not a NAND path (it must start with /)")
    if not args.sd.startswith("sd:/") or args.sd.rstrip("/") in ("sd:", "sd:/apps"):
        sys.exit(f"{args.sd!r}: give a folder of its own on the SD card")
    if not os.environ.get("WII_BENCH_IP"):
        sys.exit("run this as a bench queue job (WII_BENCH_IP is not set)")
    if not NANDGET.exists():
        sys.exit(f"build {NANDGET.relative_to(ROOT)} first")
    if hbc("version"):
        sys.exit("HBC does not answer")
    run_on_wii(args, args.sd, args.out)
    problems = check(args, args.out)
    summarize(args.out)
    for p in problems:
        print("FAIL", p, flush=True)
    print("FAIL" if problems else "PASS", flush=True)
    sys.exit(1 if problems else 0)


if __name__ == "__main__":
    main()
