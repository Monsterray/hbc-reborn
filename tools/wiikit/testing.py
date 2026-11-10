# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Monty Perrotti (wii-bench)
"""Test a plugin without Dolphin or a Wii: a scripted target, and a way to run a scenario on it.

    import wiikit.testing as testing

    def scenario(run):
        run.boot("app.dol")
        run.expect(r"fps (\\d+)")
        run.my_step()

    data = testing.run_fake(scenario, lines=["boot", "fps 60"])   # the run.json dict
    assert data["verdict"] == "PASS"

`Fake` prints the scripted lines, one per poll, and records every call into `calls`; run_fake also
returns them as data["calls"]. When the run ends it writes the same lines to `target.log` in the run
folder (data["_dir"]) and lists it as the artifact "log", as the real targets do, so a comparison
that reads files can be tested. `FakeProject.compare(a, b)` runs the registered comparisons on two
records. For two runs that must share a folder (a baseline), use one
`FakeProject`. Fake options (the keyword arguments): lines, features, forever (the app never
exits), faults (a regex: a line that matches stops the run), abort (prepare raises Abort).
"""
import pathlib
import re
import tempfile

from . import runner
from .registry import TARGETS, Abort, Scenario, Target

FEATURES = ("press", "pad", "argv", "files", "sd")      # what Fake implements, and declares


class Fake(Target):
    """A target that prints scripted output and records what the steps ask of it."""
    name = "fake"
    features = frozenset(FEATURES)

    def __init__(self, record=None, project=".", options=None, scenario=None):
        super().__init__(record, project, options or {}, scenario)
        self.chunks = list(self.opt.get("lines", []))
        self.script = list(self.chunks)
        self.calls = []                 # (method, *arguments), in order
        if "features" in self.opt:
            self.features = frozenset(self.opt["features"])
        if self.opt.get("faults"):
            self.FAULTS = re.compile(self.opt["faults"])
        if isinstance(self.opt.get("_sink"), list):
            self.opt["_sink"].append(self)

    def prepare(self):
        if self.opt.get("abort"):
            raise Abort("no fake console")

    def boot(self, image, args):
        self.calls.append(("boot", image.name, args))

    def poll(self):
        return self.chunks.pop(0) if self.chunks else ""

    def alive(self):
        return bool(self.chunks) or bool(self.opt.get("forever"))

    def stop(self):
        self.calls.append(("stop",))

    def tap(self, button, hold=0.2, wait=None):
        self.calls.append(("tap", button))

    def buttons(self, add=None, remove=None):
        self.calls.append(("buttons", add, remove))

    def stick(self, x, y):
        self.calls.append(("stick", x, y))

    def sd(self, folder, to=""):
        self.calls.append(("sd", pathlib.Path(folder).name, to))

    def fetch(self, path, dest):
        self.calls.append(("fetch", path))
        pathlib.Path(dest).write_bytes(path.encode())

    def finish(self, verdict, reason=""):
        self.calls.append(("finish", verdict))
        if self.record is not None:
            log = self.record.dir / "target.log"
            log.write_text("".join(self.script), encoding="utf-8", newline="")
            self.record.artifact("log", log)


TARGETS.setdefault("fake", Fake)        # `--on fake`, and targets=("fake",) in a scenario


class FakeProject:
    """A throwaway project: app.dol (64 bytes) plus FILES ({path: bytes or text}). `run` runs a
    scenario function on the Fake target and returns its run.json dict; records go to .runs/
    here, so a later run can use run.baseline(-1) on an earlier one. Call cleanup() (or use
    `with`) to delete it."""

    def __init__(self, files=None):
        self._tmp = tempfile.TemporaryDirectory()
        self.root = pathlib.Path(self._tmp.name)
        for path, data in {"app.dol": b"\0" * 64, **(files or {})}.items():
            dest = self.root / path
            dest.parent.mkdir(parents=True, exist_ok=True)
            dest.write_bytes(data.encode() if isinstance(data, str) else data)

    def run(self, fn, lines=(), features=None, timeout=10, writes=(), **options):
        """Run FN(run) as a scenario. LINES: what the app prints, one per poll. FEATURES: what the
        target declares (default: press, pad, argv, files, sd). WRITES: the media the scenario
        declares (@scenario writes=). OPTIONS: see the module."""
        opts = dict(options, lines=[l if l.endswith("\n") else l + "\n" for l in lines])
        if features is not None:
            opts["features"] = list(features)
        made = opts["_sink"] = []
        name = fn.__name__ if fn.__name__.isidentifier() else "scenario"
        scen = Scenario(fn, ("fake",), timeout, {"fake": opts}, self.root / "s.py", writes=writes)
        scen.name = name
        data = runner.run(scen, "fake", self.root)
        data["calls"] = made[0].calls if made else []
        return data

    def compare(self, a, b, **opts):
        """The lines every registered comparison gives for the records A (old) and B (new), as
        `wii_run.py compare` prints them: run.json dicts from `run` (they carry "_dir")."""
        from .compare import compare_all
        return compare_all(a, b, opts)

    def cleanup(self):
        self._tmp.cleanup()

    def __enter__(self):
        return self

    def __exit__(self, *exc):
        self.cleanup()


def run_fake(fn, lines=(), features=None, files=None, timeout=10, writes=(), **options):
    """Run the scenario function FN(run) once on a Fake target in a temporary project and return
    its run.json dict, with the Fake's recorded calls under "calls". FILES: project files to
    create ({path: bytes or text}). The folder is gone when this returns."""
    with FakeProject(files) as project:
        return project.run(fn, lines, features, timeout, writes, **options)
