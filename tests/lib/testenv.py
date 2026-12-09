"""Put tools/ and every test layer on sys.path, so tests and tools import each
other by name (`import hbc`, `import dolphin_smoke`, `import agent_checks`).

Each test starts with

    sys.path.insert(0, str(root / "tests" / "lib"))
    import testenv

where root is the repository. The layers are tests/lib (shared helpers),
tests/host, tests/dolphin and tests/wii; tests/apps holds the DOLs they send.

data(NAME) and needs(NAME, ...) find the test data this workstation has
(tools/wii_paths.py's "Test data": LIBOGC_SRC, LYTGX_MENU_U8, WIIFMT_FONT, ...)
in the environment or ~/.wii-paths.json.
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

# Ahead of site-packages, as the per-test inserts were; tools/ first.
for _p in reversed([TOOLS] + [TESTS / d for d in LAYERS]):
    if str(_p) not in sys.path:
        sys.path.insert(0, str(_p))

import wii_paths  # noqa: E402  (tools/, just put on sys.path)


def _lookup(name):
    """(the path, None) when NAME is set and there, else (None, why not).

    The environment first, then ~/.wii-paths.json: an environment value that
    is not a path here (devkitPro's installer sets DEVKITPRO=/opt/devkitpro,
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
    return unittest.skipIf(why, "; ".join(why) + " (environment or ~/.wii-paths.json, tools/wii_paths.py)")
