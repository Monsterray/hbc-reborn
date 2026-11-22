#!/usr/bin/env python3
"""HOME > HBC > Save Wii Menu art on a Wii, as a queue job: this tree's HBC
(channel DOL, through the installed HBC) copies the Wii Menu's RFL_Res.dat
to sd:/wiimenu/mii/RFL_Res.dat, the Mii Channel's maleBody.brres and
femaleBody.brres beside it, and the Wii Menu's cursor.ash (1.16.2),
sofkeybd.ash and the system font wbf1.brfna (1.16.2) to sd:/wiimenu/pointer, keyboard and font
(`hbc.py mii-faces`, the button's request), twice; an old sd:/mii/cursor.ash
is removed, another file in sd:/mii kept;
the copy is fetched to the job's run folder, checked with tools/mii_res.py
and dumped there (OBJ, PNG). Then tests/apps/mii_res_probe shows IOS's NAND
permission check is back: an app is refused /shared1 again.

The file is Nintendo's: it stays in the run folder and on the Wii's SD card,
never in the repository.

queue: wiibench.py add --wii devwii --name mii-faces --cwd REPO --timeout 900 -- <python> tests/wii/wii_mii_faces.py
"""

import hashlib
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
import dolphin_smoke  # noqa: E402
import hbc  # noqa: E402
import mii_res  # noqa: E402
import wii_mboard as wm  # noqa: E402

PROBE = root / "tests" / "apps" / "mii_res_probe" / "mii_res_probe.dol"


def main():
    wii = wm.bench_wii()
    out = pathlib.Path(os.environ.get("WII_BENCH_OUT", "."))
    if not PROBE.exists():
        raise SystemExit(f"build {PROBE.relative_to(root)} first")
    snap = pathlib.Path(tempfile.mkdtemp(prefix="hbc-mii-")) / "hbc-mii.dol"
    shutil.copy(root / "channel/channelapp/channelapp-channel.dol", snap)
    failed = []
    try:
        wii_checks.ensure_hbc(wii, str(snap))
        time.sleep(3)
        # A copy an older HBC left in sd:/mii, and a file of someone else's
        # there: the save removes the first and keeps the second (1.16.2).
        hbc.put_file(wii, "sd:/mii/cursor.ash", b"old copy")
        hbc.put_file(wii, "sd:/mii/keep.txt", b"not HBC's")
        for n in (1, 2):
            t0 = time.monotonic()
            ok, text = hbc.mii_faces(wii)
            print(f"save {n}: {'ok' if ok else 'FAILED'} in {time.monotonic() - t0:.1f} s: {text}", flush=True)
            if not ok:
                failed.append(f"save {n}: {text}")
        if not failed:
            dest = out / "RFL_Res.dat"
            dest.write_bytes(hbc.get_file(wii, "sd:/wiimenu/mii/RFL_Res.dat"))
            data = dest.read_bytes()
            print(f"RFL_Res.dat: {len(data)} bytes, sha1 {hashlib.sha1(data).hexdigest()}", flush=True)
            try:
                mii_res.info(data)
                mii_res.dump(data, out / "dump")
            except (mii_res.ResError, ValueError) as exc:
                failed.append(f"the copy does not parse: {exc}")
            # The Mii Channel's bodies, saved beside the faces (HBC 1.10.26 on).
            for name in ("maleBody.brres", "femaleBody.brres"):
                try:
                    body = hbc.get_file(wii, f"sd:/wiimenu/mii/{name}")
                except hbc.HBCError as exc:
                    failed.append(f"{name}: {exc}")
                    continue
                (out / name).write_bytes(body)
                print(f"{name}: {len(body)} bytes, sha1 {hashlib.sha1(body).hexdigest()}", flush=True)
                if body[:4] != b"bres" or len(body) < 100000:
                    failed.append(f"{name} is not a body model")
            # The Wii Menu's pointer hands, keyboard and font (1.16.2 on), as
            # they are.
            saved = text.split(";")[0]
            for word, remote, low, high in (("pointers", "pointer/cursor.ash", 1024, 256 * 1024),
                                            ("keyboard", "keyboard/sofkeybd.ash", 16 * 1024, 2 * 1024 * 1024),
                                            ("font", "font/wbf1.brfna", 256 * 1024, 4 * 1024 * 1024)):
                name = remote.split("/")[1]
                if word not in saved:
                    failed.append(f"the message does not list the {word}: {text}")
                try:
                    ash = hbc.get_file(wii, f"sd:/wiimenu/{remote}")
                except hbc.HBCError as exc:
                    failed.append(f"{name}: {exc}")
                    continue
                (out / name).write_bytes(ash)
                print(f"{name}: {len(ash)} bytes, sha1 {hashlib.sha1(ash).hexdigest()}", flush=True)
                if ash[:4] not in (b"ASH0", b"\x55\xaa\x38\x2d", b"RFNA") or not low < len(ash) <= high:
                    failed.append(f"{name} is not an ASH0/U8 archive or RFNA font: {ash[:4]!r}, {len(ash)} bytes")
            # The old copy is gone, the other file stays.
            try:
                hbc.get_file(wii, "sd:/mii/cursor.ash")
                failed.append("sd:/mii/cursor.ash is still there after the save")
            except hbc.HBCError:
                pass
            try:
                if hbc.get_file(wii, "sd:/mii/keep.txt") != b"not HBC's":
                    failed.append("sd:/mii/keep.txt changed")
            except hbc.HBCError as exc:
                failed.append(f"sd:/mii/keep.txt was removed: {exc}")
            hbc.remove_one(wii, "sd:/mii/keep.txt", force=True)
    finally:
        # The probe, from this HBC: ends in the installed one through the stub.
        wm.launch(PROBE)
        shutil.rmtree(snap.parent, ignore_errors=True)
    wm.tool("get", "sd:/mii_res/result.txt", str(out / "probe_after.txt"))
    probe = (out / "probe_after.txt").read_text(errors="replace")
    print(probe, flush=True)
    if "/shared1/content.map: open -102" not in probe:
        failed.append("after the save, an app still reads /shared1: the NAND check did not come back")
    for f in failed:
        print("FAIL", f)
    if failed:
        raise SystemExit(1)
    print("PASS")


if __name__ == "__main__":
    main()
