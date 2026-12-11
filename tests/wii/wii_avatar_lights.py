#!/usr/bin/env python3
"""HBC's avatar under each of sdk/mii's lights, and the GPU's time for it, as
a queue job. This tree's HBC (channel DOL, through the installed HBC), the
Wii's own Mii and the faces on its SD card. The avatar is pinned (`hbc.py
avatar pin`: one frame of its idle) and pictured under MII_LIGHT_ICON, _MID
and _SOFT (HBC's default); then, running again under SOFT, HBCS's "gpu_us"
(the GPU's time for mii_draw) and "draw_us" (the CPU's) with a 128 and a
256 face:

  light_NAME.png          HBC's own picture of the avatar's corner
  lights_side_by_side.png the three, labelled
  lights.txt              the times, five readings a second apart each

Ends in the installed HBC. --dol PATH runs that channel DOL in place of
this tree's (a build kept from before a change, for a before/after pair).

queue: wiibench.py add --wii devwii --name avatar-lights --cwd REPO -- <venv python> tests/wii/wii_avatar_lights.py [--dol PATH]
"""

import io
import os
import pathlib
import shutil
import sys
import tempfile
import time

from PIL import Image, ImageDraw

root = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(root / "tests" / "lib"))
import testenv  # noqa: E402,F401  tools/ and every test layer on sys.path
import wii_checks  # noqa: E402
import hbc  # noqa: E402
import wii_mboard as wm  # noqa: E402
from wii_avatar import avatar  # noqa: E402

CROP = (20, 150, 200, 420)   # the avatar's corner of HBC's 640x480 picture
LIGHTS = ("icon", "mid", "soft")


def picture(wii):
    w, h, data = hbc.screen(wii)
    return Image.open(io.BytesIO(hbc.yuyv_png(w, h, data))).convert("RGB").crop(CROP)


def times(wii, label, notes):
    time.sleep(6)   # HBCS averages over 64 frames
    got = []
    for _ in range(5):
        av = hbc.status(wii)["avatar"]
        got.append((av["gpu_us"], av["draw_us"]))
        time.sleep(1)
    line = f"{label}: gpu_us {[g for g, _ in got]} draw_us {[d for _, d in got]}"
    print(line, flush=True)
    notes.append(line)
    return got


def main():
    wii = wm.bench_wii()
    out = pathlib.Path(os.environ.get("WII_BENCH_OUT", "."))
    snap = pathlib.Path(tempfile.mkdtemp(prefix="hbc-lights-")) / "hbc-lights.dol"
    dol = sys.argv[sys.argv.index("--dol") + 1] if "--dol" in sys.argv else root / "channel/channelapp/channelapp-channel.dol"
    shutil.copy(dol, snap)
    failed, notes = [], []

    def check(ok, what):
        print(("PASS " if ok else "FAIL ") + what, flush=True)
        if not ok:
            failed.append(what)

    try:
        wii_checks.ensure_hbc(wii, str(snap), fresh=True)
        av = avatar(wii)
        check(av.get("state") == "ready", f"the avatar stands ({av})")
        if "--dol" not in sys.argv:
            check(av.get("light") == "soft", f"lit soft, HBC's default ({av.get('light')})")
        time.sleep(4)
        hbc.set_avatar(wii, ["pin"])
        time.sleep(0.5)
        shots = []
        for name in LIGHTS:
            hbc.set_avatar(wii, [name])
            time.sleep(0.5)
            check(hbc.status(wii)["avatar"]["light"] == name, f"lit {name}")
            im = picture(wii)
            im.save(out / f"light_{name}.png")
            shots.append((name, im))
        cw, ch = CROP[2] - CROP[0], CROP[3] - CROP[1]
        sheet = Image.new("RGB", (3 * cw * 2, ch * 2 + 24), "black")
        draw = ImageDraw.Draw(sheet)
        for i, (name, im) in enumerate(shots):
            sheet.paste(im.resize((cw * 2, ch * 2), Image.NEAREST), (i * cw * 2, 24))
            draw.text((i * cw * 2 + 8, 6), f"MII_LIGHT_{name.upper()}", fill="yellow")
        sheet.save(out / "lights_side_by_side.png")
        hbc.set_avatar(wii, ["soft", "run"])
        g128 = times(wii, "mask 128", notes)
        check(all(g > 0 for g, _ in g128), "gpu_us measured at 128")
        hbc.set_avatar(wii, ["mask=256"])
        time.sleep(2)
        av = avatar(wii)
        check(av.get("state") == "ready" and av.get("mask") == 256, "built again with a 256 face")
        g256 = times(wii, "mask 256", notes)
        check(all(g > 0 for g, _ in g256), "gpu_us measured at 256")
        hbc.set_avatar(wii, ["mask=128"])
        time.sleep(2)
        check(avatar(wii).get("mask") == 128, "back to a 128 face")
    except (OSError, hbc.HBCError, KeyError) as exc:
        check(False, f"error: {exc!r}")
    finally:
        (out / "lights.txt").write_text("\n".join(notes) + "\n")
        hbc.send(wii, str(root / "tests/apps/agent_app/agent_app.dol"), ["exit"])
        time.sleep(8)
        print(f"back in HBC {hbc.hbc_wait(wii, 90)}", flush=True)
        shutil.rmtree(snap.parent, ignore_errors=True)
    if failed:
        raise SystemExit(f"failed: {len(failed)}")
    print("PASS")


if __name__ == "__main__":
    main()
