#!/usr/bin/env python3
"""A drive's size and free space (`hbc.py df`, op F) on a real Wii.

Runs this tree's channel DOL through the installed HBC, then:

  - usb2 asked for before usb: usb still gets the first drive
  - df of sd, usb and usb2: each says its size, or why it cannot; hw's
    Storage page has a row for each drive that is there
  - on sd, and on usb with --usb: the free space the drive notes against a
    count (`df --count`, timed), and 8 MB written and deleted move it by
    their clusters, no more and no less
  - an upload larger than the free space is refused before anything is written
  - with --app DOL (tests/apps/agent_app builds): the app writes 8 MB, is
    asked for the Storage page and exits to HBC; the number the card then
    keeps must be what a count gives. libogc2's build of an agent before
    1.1.9 fails here: the number is 8 MB too high

Works in <device>:/hbc-space-test, which it deletes. Ends in the installed
HBC through tests/apps/agent_app's exit.

usage: tests/wii/wii_space.py [--usb] [--app DOL] [WII-IP]
"""

import argparse
import os
import pathlib
import shutil
import sys
import tempfile
import time

root = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(root / "tests" / "lib"))
import testenv  # noqa: E402,F401  tools/ and every test layer on sys.path
import wii_checks  # noqa: E402
import hbc  # noqa: E402

FOLDER = "hbc-space-test"
SIZE = 8 << 20
failed = []


def check(ok, what):
    print(f"{'PASS' if ok else 'FAIL'} {what}", flush=True)
    if not ok:
        failed.append(what)


def drop_folder(wii, dev):
    try:
        hbc.remove_tree(wii, f"{dev}:/{FOLDER}", out=lambda *_: None)
    except hbc.HBCError as exc:
        if exc.code != hbc.ENOENT:
            raise


def compare(wii, dev, who):
    """The drive's own number against a count."""
    note = hbc.device_space(wii, dev)
    t = time.monotonic()
    real = hbc.device_space(wii, dev, count=True)
    took = time.monotonic() - t
    off = (note["free"] - real["free"]) // real["cluster"]
    print(f"{who} {dev}: {real['total']} bytes, clusters of {real['cluster']}; noted {note['free']} "
          f"free (in {note['ms']} ms), counted {real['free']} (in {took:.1f} s): "
          f"{off:+d} clusters ({off * real['cluster'] / 1e6:+.1f} MB)", flush=True)
    return off, real


def writes(wii, dev, who):
    """8 MB written, as the free space sees it. Returns the space before."""
    before = hbc.device_space(wii, dev)
    cluster = before["cluster"]
    hbc.put_file(wii, f"{dev}:/{FOLDER}/a.bin", os.urandom(SIZE))
    mid = hbc.device_space(wii, dev)
    used = (before["free"] - mid["free"]) // cluster
    want = -(-SIZE // cluster) + 1   # and the folder's own
    check(used == want, f"{who} {dev}: 8 MB and a folder take {used} clusters ({want} expected)")
    return before


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--usb", action="store_true")
    ap.add_argument("--app")
    ap.add_argument("wii", nargs="?")
    opts = ap.parse_args()
    wii = hbc.wii_address(opts.wii)
    wii_checks.refuse_production(wii)
    work = pathlib.Path(tempfile.mkdtemp(prefix="hbc-space-"))
    snap = work / "hbc.dol"
    shutil.copy(wii_checks.CHANNEL_DOL, snap)
    if opts.app:
        shutil.copy(opts.app, work / "app.dol")
    try:
        wii_checks.ensure_hbc(wii, str(snap), fresh=True)
        time.sleep(3)
        print(f"HBC {hbc.version(wii)}", flush=True)
        hbc.df(wii, ["usb2"])
        drives = hbc.status(wii)["usb_drives"]
        check(drives[0]["vid"] != "0000" or drives[1]["vid"] == "0000",
              f"usb2 asked for first, usb has the first drive: {drives}")
        rows, bad = hbc.df(wii, [])
        page = hbc.hardware(wii, ["Storage"])["Storage"]
        for dev, space, why in rows:
            print(f"  {dev}: {space or why}", flush=True)
        print(f"  hw: {page}", flush=True)
        check(not bad and rows[0][0] == "sd" and rows[0][1], "df gives the SD card's size")
        for dev, label in (("usb", "USB drive"), ("usb2", "USB drive 2")):
            row = next((r for r in rows if r[0] == dev), None)
            text = page.get(label, "")
            check((" free" in text) == bool(row and row[1])
                  and ("No FAT" in text) == bool(row and not row[1])
                  and "0.0 GB" not in text,
                  f"hw and df agree on {dev}: {text or '(no row)'}")
        for dev in ["sd"] + (["usb"] if opts.usb else []):
            drop_folder(wii, dev)
            compare(wii, dev, "HBC")
            off, real = compare(wii, dev, "HBC, after the count")
            check(not off, f"{dev}: the count mended HBC's number")
            before = writes(wii, dev, "HBC")
            drop_folder(wii, dev)
            check(hbc.device_space(wii, dev)["free"] == before["free"], f"{dev}: all of it is back")
            try:
                hbc.check_room(wii, f"{dev}:/{FOLDER}/x", [(real["free"] + 1, 0)])
                check(False, f"{dev}: an upload that cannot fit is refused")
            except hbc.HBCError as exc:
                check("nothing was written" in str(exc), f"{dev}: {exc}")
        if opts.app:
            wii_checks.send_app(wii, str(work / "app.dol"), ["statvfs", "60"])
            deadline = time.monotonic() + 60
            while time.monotonic() < deadline:
                try:
                    if hbc.is_agent(hbc.version(wii, hbc.POLL_TIMEOUT)):
                        break
                except (OSError, hbc.HBCError):
                    pass
                time.sleep(0.5)
            time.sleep(2)
            st = hbc.status(wii)
            print(f"app: agent {st.get('agent_version')}, IOS{st['ios']}", flush=True)
            if st["proto"] >= 5:
                writes(wii, "sd", "app")
                off, _ = compare(wii, "sd", "app")
                check(not off, "app: its number is what a count gives")
                hbc.put_file(wii, f"sd:/{FOLDER}/b.bin", os.urandom(SIZE))
                time.sleep(1.5)   # and the app asks once more itself
            else:
                hbc.put_file(wii, f"sd:/{FOLDER}/a.bin", os.urandom(SIZE))
            print(f"app: {hbc.hardware(wii, ['Storage'])['Storage'].get('SD card')}", flush=True)
            hbc.exit_app(wii)
            wii_checks.ensure_hbc(wii, str(snap))
            time.sleep(3)
            off, _ = compare(wii, "sd", "HBC after the app")
            check(not off, "the app left the card's number right")
            drop_folder(wii, "sd")
    finally:
        try:
            wii_checks.send_app(wii, str(root / "tests/apps/agent_app/agent_app.dol"), ["exit"])
            time.sleep(3)
            print(f"back in HBC {hbc.hbc_wait(wii, 90)}", flush=True)
        finally:
            shutil.rmtree(work, ignore_errors=True)
    if failed:
        raise SystemExit(f"failed: {len(failed)}")
    print("PASS")


if __name__ == "__main__":
    main()
