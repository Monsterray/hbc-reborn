#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Monty Perrotti (wii-bench)
"""Where the shared Wii tools are on this workstation, without hard-coded paths.

Every project finds hbc-reborn, the bench queue, Dolphin and the capture card's
tool the same way: an environment variable first, then this workstation's file,
then a default that works on any workstation (a checkout next to this one, the
program on PATH, a standard install). Never write a path of your own PC into a
project.

The file is ~/.wii-tools.env: `NAME=path` lines, `#` comment lines, blank lines;
an `export ` prefix and quotes around the value are allowed. It lives in the
user's home, outside every project, and bash reads it too (wii_paths.sh).
  WII_TOOLS_FILE   names another file (then only that one is read)
  ~/wii-tools.env  is read when ~/.wii-tools.env does not exist
  ~/.wii-paths.json (WII_PATHS_FILE) is the old format: still read, lowest
                   priority; `check` says it is deprecated while it holds a name
                   the file lacks, and `setup --write` moves every such name

| Name        | What it names                          | Default                                                      |
| ----------- | -------------------------------------- | ------------------------------------------------------------ |
| DEVKITPRO   | the devkitPro folder                   | /opt/devkitpro if it exists (a folder that is not there is   |
|             |                                        | ignored wherever it is set)                                  |
| HBC_REBORN  | an hbc-reborn checkout                 | ../hbc-reborn beside this project                            |
| HBC_PY      | hbc-reborn's tools/hbc.py              | the project's own tools/hbc.py (hbc-reborn itself), deps/    |
|             |                                        | hbc-reborn, $HBC_REBORN, then ../hbc-reborn (docs/maintaining.md, Paths)  |
| WII_BENCH   | the bench queue's wiibench.py          | the workstation's shim: $WII_BENCH_HOME/wiibench.py, else    |
|             |                                        | C:/tools/wii-bench (Windows) or ~/.wii-bench, + /wiibench.py |
| DOLPHIN     | the Dolphin executable                 | PATH (Dolphin, dolphin-emu), then the standard install       |
| WIICAP      | the capture card's wiicap.py           | none: capture is skipped when unset                          |
| PYTHON      | the Python for a project's scripts     | the Python running this file                                 |
| WII_IP      | the address of a Wii (not a path)      | none                                                         |
| FFMPEG      | the ffmpeg executable                  | PATH                                                         |

A project's own names (GAME_LIBRARY, CHDMAN, ...) may live in the same file;
`get()` returns them too.

PYTHON is for shell scripts that need a Python with packages (Pillow, say)
where `python` is not on PATH, as in devkitPro's MSYS2 shell. Any Python can
ask: `PYTHON=$(py tools/wii_paths.py python)` on Windows (`py` is the Python
launcher, on PATH even there), `python3 tools/wii_paths.py python` elsewhere.

Usage from Python:
    import wii_paths
    subprocess.run([sys.executable, str(wii_paths.hbc_py()), "status"])
    ip = wii_paths.get("WII_IP")          # a str or None: environment, then the file, then default

From a shell or a Makefile:
    python tools/wii_paths.py hbc_py      # prints the path, or exits 1 with the reason
    python tools/wii_paths.py --all       # every name, found or not
    python tools/wii_paths.py check --need DOLPHIN,PYTHON   # a table; exit 1 if one is missing
    python tools/wii_paths.py setup --write DOLPHIN=/path   # find tools, add the missing lines

This file comes from the wii-bench kit (template/tools/wii_paths.py). Fix it
there and copy it back, so every project stays the same.
"""

import argparse
import glob
import os
import pathlib
import platform
import re
import shutil
import sys

# This file sits in <project>/tools/; the project root is one level up.
PROJECT = pathlib.Path(__file__).resolve().parents[1]


class NotFound(Exception):
    """A tool is not on this workstation; the message says how to point at it."""


def _home():
    """The user's home folder, or None.

    devkitPro's MSYS2 login shell clears USERPROFILE, and then Path.home() fails
    on Windows; the shell API still knows the profile folder."""
    try:
        return pathlib.Path.home()
    except RuntimeError:
        pass
    if os.name == "nt":
        import ctypes
        buf = ctypes.create_unicode_buffer(1024)
        if ctypes.windll.shell32.SHGetFolderPathW(None, 0x28, None, 0, buf) == 0:  # CSIDL_PROFILE
            return pathlib.Path(buf.value)
    return None


def tools_file():
    """The env-style file to read and to write, or None without a home folder.

    $WII_TOOLS_FILE, else ~/.wii-tools.env, else ~/wii-tools.env when only that exists."""
    p = os.environ.get("WII_TOOLS_FILE", "").strip()
    if p:
        return pathlib.Path(p).expanduser()
    home = _home()
    if home is None:
        return None
    dot, alias = home / ".wii-tools.env", home / "wii-tools.env"
    return alias if not dot.exists() and alias.exists() else dot


def json_file():
    """The old settings file: $WII_PATHS_FILE, else ~/.wii-paths.json (None without a home)."""
    p = os.environ.get("WII_PATHS_FILE", "").strip()
    if p:
        return pathlib.Path(p)
    home = _home()
    return None if home is None else home / ".wii-paths.json"


def parse_env(text):
    """NAME=path lines to a dict. Blank and # lines are skipped; `export ` and one pair of quotes
    around the value are dropped. There are no inline comments: the value is the rest of the line."""
    out = {}
    for line in text.lstrip("\ufeff").splitlines():
        line = line.strip()
        if not line or line.startswith("#"):
            continue
        if re.match(r"export\s", line):
            line = line[7:].lstrip()
        k, eq, v = line.partition("=")
        k, v = k.strip(), v.strip()
        if not eq or not re.fullmatch(r"[A-Za-z_][A-Za-z0-9_]*", k):
            continue
        if len(v) >= 2 and v[0] == v[-1] and v[0] in "\"'":
            v = v[1:-1]
        out[k] = v
    return out


def _file_settings():
    p = tools_file()
    try:
        return parse_env(p.read_text(encoding="utf-8")) if p else {}
    except OSError:
        return {}


def _json_settings():
    import json
    p = json_file()
    try:
        data = json.loads(p.read_text(encoding="utf-8")) if p else {}
    except (OSError, ValueError):
        return {}
    return {str(k): str(v) for k, v in data.items()} if isinstance(data, dict) else {}


def user_settings():
    """This workstation's answers, for tools not on PATH: the env-style file over the old JSON.

    {"DOLPHIN": "D:/emu/Dolphin/Dolphin.exe"}. It lives in the user's home, outside
    every project; an environment variable of the same name wins over it."""
    return {**_json_settings(), **_file_settings()}


def _usable(name, v):
    """A DEVKITPRO whose folder is not there (a login shell's stale /opt/devkitpro) is no answer."""
    return bool(v) and (name != "DEVKITPRO" or os.path.isdir(v))


def _source(name):
    """Where a name is set: "env", "file", "json", or None."""
    for src, values in (("env", os.environ), ("file", _file_settings()), ("json", _json_settings())):
        if _usable(name, values.get(name, "").strip()):
            return src
    return None


def get(name, default=None):
    """A setting by name: the environment, then the file, else `default`. A str or None.

    Works for the kit's names and for a project's own. The derived defaults (sibling
    checkout, PATH, standard install) belong to the functions below, not to get()."""
    src = _source(name)
    if src == "env":
        return os.environ[name].strip()
    if src == "file":
        return _file_settings()[name].strip()
    if src == "json":
        return _json_settings()[name].strip()
    return default


def _env_path(name):
    v = get(name)
    return pathlib.Path(v).expanduser() if v else None


def _own_hbc_checkout():
    """This project, when it is hbc-reborn itself: tools/hbc.py and sdk/hbc_agent both exist."""
    if (PROJECT / "tools" / "hbc.py").is_file() and (PROJECT / "sdk" / "hbc_agent").exists():
        return PROJECT
    return None


def hbc_reborn():
    """The hbc-reborn checkout, in the order hbc_py() uses: $HBC_PY's checkout, this project when it
    is hbc-reborn, a submodule at deps/hbc-reborn, $HBC_REBORN, else ../hbc-reborn beside this project
    (or beside a folder that holds it: wii-bench's own template/ finds the one beside wii-bench)."""
    py = _env_path("HBC_PY")
    if py and py.is_file() and py.parent.name == "tools":
        return py.parent.parent
    own = _own_hbc_checkout()
    if own:
        return own
    sub = PROJECT / "deps" / "hbc-reborn"
    if (sub / "tools" / "hbc.py").is_file():
        return sub
    p = _env_path("HBC_REBORN")
    if not p:
        near = [d.parent / "hbc-reborn" for d in (PROJECT, *PROJECT.parents) if d.parent != d]
        p = next((c for c in near if (c / "tools" / "hbc.py").is_file()), near[0])
    if not (p / "tools" / "hbc.py").is_file():
        raise NotFound(f"no hbc-reborn checkout at {p}: clone it next to this project "
                       "(git clone https://github.com/Monsterray/hbc-reborn.git) or set HBC_REBORN")
    return p


def hbc_py():
    """hbc-reborn's PC client. First that exists: $HBC_PY (the environment, then the tools file),
    this project's own tools/hbc.py (when the project is hbc-reborn), a submodule at
    deps/hbc-reborn, $HBC_REBORN/tools/hbc.py, the sibling checkout ../hbc-reborn."""
    p = _env_path("HBC_PY")
    if p:
        if not p.is_file():
            raise NotFound(f"HBC_PY={p} does not exist")
        return p
    own = _own_hbc_checkout()
    if own:
        return own / "tools" / "hbc.py"
    sub = PROJECT / "deps" / "hbc-reborn" / "tools" / "hbc.py"
    if sub.is_file():
        return sub
    return hbc_reborn() / "tools" / "hbc.py"


def wii_bench_repo():
    """The wii-bench checkout (it holds probes/, which adopt.py does not copy): $WII_BENCH_REPO,
    this project when it is wii-bench itself (a probes/ folder beside template/), else
    ../wii-bench beside this project or a folder that holds it."""
    p = _env_path("WII_BENCH_REPO")
    if p:
        if not (p / "probes").is_dir():
            raise NotFound(f"WII_BENCH_REPO={p} has no probes/ folder")
        return p
    if (PROJECT / "probes").is_dir() and (PROJECT / "template").is_dir():
        return PROJECT
    if (PROJECT.parent / "probes").is_dir() and (PROJECT.parent / "template").is_dir():
        return PROJECT.parent
    near = [d.parent / "wii-bench" for d in (PROJECT, *PROJECT.parents) if d.parent != d]
    found = next((c for c in near if (c / "probes").is_dir()), None)
    if not found:
        raise NotFound(f"no wii-bench checkout at {near[0]}: clone it next to this project "
                       "or set WII_BENCH_REPO")
    return found


def bench_home():
    """The bench queue's state folder on this workstation (wiibench.py's own rule)."""
    p = _env_path("WII_BENCH_HOME")
    if p:
        return p
    if platform.system() == "Windows":
        return pathlib.Path("C:/tools/wii-bench")
    home = _home()
    if home is None:
        raise NotFound("no home folder for ~/.wii-bench: set WII_BENCH_HOME")
    return home / ".wii-bench"


def wii_bench():
    """The bench queue: $WII_BENCH, else the shim `wiibench.py setup` wrote in bench_home().

    The shim runs whichever wii-bench checkout the workstation was set up with,
    so projects never depend on where that checkout is."""
    p = _env_path("WII_BENCH") or bench_home() / "wiibench.py"
    if not p.is_file():
        raise NotFound(f"no bench queue at {p}: run `python <wii-bench>/bench/wiibench.py setup` "
                       "on this workstation, or set WII_BENCH to wiibench.py")
    return p


def dolphin():
    """The Dolphin executable: $DOLPHIN, else PATH, else the standard install."""
    p = _env_path("DOLPHIN")
    if p:
        if not p.exists():
            raise NotFound(f"DOLPHIN={p} does not exist")
        return p
    for name in ("Dolphin", "dolphin-emu"):
        found = shutil.which(name)
        if found:
            return pathlib.Path(found)
    standard = {
        "Windows": [pathlib.Path(os.environ.get("ProgramFiles", "C:/Program Files")) / "Dolphin" / "Dolphin.exe"],
        "Darwin": [pathlib.Path("/Applications/Dolphin.app/Contents/MacOS/Dolphin")],
        "Linux": [pathlib.Path("/usr/bin/dolphin-emu"), pathlib.Path("/usr/local/bin/dolphin-emu")],
    }.get(platform.system(), [])
    for c in standard:
        if c.exists():
            return c
    raise NotFound("Dolphin not found: put it on PATH or set DOLPHIN to the executable")


def wiicap():
    """The capture card's wiicap.py: $WIICAP. There is no default; callers skip capture."""
    p = _env_path("WIICAP")
    if not p:
        raise NotFound("WIICAP is not set: no capture card on this workstation")
    if not p.is_file():
        raise NotFound(f"WIICAP={p} does not exist")
    return p


def python():
    """The Python for a project's scripts: $PYTHON, else the Python running this file."""
    p = _env_path("PYTHON")
    if p:
        if not p.is_file():
            raise NotFound(f"PYTHON={p} does not exist")
        return p
    return pathlib.Path(sys.executable)


def devkitpro():
    """The devkitPro folder: $DEVKITPRO (if it exists), else /opt/devkitpro."""
    v = get("DEVKITPRO")
    if v:
        return pathlib.Path(v).expanduser()
    if os.path.isdir("/opt/devkitpro"):
        return pathlib.Path("/opt/devkitpro")
    raise NotFound("devkitPro not found: install it, or set DEVKITPRO to its folder")


def ffmpeg():
    """The ffmpeg executable: $FFMPEG, else PATH."""
    p = _env_path("FFMPEG")
    if p:
        if not p.exists():
            raise NotFound(f"FFMPEG={p} does not exist")
        return p
    found = shutil.which("ffmpeg")
    if not found:
        raise NotFound("ffmpeg not found: put it on PATH or set FFMPEG to the executable")
    return pathlib.Path(found)


def wii_ip():
    """The address of a Wii: $WII_IP. Not a path, and there is no default."""
    v = get("WII_IP")
    if not v:
        raise NotFound("WII_IP is not set: name the Wii's address in the environment or the file")
    return v


NAMES = {"hbc_reborn": hbc_reborn, "hbc_py": hbc_py, "bench_home": bench_home,
         "wii_bench": wii_bench, "wii_bench_repo": wii_bench_repo, "dolphin": dolphin, "wiicap": wiicap, "python": python,
         "devkitpro": devkitpro, "ffmpeg": ffmpeg, "wii_ip": wii_ip}

# The names `check` lists and `setup` looks for, in this order.
KIT_NAMES = ("DEVKITPRO", "PYTHON", "DOLPHIN", "WII_BENCH", "WIICAP", "HBC_PY", "HBC_REBORN",
             "WII_IP", "FFMPEG")
NOT_A_PATH = ("WII_IP",)


def _is_path(name, value):
    """Whether `value` should be an existing file or folder. A project's own name counts as a path
    when its value has a slash; a bare word or an address is left alone."""
    return name not in NOT_A_PATH and (name in KIT_NAMES or "/" in value or "\\" in value)


def _resolve(name):
    """(value, source) for a name: source is env, file, json, default, or None when nothing is found."""
    src = _source(name)
    if src:
        return get(name), src
    fn = NAMES.get(name.lower())
    if fn:
        try:
            return str(fn()), "default"
        except NotFound:
            pass
    return None, None


def _present(name, value):
    return bool(value) and (not _is_path(name, value) or os.path.exists(os.path.expanduser(value)))


def check(need=()):
    """Print every kit name with its value, source and whether it exists. 1 if a needed name is not."""
    f = tools_file()
    print(f"file: {f if f and f.is_file() else 'none'}")
    if set(_json_settings()) - set(_file_settings()):  # an answer only the old file has
        print(f"note: {json_file()} is deprecated; run `setup --write` to move to ~/.wii-tools.env",
              file=sys.stderr)
    print(f"{'NAME':11} {'SOURCE':8} {'EXISTS':6} VALUE")
    for name in KIT_NAMES:
        value, src = _resolve(name)
        ok = _present(name, value)
        print(f"{name:11} {src or '-':8} {('yes' if ok else 'NO') if value else '-':6} {value or ''}")
    bad = [n for n in need if not _present(n, _resolve(n)[0])]
    for n in bad:
        print(f"{n} is missing: set it in the environment or in {tools_file() or '~/.wii-tools.env'} "
              "(python tools/wii_paths.py setup)", file=sys.stderr)
    return 1 if bad else 0


def _search(name):
    """Look for a tool where installs usually are: PATH, then folders named by environment variables."""
    roots = [os.environ.get(k) for k in ("ProgramFiles", "ProgramW6432", "ProgramFiles(x86)", "LOCALAPPDATA")]
    roots = [r for r in dict.fromkeys(roots) if r]

    def under(*patterns):
        for r in roots:
            for pat in patterns:
                hits = sorted(glob.glob(os.path.join(glob.escape(r), pat)))
                if hits:
                    return hits[0]

    if name == "PYTHON":
        return sys.executable
    if name == "DOLPHIN":
        found = shutil.which("Dolphin") or shutil.which("dolphin-emu")
        return found or under("Dolphin*/Dolphin.exe", "Programs/Dolphin*/Dolphin.exe")
    if name == "FFMPEG":
        return shutil.which("ffmpeg") or under("ffmpeg*/bin/ffmpeg.exe", "Programs/ffmpeg*/bin/ffmpeg.exe")
    if name == "DEVKITPRO":
        drive = os.environ.get("SystemDrive", "")
        for c in ("/opt/devkitpro", drive + "/devkitPro" if drive else ""):
            if c and os.path.isdir(c):
                return c
    return None


def setup(assignments=(), write=False):
    """Find the kit's unset tools and print them; with write, add only the lines the file lacks."""
    have = _file_settings()
    wanted = {}
    for a in assignments:
        k, eq, v = a.partition("=")
        k = k.strip()
        if not eq or not re.fullmatch(r"[A-Za-z_][A-Za-z0-9_]*", k):
            print(f"not NAME=VALUE: {a}", file=sys.stderr)
            return 2
        wanted[k] = v.strip()
    for name in KIT_NAMES:
        if name in wanted or _source(name) in ("env", "file"):
            continue
        value, src = _resolve(name)
        if src == "json":  # the old file's answer moves over
            wanted[name] = value
            print(f"moved    {name} = {value} (from {json_file()})")
            continue
        found = _search(name)
        if found:
            wanted[name] = found.replace("\\", "/")
            print(f"found    {name} = {wanted[name]}")
        else:
            print(f"default  {name} = {value}" if value else f"missing  {name}")
    for name, value in _json_settings().items():  # the project's own names in the old file move too
        if name not in wanted and _source(name) == "json":
            wanted[name] = get(name)
            print(f"moved    {name} = {wanted[name]} (from {json_file()})")
    lines = []
    for k, v in wanted.items():
        if k in have:
            print(f"kept     {k} (the file already sets it: {have[k]})")
        else:
            lines.append(f"{k}={v}")
    f = tools_file()
    if not write:
        print(f"{len(lines)} line(s) to add to {f}; run again with --write to add them")
        return 0
    if f is None:
        print("no home folder: set WII_TOOLS_FILE", file=sys.stderr)
        return 1
    if lines:
        old = f.read_bytes() if f.is_file() else b""
        if old and not old.endswith(b"\n"):
            old += b"\n"
        f.parent.mkdir(parents=True, exist_ok=True)
        f.write_bytes(old + "".join(l + "\n" for l in lines).encode("utf-8"))
    print(f"{f}: {len(lines)} line(s) added")
    return 0


def main(argv=None):
    ap = argparse.ArgumentParser(
        description="Print where a shared Wii tool is on this workstation (see the table in this file), "
                    "or run `check` (a table of every name) or `setup` (find tools, write the file).",
        epilog="Examples: wii_paths.py dolphin | wii_paths.py check --need DOLPHIN,PYTHON | "
               "wii_paths.py setup --write WII_IP=192.0.2.10. "
               "Exit 0 with the path on stdout; exit 1 with the reason on stderr when it is missing.")
    ap.add_argument("name", nargs="?", help="a tool (" + ", ".join(sorted(NAMES)) + "), a name set in the "
                    "file, or the command check / setup")
    ap.add_argument("assign", nargs="*", metavar="NAME=VALUE", help="setup: lines to add as given")
    ap.add_argument("--all", action="store_true", help="print every name, found or not")
    ap.add_argument("--need", default="", metavar="A,B", help="check: exit 1 if one of these is missing")
    ap.add_argument("--write", action="store_true", help="setup: add the missing lines to the file")
    a = ap.parse_args(argv)
    if a.name == "check":
        return check([n.strip() for n in a.need.split(",") if n.strip()])
    if a.name == "setup":
        return setup(a.assign, a.write)
    if a.assign:
        ap.error("NAME=VALUE is for setup")
    if a.all:
        for n in sorted(NAMES):
            try:
                print(f"{n:11} {NAMES[n]()}")
            except NotFound as e:
                print(f"{n:11} missing: {e}")
        return 0
    if not a.name:
        ap.error("give a name or --all")
    try:
        if a.name.lower() in NAMES:
            print(NAMES[a.name.lower()]())
        elif get(a.name):
            print(get(a.name))
        else:
            raise NotFound(f"{a.name} is not set in the environment or {tools_file()}")
    except NotFound as e:
        print(e, file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
