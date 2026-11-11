# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Monty Perrotti (wii-bench)
"""Read-only hardware probes for a bench Wii: run.ios_slots, run.nand_snapshot, run.nand_unchanged.

Moved into the kit from d2x-cios/tests/wii/umsbench (the --slots flag) and priiloader-reborn/
tests/wii/nand_state and installer/run.py (same author). The probes are small DOLs in this
repository's probes/ folder (ios_slots, nand_snapshot); each writes a text report under
sd:/wiikit/ that run.report fetches. They change nothing on the Wii but that file. Docs:
docs/instruments-hw.md.

These register themselves when this module is imported (wiikit.steps imports it at its end).
"""
import fnmatch
import json
import pathlib
import re
import sys

from .registry import Abort, NotSupported, StepFailed, step

IOS_SLOTS_IMAGE = "probes/ios_slots/ios_slots.dol"
NAND_SNAPSHOT_IMAGE = "probes/nand_snapshot/nand_snapshot.dol"
SYSTEM_MENU = "0000000100000002"
_NAME = re.compile(r"[A-Za-z0-9_-]{1,40}\Z")
_TITLE = re.compile(r"[0-9a-fA-F]{16}\Z")
_SLOT = re.compile(r"^IOS(\d+) v(\d+)(?: (.*))?$")
_KINDS = ("title", "content", "dir", "subdir", "file")


def probe_image(image, default):
    """IMAGE as given, or when None the probe DOL DEFAULT ("probes/...") in the wii-bench checkout
    (wii_paths.wii_bench_repo: $WII_BENCH_REPO, else the sibling checkout): adopt.py does not copy
    probes/ into a project. NotSupported, with the way out, when there is no checkout or no DOL."""
    if image is not None:
        return image
    here = str(pathlib.Path(__file__).resolve().parents[1])
    if here not in sys.path:
        sys.path.insert(0, here)
    try:
        import wii_paths
        path = wii_paths.wii_bench_repo() / default
    except ImportError:
        raise NotSupported("the probe images live in wii-bench: pass image=, or add wii_paths.py "
                           "beside wii_run.py")
    except wii_paths.NotFound as e:
        raise NotSupported(f"the probe image {default} is in the wii-bench repository, not in "
                           f"this project: {e}")
    if not path.is_file():
        raise NotSupported(f"{path} is not built: make -C {path.parents[1]} (or pass image=)")
    return str(path)


# ---- parsing (pure: tested on sample reports) -------------------------------------------------
def parse_ios_slots(text):
    """{slot: {"version", "kind", and for a cIOS "base", "name", "ver"}} from an ios_slots report.
    kind is "cios" (identity block read), "stock" (no identity block) or "unreadable" (the
    identity could not be read; the version is still the ES one)."""
    slots = {}
    for line in text.splitlines():
        m = _SLOT.match(line.strip())
        if not m:
            continue
        slot, version, rest = int(m.group(1)), int(m.group(2)), (m.group(3) or "").strip()
        info = {"version": version}
        if rest.startswith("base="):
            b = re.match(r"base=(\d+) name=(.*?) ver=(.*)$", rest)
            if not b:
                raise StepFailed(f"ios_slots: cannot read the line {line!r}")
            info.update(kind="cios", base=int(b.group(1)), name=b.group(2), ver=b.group(3))
        elif rest == "stock":
            info["kind"] = "stock"
        elif rest.startswith("identity=unreadable"):
            info["kind"] = "unreadable"
            err = re.search(r"err=(-?\d+)", rest)
            if err:
                info["err"] = int(err.group(1))
        else:
            raise StepFailed(f"ios_slots: cannot read the line {line!r}")
        slots[slot] = info
    return slots


def parse_snapshot(text):
    """{key: {field: value}} from a nand_snapshot report. A key is KIND:ID, for example
    title:0000000100000002, content:0000000100000002/0, dir:/tmp, file:/tmp/x. Lines of another
    kind (the header, RESULT) are not entries."""
    entries = {}
    for line in text.splitlines():
        parts = line.split()
        if len(parts) < 2 or parts[0] not in _KINDS:
            continue
        key = f"{parts[0]}:{parts[1]}"
        fields = dict(p.split("=", 1) for p in parts[2:] if "=" in p)
        if key in entries:
            raise StepFailed(f"nand snapshot: {key} appears twice")
        entries[key] = fields
    return entries


def differences(before, after):
    """[(key, text)] for every entry added, removed or changed from BEFORE to AFTER (both the
    dicts parse_snapshot returns), sorted by key."""
    out = []
    for key in sorted(set(before) | set(after)):
        if key not in before:
            out.append((key, "added: " + _fields(after[key])))
        elif key not in after:
            out.append((key, "removed (was " + _fields(before[key]) + ")"))
        elif before[key] != after[key]:
            names = sorted(set(before[key]) | set(after[key]))
            out.append((key, "changed: " + ", ".join(
                f"{n} {before[key].get(n, '-')} -> {after[key].get(n, '-')}"
                for n in names if before[key].get(n) != after[key].get(n))))
    return out


def _fields(fields):
    return " ".join(f"{k}={v}" for k, v in fields.items()) or "(no fields)"


def _snapshot_text(run, snap):
    """SNAP is a report's text (what run.nand_snapshot returns), or the path of a saved one
    (relative to the record, then to the project)."""
    snap = str(snap)
    if "\n" not in snap:
        for base in (run.record.dir, pathlib.Path(run.project)):
            p = pathlib.Path(base, snap)
            if p.is_file():
                return p.read_text(errors="replace")
        raise Abort(f"no snapshot file {snap}: pass the text run.nand_snapshot returned")
    return snap


def _check_complete(label, text, entries):
    if not re.search(r"^RESULT ok", text, re.M) or not entries:
        raise StepFailed(f"the {label} snapshot is not a complete report (no 'RESULT ok' or no entries)")


# ---- steps ------------------------------------------------------------------------------------
@step(needs=("report",), writes=("sd",))
def ios_slots(run, name="ios_slots", image=None, within=90):
    """Run the ios_slots probe (read only: it never reloads IOS) and return {slot: info} for
    every installed IOS 200-255: info has "version" (the TMD's), "kind" ("cios", "stock" or
    "unreadable") and, for a cIOS, "base", "name" and "ver". The report text and the slots as
    JSON go into the record as NAME.txt and NAME.json: give each call its own NAME to keep a
    before and an after."""
    if not _NAME.match(name):
        raise Abort(f"{name!r}: a plain name (letters, digits, - and _)")
    image = probe_image(image, IOS_SLOTS_IMAGE)
    text = run.report(image, "sd:/wiikit/ios_slots.txt", within=within)
    slots = parse_ios_slots(text)
    if not slots:
        raise StepFailed("ios_slots: the report lists no installed IOS (an empty 200-255 range?)")
    run.record.keep(name + ".txt", text.encode())
    run.record.keep(name + ".json", json.dumps({str(k): v for k, v in sorted(slots.items())}, indent=2).encode() + b"\n")
    return slots


@step(needs=("report",), writes=("sd",))
def nand_snapshot(run, name, titles=(SYSTEM_MENU,), folders=("/tmp",), image=None,
                  within=180):
    """Run the nand_snapshot probe: read only, no IOS patch, so it sees only what ES and ISFS
    show an ordinary homebrew (docs/instruments-hw.md). TITLES: 16-digit hex title ids (their
    TMD through ES, and each content file's SHA-1 where ISFS allows reading it), or "all" (every
    installed title and its version). FOLDERS: NAND folders to list, with each file's size and
    SHA-1. Keeps the report as artifact nand_NAME.txt and returns its text, for nand_unchanged."""
    if not _NAME.match(name):
        raise Abort(f"{name!r}: a plain name (letters, digits, - and _)")
    if isinstance(titles, str):
        titles = (titles,)
    if isinstance(folders, str):
        folders = (folders,)
    if "all" in titles and len(titles) != 1:
        raise Abort("titles: 'all' stands alone")
    for t in titles:
        if t != "all" and not _TITLE.match(t):
            raise Abort(f"title {t!r}: 16 hex digits, or 'all'")
    for f in folders:
        if not f.startswith("/") or ".." in f.split("/") or re.search(r"[,\s*?]", f):
            raise Abort(f"folder {f!r}: an absolute NAND path, no comma, space, wildcard or '..'")
    image = probe_image(image, NAND_SNAPSHOT_IMAGE)
    path = f"sd:/wiikit/nand_snapshot_{name}.txt"
    args = [f"--titles={','.join(titles)}", f"--folders={','.join(folders)}", f"--out={path}"]
    text = run.report(image, path, args=args, within=within, fail=r"^RESULT (?!ok)")
    run.record.keep(f"nand_{name}.txt", text.encode())
    return text


@step()
def nand_unchanged(run, before, after, allow=()):
    """Compare two snapshots (the text run.nand_snapshot returned, or a saved file) and FAIL on
    any entry added, removed or changed. ALLOW is a list of patterns (fnmatch) on entry keys,
    such as "file:/tmp/*", "dir:/tmp" or "title:0000000100000002"; a difference whose key
    matches one is let through. Returns the allowed differences as [(key, text)]."""
    if isinstance(allow, str):
        allow = (allow,)
    a, b = _snapshot_text(run, before), _snapshot_text(run, after)
    ea, eb = parse_snapshot(a), parse_snapshot(b)
    _check_complete("before", a, ea)
    _check_complete("after", b, eb)
    diffs = differences(ea, eb)
    bad = [(k, t) for k, t in diffs if not any(fnmatch.fnmatchcase(k, p) for p in allow)]
    ok = [(k, t) for k, t in diffs if (k, t) not in bad]
    if ok:
        run.record.keep("nand_allowed_changes.txt", "".join(f"{k}: {t}\n" for k, t in ok).encode())
    if bad:
        shown = "\n".join(f"    {k}: {t}" for k, t in bad[:20])
        more = f"\n    ... and {len(bad) - 20} more" if len(bad) > 20 else ""
        raise StepFailed(f"the NAND changed in {len(bad)} place(s) not allowed:\n{shown}{more}")
    return ok

