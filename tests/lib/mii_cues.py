"""sdk/mii's cue table (sdk/mii/miibody.c's cues[]) for the tests that play
it: test_miidraw.py checks miidraw_host --anim's cue lines against it,
test_avatar.py the effects HBC's avatar starts from it. One lap of each
animation; the animations' lengths and loop flags are read from
tests/host/miidraw_host/channel_anims.h, the body both harnesses build."""

import pathlib
import re

CUES = {
    "bodyWalk": [(13, "step"), (33, "step")],
    "bodyRun": [(15, "step"), (35, "step")],
    "bodySlap_00": [(29, "effect Nc_slapsmoke01"), (30, "ground"), (58, "effect Nc_slapsmoke01"), (59, "ground"),
                    (79, "effect Nc_slapsmoke02"), (80, "ground"), (120, "ground")],
    "bodySlap_03": [(69, "effect Nc_slapsmoke01"), (70, "ground"), (97, "effect Nc_slapsmoke01"), (98, "ground"),
                    (118, "effect Nc_slapsmoke02"), (119, "ground"), (159, "ground")],
    "bodyGetDown": [(1, "ground"), (5, "effect Nc_slapsmoke01")],
    "bodySlip_00": [(27, "effect Nc_bodyslip01")],
    "bodysnart_01": [(13, "effect Nc_sneeze01")],
    "bodyGreeting": [(23, "mark")],
    "bodyTalk": [(0, "mark")],
}

# channel_anims.h's table: name -> (frames, loops).
ANIMS = {m[1]: (int(m[2]), m[3] == "1") for m in re.finditer(
    r'\{ "(\w+)", (\d+), ([01]) \}',
    (pathlib.Path(__file__).resolve().parents[1] / "host/miidraw_host/channel_anims.h").read_text())}


def met(name, to):
    """The cues of `name` met from frame 0 up to `to`, every lap of a loop:
    [(frame, kind)]."""
    frames, loops = ANIMS[name]
    lap = frames if loops else to
    return [(start + f, kind) for start in range(0, to, lap) for f, kind in CUES.get(name, []) if start + f < to]


def hbc_effects(name, to):
    """The effects HBC's avatar starts for those (avatar.c's cue loop): each
    effect cue's, and bodyRun's steps its run smoke: [(frame, effect)]."""
    out = []
    for f, kind in met(name, to):
        if kind.startswith("effect "):
            out.append((f, kind.split()[1]))
        elif kind == "step" and name == "bodyRun":
            out.append((f, "Nc_run_smoke01"))
    return out
