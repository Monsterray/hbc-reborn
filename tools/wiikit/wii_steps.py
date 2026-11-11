# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Monty Perrotti (wii-bench)
"""Steps for a bench Wii: report, screenshot, crash_report, require_originals, restore_originals.

Moved into the kit from d2x-cios/tests/wii/umsbench.py and sdbench.py, priiloader-reborn/tests/
wii/nand_state/run.py (the report step), bootmii-reborn/tools/reborn_tools.py and tools/bench/
bench_stage.py (the originals guard) (same author). Each needs a target feature, so on Dolphin
a scenario that uses one is a SKIP: report, originals (the Wii target) and screen (Wii target;
Dolphin has no screenshot step). Docs: docs/instruments-wii.md.

These register themselves when wiikit.steps is imported.
"""
import pathlib
import re

from . import originals
from .registry import Abort, StepFailed, step


@step(needs=("report",), writes=("sd",))
def report(run, image, path, ok=r"^RESULT ok", fail=r"^RESULT (?!ok)|error=", within=180, args=(),
           artifact=None):
    """Send IMAGE (a DOL that may reload IOS, which drops the network) with ARGS, wait up to
    WITHIN seconds for HBC to answer again, fetch the report the app saved at PATH ("sd:/..."),
    keep it in the record and return its text. PASS when OK (a regex, matched per line) matches;
    FAIL, with the report's last lines, when FAIL matches (checked first; None switches it off)
    or OK is missing. The old report is deleted first (the named file only). The record keeps it
    as ARTIFACT (default: the file's name, then -2, -3 ... when a run fetches the same path
    again)."""
    image = run.path(image, "build it first")
    local = run.target.report(image, path, list(args), within)
    # a copy of its own: the next fetch of the same path reuses the local file
    name = run.record.keep(artifact or local.name, local)
    text = (run.record.dir / name).read_text(errors="replace")
    last = "\n".join("    " + l for l in text.rstrip().splitlines()[-8:]) or "    (empty)"
    if fail and (m := re.search(fail, text, re.M)):
        raise StepFailed(f"{path}: the report matches {fail!r} ({m.group(0).strip()}); last lines:\n{last}")
    if not re.search(ok, text, re.M):
        raise StepFailed(f"{path}: the report has no {ok!r}; last lines:\n{last}")
    return text


@step(needs=("screen",))
def screenshot(run, name="screen.png"):
    """Save a PNG of what the TV shows into the record, as NAME; return its path. A real Wii
    through `hbc.py screen`: needs HBC itself or an app built with hbc-reborn's agent."""
    if not name.lower().endswith(".png") or pathlib.PurePath(name).name != name:
        raise Abort(f"{name!r}: a plain file name ending in .png")
    dest = run.record.dir / name
    run.target.screenshot(dest)
    run.record.artifact(name, dest)
    return dest


@step(needs=("crash",))
def crash_report(run):
    """HBC's crash report for the app that ran last, or None when there is none. Saved in the
    record as crash.json (`hbc.py crash --json`), and as crash.txt with names and source lines
    (`crash --elf`) when the app's .elf is beside the DOL that was booted or sent. Needs the
    Wii back in HBC: an agent app that still runs cannot be asked. `hbc.py run` and `run.send`
    clear the old report first, so this one is the app's own. A run whose `hbc.py run` exits 3
    has it saved already (the record's finish)."""
    return run.target.fetch_crash()


def _manifest(run, manifest):
    path = run.path(manifest)
    try:
        return path, originals.load(path)
    except originals.ManifestError as e:
        raise Abort(str(e))


@step(needs=("originals",))
def require_originals(run, manifest, restore_at_end=False):
    """Refuse the run (ERROR) unless every sd:/ file the MANIFEST lists has its SHA-256 (see
    wiikit.originals for the file). With RESTORE_AT_END, whatever happens afterwards, FAIL
    or ERROR included, the files are put back when the run finishes. Reads only."""
    path, files = _manifest(run, manifest)
    bad = originals.differing(run.target.sd_io(), files)
    if bad:
        raise Abort("refusing to run: not the originals: " + originals.describe(bad))
    if restore_at_end:
        run.target.restore_at_finish(path)


@step(needs=("originals",), writes=("sd",))
def restore_originals(run, manifest, at_end=False):
    """Put back every sd:/ file of the MANIFEST whose hash differs, from the manifest's local
    copies; return the paths put back. With AT_END, do nothing now and do it when the run
    finishes, after any verdict. Writes only the listed files, so no sd_writes option."""
    path, files = _manifest(run, manifest)
    if at_end:
        run.target.restore_at_finish(path)
        return []
    try:
        return originals.restore(run.target.sd_io(), files, run.project)
    except originals.ManifestError as e:
        raise StepFailed(str(e))
