# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Monty Perrotti (wii-bench)
"""The three plugin kinds (scenarios, steps, targets) and how scenario files are found.

A scenario file is plain Python. Importing it runs its @scenario decorators, which register
the scenarios; a project's own steps are registered the same way by any module it imports.
"""
import importlib.util
import pathlib
import sys

SCENARIOS = {}   # "file.py::name" -> Scenario
STEPS = {}       # name -> Step
TARGETS = {}     # name -> target class


class StepFailed(Exception):
    """A check in a step did not hold: the run FAILs with this message."""


class NotSupported(Exception):
    """The target cannot do this step (no controller on a real Wii, no argv in Dolphin):
    the run is reported as SKIP, not as a failure."""


class Abort(Exception):
    """The run could not be carried out (no Dolphin, no queue): exit 2, verdict ERROR."""


class Scenario:
    def __init__(self, fn, targets, timeout, options, file):
        self.fn, self.targets, self.timeout, self.options = fn, tuple(targets), timeout, options
        self.name, self.file = fn.__name__, file
        self.doc = (fn.__doc__ or "").strip()

    @property
    def id(self):
        return f"{self.file.name}::{self.name}"


def scenario(targets=("dolphin",), timeout=120, **options):
    """Register a scenario.

        @scenario(targets=("dolphin", "wii"), timeout=60, dolphin={"preset": "fast"})
        def boots(run):
            '''The first docstring line is the scenario's summary in `wii_run.py list`.'''
            run.boot("build/app.dol")
            run.expect(r"ready")

    targets: where it can run. timeout: seconds for the whole run. Other keywords are options
    per target (dolphin={...}, wii={...}); the command line can override them.
    """
    def wrap(fn):
        file = pathlib.Path(sys.modules[fn.__module__].__file__).resolve()
        s = Scenario(fn, targets, timeout, options, file)
        SCENARIOS[s.id] = s
        return fn
    return wrap


class Step:
    def __init__(self, fn, needs):
        self.fn, self.needs, self.name = fn, tuple(needs), fn.__name__
        self.doc = (fn.__doc__ or "").strip()


def step(needs=()):
    """Register a step, callable in a scenario as run.NAME(...).

        @step(needs=("input",))
        def open_menu(run, item):
            '''Press Home, then move down to ITEM.'''
            run.press("Home")
            for _ in range(item):
                run.press("Down")

    needs: features the target must have ("input", "argv", "sd", "files"); a target without
    one reports the step as not supported, so the run is a SKIP, not a FAIL.
    """
    def wrap(fn):
        STEPS[fn.__name__] = Step(fn, needs)
        return fn
    return wrap


def target(name):
    """Register a target class under NAME (`--on NAME`). See wiikit.dolphin for the methods."""
    def wrap(cls):
        cls.name = name
        TARGETS[name] = cls
        return cls
    return wrap


def load_file(path):
    """Import a scenario file (its folder goes on sys.path first, so plugins beside it can be
    imported by name) and return the scenarios it registered."""
    path = pathlib.Path(path).resolve()
    before = set(SCENARIOS)
    folder = str(path.parent)
    if folder not in sys.path:
        sys.path.insert(0, folder)
    name = "wiikit_scenario_" + "_".join(path.with_suffix("").parts[-3:]).replace("-", "_")
    spec = importlib.util.spec_from_file_location(name, path)
    mod = importlib.util.module_from_spec(spec)
    sys.modules[name] = mod
    spec.loader.exec_module(mod)
    return [SCENARIOS[k] for k in SCENARIOS if k not in before or SCENARIOS[k].file == path]


def find(paths):
    """Scenarios in PATHS: files, folders (every *.py not starting with _ , recursively, except
    a plugins/ folder), or FILE::NAME for one scenario."""
    found = []
    for p in paths:
        p, _, only = str(p).partition("::")
        p = pathlib.Path(p)
        files = [p] if p.is_file() else sorted(
            f for f in p.rglob("*.py") if not f.name.startswith("_") and "plugins" not in f.parts)
        if not files:
            raise Abort(f"no scenario files at {p}")
        for f in files:
            for s in load_file(f):
                if (not only or s.name == only) and s not in found:
                    found.append(s)
    return found
