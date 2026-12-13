"""Put tools/ and every test layer on sys.path, so tests and tools import each
other by name (`import hbc`, `import dolphin_smoke`, `import agent_checks`).

Each test starts with

    sys.path.insert(0, str(root / "tests" / "lib"))
    import testenv

where root is the repository. The layers are tests/lib (shared helpers),
tests/host, tests/dolphin and tests/wii; tests/apps holds the DOLs they send.

data(NAME) and needs(NAME, ...) find the test data this workstation has: files
the tests read when they are here, named like the shared tools
(tools/wii_paths.py: the environment, then ~/.wii-tools.env, then the old
~/.wii-paths.json), with no default. A test that needs one skips with the
reason when it is not set or not there. Nintendo's files stay outside every
repository. `python tests/lib/testenv.py` lists them.

| Name               | What it names                                         | Tests                           |
| ------------------ | ----------------------------------------------------- | ------------------------------- |
| DEVKITPRO          | the devkitPro install (libogc/include/wiiuse/wpad.h)  | test_keymap: button values      |
| KBD_EZT            | the Wii's eZiText .zsd files, words/<NAME>.txt beside | test_kbd: every word of each    |
|                    | them (each dictionary's word list)                    | system dictionary               |
| LIBOGC_SRC         | a libogc 3.1.0 source tree (devkitPro's tag v3.1.0)   | test_miidraw: TEV words line    |
|                    |                                                       | by line against its gx.c        |
| LYTGX_MENU_U8      | the Wii Menu's layout/common/sofkeybd.ash, unpacked   | test_kbdui, test_lytgx,         |
|                    | (ASH0 undone: a U8 archive)                           | test_wiifmt                     |
| MBOARD_REAL_BOX    | a folder with a copy of a Wii's wc24recv.ctl and .mbx | test_mboard: a post into a      |
|                    | (/shared2/wc24/mbox)                                  | copy of them                    |
| MBOARD_WII_NUMBERS | a file with real Wii numbers (w<16 digits>@...)       | test_mboard: each passes the    |
|                    | (never printed)                                       | Wii Menu's check                |
| MBOARD_WIIID_PAIR  | a file with a Wii's `mac` and `wiiid` lines (never    | test_mboard: cdb.vff's console  |
|                    | printed)                                              | ID is SHA-1(MAC + "uyy")        |
| MII_REAL_BODIES    | a folder with the Mii Channel's maleBody.brres and    | test_miidraw: the real bodies;  |
|                    | femaleBody.brres (its Character.szs, unpacked)        | dolphin_mii_picker, _playground |
| MII_REAL_DB        | a copy of a Wii's /shared2/menu/FaceLib/RFL_DB.dat    | test_mii: a scratch copy read   |
|                    | (`tests/wii/wii_mii.py backup` makes one)             | and edited; test_miidraw        |
| MII_REAL_EFFECTS   | a folder with the Mii Channel's effect_nigaoe.breff   | test_miifx, test_miidraw;       |
|                    | and .breft (Character.szs's effect folder)            | dolphin_mii_picker, _playground |
| MII_REAL_RES       | your own RFL_Res.dat (HOME > HBC > Save Wii Menu art) | test_miidraw: the real heads,   |
|                    |                                                       | with MII_REAL_DB every Mii      |
| WIIFMT_FONT        | the Wii's system font wbf1.brfna (shared1 00000003)   | test_kbdui, test_wiifmt         |
| WIIFMT_FONT2       | wbf2.brfna (default: beside WIIFMT_FONT)              | test_kbdui                      |
| WIIFMT_SHARED1     | a /shared1 dump (its .app files)                      | test_wiifmt                     |

Set one in ~/.wii-tools.env (`LIBOGC_SRC=D:/src/libogc`), or with
`python tools/wii_paths.py setup --write LIBOGC_SRC=D:/src/libogc`.
"""
import os
import pathlib
import sys
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[2]
TESTS = ROOT / "tests"
TOOLS = ROOT / "tools"
APPS = TESTS / "apps"
LAYERS = ("lib", "host", "dolphin", "wii")
TEST_DATA = ("DEVKITPRO", "KBD_EZT", "LIBOGC_SRC", "LYTGX_MENU_U8", "MBOARD_REAL_BOX", "MBOARD_WII_NUMBERS",
             "MBOARD_WIIID_PAIR", "MII_REAL_BODIES", "MII_REAL_DB", "MII_REAL_EFFECTS", "MII_REAL_RES",
             "WIIFMT_FONT", "WIIFMT_FONT2", "WIIFMT_SHARED1")
WHERE = "environment or ~/.wii-tools.env, tests/lib/testenv.py"

# Ahead of site-packages, as the per-test inserts were; tools/ first.
for _p in reversed([TOOLS] + [TESTS / d for d in LAYERS]):
    if str(_p) not in sys.path:
        sys.path.insert(0, str(_p))

import wii_paths  # noqa: E402  (tools/, just put on sys.path)


def _lookup(name):
    """(the path, None) when NAME is set and there, else (None, why not).

    The environment first, then the workstation's file: an environment value
    that is not a path here (devkitPro's installer sets DEVKITPRO=/opt/devkitpro,
    an MSYS path, on Windows) gives way to the file's."""
    tried = []
    for v in (os.environ.get(name, "").strip(), str(wii_paths.user_settings().get(name, "")).strip()):
        if v and v not in tried:
            tried.append(v)
            if os.path.exists(os.path.expanduser(v)):
                return os.path.expanduser(v), None
    if not tried:
        return None, f"{name} not set"
    return None, " and ".join(f"{name}={v}" for v in tried) + " not there"


def data(name):
    """Test data NAME's path (a str), or None when it is not set or not there."""
    return _lookup(name)[0]


def needs(*names):
    """Skip a test unless every NAME is set and there; the reason says which is missing and where to set it."""
    why = [w for _, w in map(_lookup, names) if w]
    return unittest.skipIf(why, "; ".join(why) + f" ({WHERE})")


if __name__ == "__main__":
    for n in TEST_DATA:
        path, why = _lookup(n)
        print(f"{n:18} {path or why}")
