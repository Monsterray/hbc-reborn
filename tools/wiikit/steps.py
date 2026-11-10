# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Monty Perrotti (wii-bench)
"""The kit's own steps. A project adds more with @step (see wiikit.registry.step).

Features a target can have, which a step can need:
  input   a scripted controller (Dolphin: press, hold, release, stick; a real Wii: press only,
          through hbc.py key, which needs HBC or an app with hbc-reborn's agent)
  argv    arguments passed to the app (a real Wii, through hbc.py run; Dolphin cannot)
  sd      files put on the SD card before boot (Dolphin's synced SD folder)
  files   files fetched from the console after the run (Dolphin's SD and NAND; a Wii's SD)
  report  run.report: a DOL that reloads IOS, its sd:/ report fetched (a real Wii only)
  screen  run.screenshot: a PNG of the TV (a real Wii, hbc.py screen; Dolphin: not yet)
  originals  run.require_originals, run.restore_originals (a real Wii only)
Wii steps are in wiikit/wii_steps.py; docs/instruments-wii.md.
"""
import pathlib
import re
import shutil
import time

from .inputs import BUTTONS
from .registry import StepFailed, step


@step()
def boot(run, image, args=()):
    """Copy IMAGE (.dol, .elf, .wad) into the record and start it, with ARGS as argv."""
    image = pathlib.Path(run.project, image) if not pathlib.Path(image).is_absolute() else pathlib.Path(image)
    if not image.is_file():
        raise StepFailed(f"no {image}: build it first")
    if args and "argv" not in run.target.features:
        from .registry import NotSupported
        raise NotSupported(f"the {run.target.name} target cannot pass argv to an app")
    run.target.boot(run.record.keep_image(image), list(args))


@step()
def expect(run, pattern, within=30):
    """Wait up to WITHIN seconds for PATTERN (a regex) in the app's output, after the last
    match; return the match. Sequential expects therefore check an order."""
    return run.wait_for(pattern, within)


@step()
def wait_exit(run, within=60):
    """Wait up to WITHIN seconds until the app ends (Dolphin: the process exits; a Wii: hbc.py
    run ends because the app returned to the loader). Output is still read and checked on the
    way, and what the app printed last is kept; fail if it is still running."""
    end = time.monotonic() + within
    while run.target.alive():
        if time.monotonic() > end:
            raise StepFailed(f"the app was still running after {within} s; last lines:\n{run.tail()}")
        run.poll()
        time.sleep(0.1)
    run.poll()


@step()
def refuse(run, pattern):
    """From now on, fail the run as soon as PATTERN appears in the output."""
    run.refusals.append(re.compile(pattern))


@step()
def wait(run, seconds):
    """Let SECONDS pass, still watching for faults and refused patterns."""
    run.idle(seconds)


@step(needs=("input",))
def press(run, button, hold=0.2):
    """Press BUTTON for HOLD seconds, then let go. Names: wiikit.inputs.BUTTONS."""
    _check(button)
    if hasattr(run.target, "tap"):          # a real Wii: one tap, HOLD is the agent's
        run.target.tap(button)
        run.idle(0.15)
        return
    run.target.buttons(add=button)
    run.idle(hold)
    run.target.buttons(remove=button)
    run.idle(0.15)


@step(needs=("input",))
def hold(run, button):
    """Hold BUTTON down until run.release(BUTTON)."""
    _check(button)
    run.target.buttons(add=button)


@step(needs=("input",))
def release(run, button):
    """Let go of BUTTON."""
    _check(button)
    run.target.buttons(remove=button)


@step(needs=("input",))
def stick(run, x, y):
    """Move the stick (and the Wii Remote pointer) to X, Y in -1..1; it stays there."""
    run.target.stick(float(x), float(y))


@step(needs=("sd",))
def sd(run, folder, to=""):
    """Before boot: copy FOLDER onto the SD card (under TO)."""
    run.target.sd(pathlib.Path(run.project, folder), to)


@step(needs=("files",))
def collect(run, path, name=None):
    """After the app wrote it: copy PATH ("sd:/...", or "nand:/..." on Dolphin) into the
    record, as NAME."""
    dest = run.record.dir / (name or pathlib.PurePosixPath(path.split(":", 1)[-1]).name)
    run.target.fetch(path, dest)
    run.record.artifact(name or dest.name, dest)
    return None


@step()
def artifact(run, name, path):
    """Copy a file the scenario made on the PC (a picture, a table) into the record."""
    dest = run.record.dir / name
    shutil.copy2(pathlib.Path(run.project, path), dest)
    run.record.artifact(name, dest)


@step()
def note(run, text):
    """Write TEXT into run.json's steps, for whoever reads the record."""


def _check(button):
    if button not in BUTTONS:
        raise StepFailed(f"no button {button!r}; buttons: {', '.join(BUTTONS)}")


from . import wii_steps  # noqa: E402,F401  (registers report, screenshot and the originals steps)
