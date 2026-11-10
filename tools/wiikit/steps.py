# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Monty Perrotti (wii-bench)
"""The kit's own steps. A project adds more with @step (see wiikit.registry.step).

The features a step can need are listed in wiikit.registry.FEATURES; the methods a target
implements for them are on wiikit.registry.Target.
Wii steps are in wiikit/wii_steps.py; docs/instruments-wii.md.
"""
import pathlib
import re
import time

from .inputs import BUTTONS
from .registry import Abort, NotSupported, StepFailed, step


@step()
def boot(run, image, args=()):
    """Copy IMAGE (.dol, .elf, .wad) into the record and start it, with ARGS as argv."""
    from .session import RunStop
    if run.booted:
        raise RunStop("run.boot was called twice: a scenario boots once; make the second boot "
                      "(a crash, fatal or hang case) its own scenario")
    run.booted = True
    image = run.path(image, "build it first")
    if args and "argv" not in run.target.features:
        raise NotSupported(f"the {run.target.name} target cannot pass argv to an app")
    run.target.boot(run.record.keep_image(image), list(args))


@step()
def expect(run, pattern, within=30):
    """Wait up to WITHIN seconds for PATTERN (a regex) in the app's output, after the last
    match; return the match. Sequential expects therefore check an order."""
    return run._match(pattern, within)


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


@step(needs=("press",))
def press(run, button, hold=0.2):
    """Press BUTTON for HOLD seconds, then let go (a real Wii taps: HOLD is the agent's).
    Names: wiikit.inputs.BUTTONS."""
    _check(button)
    run.target.tap(button, hold, run.idle)
    run.idle(0.15)


@step(needs=("pad",))
def hold(run, button):
    """Hold BUTTON down until run.release(BUTTON)."""
    _check(button)
    run.target.buttons(add=button)


@step(needs=("pad",))
def release(run, button):
    """Let go of BUTTON."""
    _check(button)
    run.target.buttons(remove=button)


@step(needs=("pad",))
def stick(run, x, y):
    """Move the stick (and the Wii Remote pointer) to X, Y in -1..1; it stays there."""
    run.target.stick(float(x), float(y))


@step(needs=("sd",), writes=("sd",))
def sd(run, folder, to=""):
    """Before boot: copy FOLDER onto the SD card (under TO)."""
    run.target.sd(run.path(folder), to)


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
    """Copy a file the scenario made on the PC (a picture, a table) into the record as NAME
    (NAME-2 ... when that name is taken); return the name used."""
    return run.record.keep(name, run.path(path))


@step()
def measure(run, name, value, unit, better, min=None, max=None):
    """Record metric NAME = VALUE in UNIT; BETTER is "higher" or "lower". A repeat call with
    the same NAME adds a sample and the metric's value is the median of its samples. Fail the
    run when the final median is below MIN or above MAX (checked once, when the scenario ends, not
    per sample). Dolphin runs mark the metric functional_only."""
    run.record.metric(name, value, unit, better, min, max)


@step()
def note(run, text):
    """Write TEXT into run.json's steps, for whoever reads the record."""


def _check(button):
    if button not in BUTTONS:
        raise Abort(f"no button {button!r}; buttons: {', '.join(BUTTONS)}")


from . import wii_steps  # noqa: E402,F401  (registers report, screenshot and the originals steps)
from . import hw_steps  # noqa: E402,F401  (registers ios_slots, nand_snapshot, nand_unchanged)
from . import agent_steps  # noqa: E402,F401  (registers agent_status, agent_request, agent_exit, lastlog, send)
