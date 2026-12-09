"""Build tests/host/overlay_preview/preview.c with the host compiler and check that the
overlay's scripted walk through every menu reaches each page, asks for exactly the actions
its presses make (by name, from ov_ui.h's OVA_ enum), and closes."""

import os
import pathlib
import re
import subprocess
import sys
import tempfile
import unittest

root = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(root / "tests" / "lib"))
import hostcc  # noqa: E402

AGENT = root / "sdk/hbc_agent"


def actions():
    """ov_ui.h's OVA_ enum: {number: name without OVA_}."""
    text = (AGENT / "ov_ui.h").read_text()
    body = re.sub(r"/\*.*?\*/", "", re.search(r"enum \{\n\tOVA_HBC = 1,(.*?)\};", text, re.S)[1], flags=re.S)
    return dict(enumerate(["HBC"] + [n.strip()[4:] for n in body.split(",")], 1))


@hostcc.requires_cc
class OverlayUITest(unittest.TestCase):
    def test_scripted_walk(self):
        exe = hostcc.build("preview", ["-O1", "-Wall", "-Wextra", "-Werror", "-D_CRT_SECURE_NO_WARNINGS",
                                       "-I", AGENT, root / "tests/host/overlay_preview/preview.c",
                                       AGENT / "ov_ui.c", AGENT / "ov_draw.c", *([] if os.name == "nt" else ["-lm"])])
        with tempfile.TemporaryDirectory() as tmp:
            out = hostcc.run(self, [exe, tmp], text=True).stdout
        names = actions()
        steps, acts, notes = {}, {}, []   # step: (menu, focus); step: the actions asked for on the way to it
        pending = []
        for line in out.splitlines():
            if m := re.fullmatch(r"(\d\d\w?-[\w-]+): menu (\d+) open \d+ dev \d+ wm \d+ exit \d+ closing \d+ "
                                 r"focus (\d+) items \d+", line):
                steps[m[1]] = (int(m[2]), int(m[3]))
                if pending:
                    acts[m[1]], pending = pending, []
            elif m := re.fullmatch(r"  act (\d+) (-?\d+)", line):
                pending.append((names[int(m[1])], int(m[2])))
            else:
                notes.append(line)
        self.assertEqual(pending, [])
        self.assertEqual(list(steps), ["00-opening", "01-bar", "02-exit", "03-dev-sliding", "04-dev-actions",
                                       "05-dev-info", "05b-dev-info-page", "06-dev-log", "07-wiimote",
                                       "08-wiimote-find", "09-more", "10-test", "11-calibrate", "12-settings",
                                       "12b-reconnecting", "12c-gc-rumble", "13-shot-toast", "13b-long-toast",
                                       "14-slot-menu", "15-pointer-hover", "16-pointer-press", "17-widescreen"])
        self.assertEqual(steps["02-exit"][0], 2)              # Exit grew the strip
        self.assertEqual(steps["04-dev-actions"][0], 1)
        self.assertEqual(steps["06-dev-log"][0], 1)
        self.assertEqual(steps["07-wiimote"][0], 3)
        self.assertEqual(steps["12-settings"][0], 3)
        self.assertEqual(steps["12c-gc-rumble"][1], 191)      # GameCube rumble, the last row
        self.assertEqual(steps["15-pointer-hover"], (0, 104))  # the pointer over WiiMote
        self.assertEqual(steps["16-pointer-press"][0], 3)     # A with it opened WiiMote
        self.assertEqual(acts, {
            "05b-dev-info-page": [("INFO", 3)],
            "08-wiimote-find": [("FIND", 0)],                 # Find on remote 1
            "10-test": [("TEST_START", 0)],
            "11-calibrate": [("TEST_STOP", 0), ("CAL_START", 0)],
            "12b-reconnecting": [("RECONNECT", 1)],           # started
            "12c-gc-rumble": [("RECONNECT", 0)],              # and done
            "13-shot-toast": [("GC_RUMBLE", 1), ("SHOT", 0)]})
        self.assertEqual(notes, ["toast item: 63 of 63",      # a 63-character toast, whole
                                 "hover 104", "closed after HOME: yes"])


if __name__ == "__main__":
    unittest.main()
