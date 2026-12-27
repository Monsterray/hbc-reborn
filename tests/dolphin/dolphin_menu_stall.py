#!/usr/bin/env python3
"""A menu that stops drawing: the call list on the TV, and RESET ends in a reset.

Requires an image built with HBC_TEST_MENU_STALL, whose main loop stops for 30 s,
10 s into the menu. Never put that build on a Wii. Dolphin's frame dump must show
the list (its red row is the call with no answer), then the menu again, and HBC must
answer. The picture goes to OUTDIR (default: a temporary folder) and says after how
many seconds it was drawn. Dolphin dumps the list once, as it was last drawn, so the
20 s it waits first are not checked.

--reset takes an image built with HBC_TEST_MENU_STALL=2, where RESET is pressed as
the loop stops: 10 s later (LEAVE_PRESS_MS) HBC must ask STM for a reset, and not
sooner. Dolphin resets for neither STM nor HW_RESETS, so only the attempt shows.
Usage: python3 tests/dolphin/dolphin_menu_stall.py [--reset] TEST-IMAGE [OUTDIR]
"""
import pathlib
import re
import shutil
import sys
import tempfile
import time

from PIL import Image

import dolphin_smoke as smoke

hbc = smoke.hbc
CALL = "test menu stall"
STM_OPEN = "Opening /dev/stm/immediate"
DUMP = ["Dolphin.Movie.DumpFrames=True", "Graphics.Settings.DumpFramesAsImages=True",
        "Graphics.Settings.PNGCompressionLevel=1",
        # the list is written with the CPU: show the framebuffer itself
        "Graphics.Hacks.XFBToTextureEnable=False", "Graphics.Hacks.ImmediateXFBEnable=False"]


def shows_list(path):
    """Whether a frame is the call list: a dark red row on black. None: not a whole PNG."""
    try:
        with Image.open(path) as im:
            raw = im.convert("RGB").resize((160, 120), Image.NEAREST).tobytes()
    except (OSError, SyntaxError):
        return None
    pixels = list(zip(raw[0::3], raw[1::3], raw[2::3]))
    red = sum(r > 70 and g < 50 and b < 50 for r, g, b in pixels)
    black = sum(max(p) < 40 for p in pixels)
    return red > 200 and black > len(pixels) // 2


def number(path):
    """Dolphin numbers the pictures: ..._1.png, ..._2.png, ... ..._10.png"""
    return [int(n) for n in re.findall(r"\d+", path.name)]


def stm_opens(run):
    path = run.profile / "Logs/dolphin.log"
    return path.read_text(errors="replace").count(STM_OPEN) if path.exists() else 0


def reset(image):
    run = smoke.Dolphin(image, extra=smoke.CPU_CACHE)
    result = 1
    try:
        smoke.wait_version(run, 90)
        uptime = smoke.status(run)["uptime_ms"] / 1000
        asked, before = time.monotonic(), stm_opens(run)
        assert uptime < 10, f"{uptime:.0f} s after the start already: the stall may have begun"
        while stm_opens(run) == before:
            assert time.monotonic() - asked < 45 * smoke.SLOW, "no reset: RESET does nothing in a frozen menu"
            time.sleep(0.25)
        # The stall and the press come 10 s after the start.
        took = time.monotonic() - asked + uptime - 10
        assert took >= 9, f"a reset {took:.1f} s after RESET: too early"
        assert not run.faults(), run.faults()[:10]
        print(f"PASS: RESET in a frozen menu: a reset asked for {took:.0f} s later", flush=True)
        result = 0
    except (AssertionError, OSError, hbc.HBCError) as exc:
        print(f"FAIL: {exc!r}", flush=True)
    finally:
        run.close()
    sys.exit(result)


def main():
    if sys.argv[1] == "--reset":
        reset(pathlib.Path(sys.argv[2]).resolve())
    image = pathlib.Path(sys.argv[1]).resolve()
    out = pathlib.Path(sys.argv[2] if len(sys.argv) > 2 else tempfile.mkdtemp(prefix="hbc-stall-"))
    out.mkdir(parents=True, exist_ok=True)
    run = smoke.Dolphin(image, extra=smoke.CPU_CACHE + DUMP)
    result = 1
    try:
        smoke.wait_version(run, 90)
        end = time.monotonic() + 120 * smoke.SLOW
        call = None
        while not call:
            assert time.monotonic() < end, "the stall never ended"
            time.sleep(1)
            try:
                calls = smoke.status(run)["calls"]["list"]
                call = next((c for c in calls if c["call"] == CALL and c["out"]), None)
            except (OSError, hbc.HBCError):
                pass   # the menu stands still: nothing accepts
        assert call["out"] - call["in"] >= 29000, call
        time.sleep(3)

        frames = sorted((run.profile / "Dump/Frames").rglob("*.png"), key=number)
        seen = [(f, shown) for f in frames if (shown := shows_list(f)) is not None]
        listed = [f for f, shown in seen if shown]
        assert listed, f"no call list in {len(seen)} frames"
        shutil.copy(listed[-1], out / "menu-stall.png")
        assert not seen[-1][1], "the list is still up after the menu went on"
        first = next(i for i, (_f, shown) in enumerate(seen) if shown)
        assert first, "the list came before the menu"
        print(f"frames: {len(seen)}, the list in {len(listed)}, from {first}", flush=True)
        assert not run.faults(), run.faults()[:10]
        print(f"PASS: the menu stood still {(call['out'] - call['in']) / 1000:.0f} s: the call list showed "
              f"({len(listed)} frames), then the menu again; picture: {out / 'menu-stall.png'}", flush=True)
        result = 0
    except (AssertionError, OSError, hbc.HBCError) as exc:
        print(f"FAIL: {exc!r}", flush=True)
    finally:
        run.close()
    sys.exit(result)


if __name__ == "__main__":
    main()
