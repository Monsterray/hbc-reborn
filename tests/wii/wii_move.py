#!/usr/bin/env python3
"""hbc.py move (op H, protocol 10) on a Wii, as a queue job: this tree's HBC
(channel DOL, sent through the installed HBC; nothing is written to NAND),
timed against the old way of moving a folder (download it twice, compare
SHA-256, then delete), on the same data:

  op H       a file put on the card hashes to its size and CRC-32, and a
             folder lists every file and folder
  dry run    lists and copies nothing, deletes nothing
  move       a folder of 8 MiB + 20 x 64 KiB + 60 small files: copied,
             checked by one op H, deleted; the copy matches what was put
  old way    the same folder: get -r twice, compare, rm -r
  one file   moved, and its undo (put) puts it back
  carda      op H refuses an SD Gecko slot (ENOTSUP), once per job

Each device in --device (sd, usb, usb2; default sd) gets every check in
turn. Every move works only on <device>:/hbc-move-test, made by this job
and marked with a token file (saved to $WII_BENCH_OUT/token.txt); a device
whose folder is there already is skipped as failed, and the token is
checked before each move. --clean-leftover first removes a folder an
earlier run left, only if it holds a token and h/ with the seed-1 test
data, every name, size and CRC-32 matching (op C); otherwise that device
is skipped and nothing changes. Rounds alternate old and new (Wi-Fi speed
varies by 30%). Results, per device, are in $WII_BENCH_OUT/move_times.json.
Ends in the installed HBC (tests/apps/agent_app exits through its reload
stub).

queue: wiibench.py add --wii devwii --name hbc-move --cwd REPO --timeout 1500 -- <python> tests/wii/wii_move.py [--rounds 2] [--device sd,usb] [--no-send] [--clean-leftover]
"""

import argparse
import hashlib
import json
import os
import pathlib
import random
import shutil
import sys
import tempfile
import time
import traceback
import zlib

root = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(root / "tests" / "lib"))
import testenv  # noqa: E402,F401  tools/ and every test layer on sys.path
import dolphin_smoke  # noqa: E402
import hbc  # noqa: E402
import wii_mboard as wm  # noqa: E402

TOP = "sd:/hbc-move-test"
MARK = ".hbc-move-test"


def make_data(base, seed):
    rnd = random.Random(seed)
    base.mkdir(parents=True)
    (base / "big.bin").write_bytes(rnd.randbytes(8 << 20))
    for i in range(20):
        (base / "mid" / f"m{i:02}.bin").parent.mkdir(exist_ok=True)
        (base / "mid" / f"m{i:02}.bin").write_bytes(rnd.randbytes(64 << 10))
    for i in range(60):
        sub = base / "small" / f"s{i // 20}"
        sub.mkdir(parents=True, exist_ok=True)
        (sub / f"f{i:02}.txt").write_bytes(rnd.randbytes(rnd.randint(1, 4096)))
    (base / "empty").mkdir()


def tree_hashes(base):
    return {str(p.relative_to(base)).replace("\\", "/"): hashlib.sha256(p.read_bytes()).hexdigest()
            for p in sorted(base.rglob("*")) if p.is_file()}


def clean_leftover(wii, data, out=print, top=TOP):
    """Remove a TOP an earlier run left, only if it holds exactly what that
    run puts there before its first check: the token file (16 hex digits)
    and h/ with make_data(seed=1) (data, made here). Every name, size and
    CRC-32 (op C, so any HBC) must match; anything else changes nothing and
    returns False. True when TOP is gone (or was never there)."""
    if not hbc.remote_exists(wii, top):
        out(f"{top} is not on the card; nothing to clean")
        return True
    dirs, files = hbc.local_tree(str(data))
    want_dirs = {"h"} | {f"h/{d}" for d in dirs}
    want = {f"h/{rel}": (os.path.getsize(p), hbc.file_crc(p)) for rel, p in files.items()}
    got_dirs, got_files = hbc.remote_tree_entries(wii, top)
    token = hbc.get_file(wii, f"{top}/{MARK}") if MARK in got_files else b""
    if len(token) != 16 or any(c not in b"0123456789abcdef" for c in token):
        out(f"leftover: {top}/{MARK} is missing or not a token; {top} left alone")
        return False
    want[MARK] = (16, zlib.crc32(token))
    if set(got_dirs) != want_dirs or set(got_files) != set(want):
        odd = sorted((set(got_dirs) ^ want_dirs) | (set(got_files) ^ set(want)))
        out(f"leftover: {top} differs from a run's test data ({', '.join(odd[:5])}); left alone")
        return False
    for rel in sorted(want):
        got = hbc.checksum(wii, f"{top}/{rel}", want[rel][0])
        if tuple(got) != want[rel]:
            out(f"leftover: {top}/{rel} is {got[0]} bytes, CRC-32 {got[1]:08x}, not the test "
                f"data's {want[rel][0]}, {want[rel][1]:08x}; {top} left alone")
            return False
    out(f"leftover: {len(want)} files match the token and seed-1 test data; removing {top}")
    hbc.remove_tree(wii, top, out=out)
    gone = not hbc.remote_exists(wii, top)
    out(f"leftover: {top} {'removed' if gone else 'is still there'}")
    return gone


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--rounds", type=int, default=2)
    parser.add_argument("--device", default="sd",
                        help="the devices to test, comma-separated, in order (sd, usb, usb2): "
                             "each gets its own <device>:/hbc-move-test (default sd)")
    parser.add_argument("--no-send", action="store_true",
                        help="test the HBC that is running (it must have protocol 10)")
    parser.add_argument("--clean-leftover", action="store_true",
                        help="first remove a <device>:/hbc-move-test an earlier run left, only "
                             "if it holds that run's token and test data file by file; else that "
                             "device is skipped, unchanged")
    opts = parser.parse_args()
    devices = [d.strip() for d in opts.device.split(",") if d.strip()]
    for dev in devices:
        if dev not in ("sd", "usb", "usb2"):
            parser.error(f"--device {dev}: one of sd, usb, usb2 (op H refuses carda and cardb)")
    wii = wm.bench_wii()
    out_dir = pathlib.Path(os.environ.get("WII_BENCH_OUT") or tempfile.mkdtemp())
    tmp = pathlib.Path(tempfile.mkdtemp(prefix="hbc-move-"))
    token = os.urandom(8).hex()
    failed, times = [], {}
    quiet = lambda *a: None  # noqa: E731

    def check(ok, what):
        print(("PASS " if ok else "FAIL ") + what, flush=True)
        if not ok:
            failed.append(what)

    def run_device(dev, data, want, total):
        """Every check on dev:/hbc-move-test; removes only what it made."""
        top = f"{dev}:/hbc-move-test"
        tag = f"{dev}: "
        dev_times = times[dev] = {"old": [], "new": []}
        work = tmp / dev
        work.mkdir()

        def ours():
            """The test folder is the one this job made."""
            return hbc.get_file(wii, f"{top}/{MARK}") == token.encode()

        made = False
        t_dev = time.monotonic()
        try:
            if opts.clean_leftover and not clean_leftover(wii, data, out=print, top=top):
                raise hbc.HBCError(f"{top} is not a leftover of this test; left alone")
            if hbc.remote_exists(wii, top):
                raise hbc.HBCError(f"{top} is already there; not ours, left alone")
            hbc.put_file(wii, f"{top}/{MARK}", token.encode())
            made = True

            # Op H on a file and a folder.
            t0 = time.monotonic()
            hbc.put_tree(wii, str(data), f"{top}/h", out=quiet)
            put_s = time.monotonic() - t0
            t0 = time.monotonic()
            files, dirs, truncated = hbc.card_hash(wii, f"{top}/h", total)
            hash_s = time.monotonic() - t0
            crcs = {rel: (len(b), zlib.crc32(b))
                    for rel, b in ((r, (data / r).read_bytes()) for r in want)}
            check(files == crcs and not truncated,
                  f"{tag}op H: {len(files)} files match their CRC-32 ({hash_s:.1f} s; "
                  f"the put took {put_s:.1f} s)")
            check({"mid", "small", "small/s0", "empty"} <= dirs,
                  f"{tag}op H: folders listed ({len(dirs)})")
            one, _, _ = hbc.card_hash(wii, f"{top}/h/big.bin", 8 << 20)
            check(one == {"big.bin": crcs["big.bin"]}, f"{tag}op H on one file")
            hbc.remove_tree(wii, f"{top}/h", out=quiet)

            # Dry run.
            hbc.put_tree(wii, str(data), f"{top}/x", out=quiet)
            plan = hbc.move_off(wii, f"{top}/x", str(work / "dry"), dry_run=True, out=print)
            check(plan["files"] == len(want) and plan["check"] == "card"
                  and not (work / "dry").exists() and hbc.remote_exists(wii, f"{top}/x"),
                  f"{tag}dry run changes nothing ({plan})")
            hbc.remove_tree(wii, f"{top}/x", out=quiet)

            for n in range(opts.rounds):
                order = ("old", "new") if n % 2 == 0 else ("new", "old")
                for way in order:
                    remote = f"{top}/{way}{n}"
                    hbc.put_tree(wii, str(data), remote, out=quiet)
                    if not ours():
                        raise hbc.HBCError(f"{top} lost its token; stopping before any move")
                    dest = work / f"{way}{n}"
                    dest.mkdir()
                    t0 = time.monotonic()
                    if way == "new":
                        summary = hbc.move_off(wii, remote, str(dest), out=print)
                        took = time.monotonic() - t0
                        got = tree_hashes(dest / f"new{n}")
                        check(got == want and summary["check"] == "card"
                              and not hbc.remote_exists(wii, remote),
                              f"{tag}move round {n}: {took:.1f} s ({summary})")
                    else:
                        a, b = dest / "a", dest / "b"
                        hbc.get_tree(wii, remote, str(a), out=quiet)
                        hbc.get_tree(wii, remote, str(b), out=quiet)
                        same = tree_hashes(a) == tree_hashes(b) == want
                        if same:
                            hbc.remove_tree(wii, remote, out=quiet)
                        took = time.monotonic() - t0
                        check(same and not hbc.remote_exists(wii, remote),
                              f"{tag}old way round {n}: {took:.1f} s")
                    dev_times[way].append(round(took, 2))

            # One file, and its undo.
            hbc.put_file(wii, f"{top}/one.bin", (data / "big.bin").read_bytes())
            if ours():
                hbc.move_off(wii, f"{top}/one.bin", str(work / "onefile"), out=print)
                check(tree_hashes(work / "onefile").get("one.bin") == want["big.bin"]
                      and not hbc.remote_exists(wii, f"{top}/one.bin"), f"{tag}one file moved")
                hbc.upload(wii, str(work / "onefile" / "one.bin"), f"{top}/one.bin", out=quiet)
                check(hbc.checksum(wii, f"{top}/one.bin", 8 << 20)[1] == crcs["big.bin"][1],
                      f"{tag}undo (put) puts it back")
        except (OSError, hbc.HBCError) as exc:
            traceback.print_exc()   # which request: a reset says nothing by itself
            check(False, f"{tag}error: {exc!r}")
        finally:
            try:
                if made and ours():
                    hbc.remove_tree(wii, top, out=quiet)
                    print(f"{top} removed", flush=True)
            except (OSError, hbc.HBCError) as exc:
                check(False, f"removing {top}: {exc!r}")
            dev_times["device_s"] = round(time.monotonic() - t_dev, 1)
            print(f"{tag}{dev_times['device_s']} s in all", flush=True)

    total = None
    try:
        if not opts.no_send:
            expected = dolphin_smoke.expected
            snap = tmp / "channelapp-channel.dol"
            shutil.copy(root / "channel/channelapp/channelapp-channel.dol", snap)
            hbc.send(wii, str(snap), [])
            hbc.relaunch_wait(wii, expected)
            print(f"HBC {expected} is running (this tree's DOL)", flush=True)
        st = hbc.status(wii)
        check(st.get("proto", 0) >= 10, f"HBC {st.get('version')} has protocol {st.get('proto')}")
        # The SD Gecko slots are refused before HBC looks for a card there.
        try:
            hbc.card_hash(wii, "carda:/hbc-move-test")
            check(False, "op H on carda: answered; it should refuse")
        except hbc.HBCError as exc:
            check(exc.code == hbc.ENOTSUP, f"op H on carda: refused ({exc})")
        data = tmp / "data"
        make_data(data, 1)
        (out_dir / "token.txt").write_bytes(token.encode() + b"\n")
        want = tree_hashes(data)
        total = sum((data / rel).stat().st_size for rel in want)
        print(f"test folder: {len(want)} files, {total} bytes", flush=True)
        for dev in devices:
            run_device(dev, data, want, total)
    except (OSError, hbc.HBCError) as exc:
        check(False, f"error: {exc!r}")
    finally:
        result = {"bytes": total, "times_s": times, "failed": failed}
        (out_dir / "move_times.json").write_text(json.dumps(result, indent=1))
        print("times:", json.dumps(times), flush=True)
        if not opts.no_send:
            app = root / "tests/apps/agent_app/agent_app.dol"
            try:
                hbc.send(wii, str(app), ["exit"])
                time.sleep(5)
                print(f"back in HBC {hbc.wait(wii, 90)}", flush=True)
            except (OSError, hbc.HBCError) as exc:
                check(False, f"returning to the installed HBC: {exc!r}")
        shutil.rmtree(tmp, ignore_errors=True)
    if failed:
        raise SystemExit(f"failed: {len(failed)}")
    print("PASS")


if __name__ == "__main__":
    main()
