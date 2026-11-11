# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Monty Perrotti (wii-bench)
"""The plugin kinds (scenarios, steps, targets, comparisons) and how scenario files are found.

A scenario file is plain Python. Importing it runs its @scenario decorators, which register
the scenarios; a project's own steps are registered the same way by any module it imports.

The one error rule (every step, target and plugin follows it):
  Abort       bad scenario input: a wrong argument type, an unknown name, a bad or missing path,
              an unsafe request. The scenario is wrong, so the run is an ERROR (exit 2).
  StepFailed  the app or the target misbehaved: a check did not hold, a timeout, an upload that
              failed. The run is a FAIL. RunStop (wiikit.session), a StepFailed that `run.check`
              does not catch, ends the run at once (a fault line, a dead target, the timeout).
  NotSupported  the target lacks a feature the step needs. The run is a SKIP.
Anything else a step raises is an ERROR with a traceback.

Targets: subclass `Target` (below), the one declared interface, and declare the features the
target really has in `self.features` (names from FEATURES). A test checks that each built-in
target overrides the methods of every feature it declares.
"""
import importlib.util
import inspect
import pathlib
import sys

SCENARIOS = {}   # "file.py::name" -> Scenario
STEPS = {}       # name -> Step
TARGETS = {}     # name -> target class
COMPARISONS = {}  # name -> fn(old_record, new_record) -> list of lines, or None
REFUSED_WRITES = {}  # medium -> set of target names the project refuses it on (refuse_writes)

# What a step or scenario can change on the console (`writes=`). A mark, not a sandbox: the kit
# cannot see what the app itself writes.
MEDIA = ("sd", "usb", "nand")


def _media(where, media):
    media = (media,) if isinstance(media, str) else tuple(media)
    unknown = [m for m in media if m not in MEDIA]
    if unknown:
        raise ValueError(f"{where} writes unknown medium {', '.join(map(repr, unknown))}; "
                         f"the media are: {', '.join(MEDIA)}")
    return media


def refuse_writes(*media, on=("wii",)):
    """Project policy: refuse (ERROR, before anything runs) a scenario that declares, or a step
    that is marked to write, one of MEDIA on one of the targets ON. Call it from a project's
    plugin or scenario file; the kit itself refuses nothing (the Wii's sd_writes option aside).

        refuse_writes("nand", "usb")                  # never on a real Wii
        if os.environ.get("ALLOW_NAND") != "1":       # or let a person allow it for one run
            refuse_writes("nand")
    """
    for m in _media("refuse_writes", media):
        REFUSED_WRITES.setdefault(m, set()).update(on)


def refused_writes(media, target_name):
    """The media of MEDIA the project refuses on TARGET_NAME."""
    return [m for m in media if target_name in REFUSED_WRITES.get(m, ())]


class StepFailed(Exception):
    """The app or the target misbehaved (a check did not hold): the run FAILs with this message."""


class NotSupported(Exception):
    """The target cannot do this step (no controller on a real Wii, no argv in Dolphin):
    the run is reported as SKIP, not as a failure."""


class Abort(Exception):
    """Bad scenario input, or the run could not be carried out (no Dolphin, no queue, a bad
    argument or path): exit 2, verdict ERROR."""


# Features a target can have and a step can need (`@step(needs=("press",))`). One line each; a
# step naming any other feature is refused when it is registered.
FEATURES = {
    "press": "run.press: single button taps (Dolphin's pad; a real Wii through hbc.py key)",
    "pad": "run.hold, run.release, run.stick: a pad the scenario holds and moves (Dolphin only)",
    "input": "DEPRECATED alias for press and pad together; as a step need, press or pad is enough",
    "argv": "arguments passed to the app at boot (a real Wii; Dolphin cannot)",
    "sd": "run.sd: files put on the SD card before boot (Dolphin; a Wii only with sd_writes)",
    "files": "run.collect: files fetched from the console after the run (sd:/, nand:/ on Dolphin)",
    "send": "run.send: upload and launch without owning the app's log",
    "report": "run.report and the steps built on it: send a DOL, wait for HBC, fetch its sd:/ report",
    "originals": "run.require_originals, run.restore_originals: SD files checked by SHA-256",
    "screen": "run.screenshot: a PNG of the TV (a real Wii, hbc.py screen)",
    "crash": "run.crash_report: HBC's crash report for the app that ran last",
    "agent": "run.agent_status, agent_request, agent_exit, lastlog: hbc-reborn's agent on TCP 4299",
    "gecko": "the app's USB Gecko output joins the log stream (Dolphin option gecko)",
    "peek": "run.peek, run.pc: read guest memory and the PC (Dolphin option gdb)",
    "poke": "run.poke: write guest memory (Dolphin option gdb)",
    "regs": "run.regs, run.paused, run.backtrace: CPU registers and the stack (Dolphin option gdb)",
    "xfb": "run.xfb: a framebuffer in guest RAM as a PNG (Dolphin option gdb)",
    "audio_dump": "run.audio_collect: the audio the app made, as a WAV (Dolphin)",
}
# The Target methods a declared feature relies on: the test in tests/test_wiikit.py checks that a
# target declaring the feature overrides every one. Features with () are not a method.
FEATURE_METHODS = {
    "press": ("tap",), "pad": ("buttons", "stick"), "input": ("tap", "buttons", "stick"),
    "argv": (), "sd": ("sd",), "files": ("fetch",), "send": ("send",), "report": ("report",),
    "originals": ("sd_io", "restore_at_finish"), "screen": ("screenshot",),
    "crash": ("fetch_crash",), "agent": ("agent_link",), "gecko": (), "peek": ("peek", "pc"),
    "poke": ("poke",), "regs": ("regs", "paused", "backtrace"), "xfb": ("peek",),
    "audio_dump": ("audio_dump_dir",),
}
_INPUT = ("press", "pad")       # what the old feature "input" meant


def expand_features(features):
    """FEATURES as a target declares them, with the old name "input" turned into press and pad."""
    have = set(features)
    return have | set(_INPUT) if "input" in have else have


def missing_features(features, needs):
    """The names in NEEDS that FEATURES (a target's) lacks. The old need "input" is met by press
    or pad, as it was when the Wii declared it for taps only."""
    have = expand_features(features)
    return [n for n in needs if not (have & set(_INPUT) if n == "input" else n in have)]


class Target:
    """The interface of a target: a place a scenario runs (`@target("name")`, `--on name`).

    Subclass it, override what the target can do, and list the features it really has in
    `self.features` (FEATURES). Every method below not overridden raises NotSupported, which
    reports the step as a SKIP, or does nothing (the lifecycle methods). Steps call these
    methods directly; they never probe with hasattr.
    """
    name = "target"
    FAULTS = None                   # a regex: an output line that matches stops the run (FAIL)
    features = frozenset()          # feature names this target has (set in __init__)
    scenario = None
    scenario_timeout = None         # the scenario's timeout in seconds
    scenario_crashes = False        # the scenario makes the app crash on purpose

    def __init__(self, record, project, options, scenario=None):
        self.record, self.project, self.opt = record, pathlib.Path(project), dict(options)
        self.scenario = scenario
        if scenario is not None:
            self.scenario_timeout, self.scenario_crashes = scenario.timeout, scenario.crashes

    def _no(self, what):
        return NotSupported(f"the {self.name} target cannot {what}")

    # ---- lifecycle and core ----------------------------------------------------------------
    def prepare(self):
        """Before the scenario: check the target can run (raise Abort if not); start nothing."""

    def boot(self, image, args):
        """Start IMAGE (a copy in the record) with ARGS as argv."""
        raise self._no("boot an app")

    def poll(self):
        """The text the app printed since the last call ("" when none)."""
        return ""

    def alive(self):
        """True while the app runs or output is still waiting to be read."""
        return False

    def stop(self):
        """Stop the app (idempotent); a target with nothing to stop does nothing."""

    def finish(self, verdict, reason=""):
        """After the scenario, whatever the verdict: clean up, write the target's artifacts.
        May return (verdict, reason) to replace a PASS (the Wii: not back in HBC, a late fault)."""

    # ---- features --------------------------------------------------------------------------
    def tap(self, button, hold=0.2, wait=None):
        """(press) One press of BUTTON; WAIT(seconds) is the session's idle, for HOLD seconds."""
        raise self._no("tap a button")

    def buttons(self, add=None, remove=None):
        """(pad) Press the button ADD and release the button REMOVE (kit names, wiikit.inputs)."""
        raise self._no("hold or release a button")

    def stick(self, x, y):
        """(pad) Move the stick to X, Y in -1..1."""
        raise self._no("move a stick")

    def sd(self, folder, to=""):
        """(sd) Put the files of FOLDER on the SD card under TO, before boot."""
        raise self._no("put files on the SD card")

    def fetch(self, path, dest):
        """(files) Copy PATH ("sd:/...") from the console to the local file DEST."""
        raise self._no("fetch files")

    def send(self, image, args, wait=True):
        """(send) Upload and launch IMAGE without owning the app's output. WAIT=False: return
        once the upload is done, without waiting for HBC's verdict (hbc.py --no-wait). An old
        target whose send(image, args) has no WAIT works; run.send(wait=False) on it is a SKIP."""
        raise self._no("send an app")

    def report(self, image, path, args, within):
        """(report) Send IMAGE, wait up to WITHIN s for HBC, fetch PATH; return the local file."""
        raise self._no("run a report app")

    def sd_io(self):
        """(originals) An object that reads, writes and hashes the console's SD card files."""
        raise self._no("read the SD card")

    def restore_at_finish(self, manifest):
        """(originals) Put back the files MANIFEST lists when the run finishes."""
        raise self._no("restore files at the end")

    def screenshot(self, dest):
        """(screen) Save a PNG of the TV at the local path DEST."""
        raise self._no("take a screenshot")

    def fetch_crash(self):
        """(crash) The crash report of the app that ran last (a dict), or None."""
        raise self._no("read a crash report")

    def agent_link(self):
        """(agent) A wiikit.agent_steps.AgentLink to the app's or HBC's agent."""
        raise self._no("reach an agent")

    def peek(self, addr, length):
        """(peek, xfb) LENGTH bytes of guest memory at ADDR."""
        raise self._no("read guest memory")

    def pc(self):
        """(peek) The program counter, as an int."""
        raise self._no("read the program counter")

    def poke(self, addr, data):
        """(poke) Write the bytes DATA at ADDR, check them, return the count."""
        raise self._no("write guest memory")

    def regs(self):
        """(regs) The CPU registers as a dict of ints."""
        raise self._no("read registers")

    def backtrace(self, elf, depth):
        """(regs) [(pc, name, offset)] from the stack, innermost first, named from ELF."""
        raise self._no("walk the stack")

    def paused(self):
        """(regs) A context manager that stops the CPU for its block."""
        raise self._no("pause the CPU")

    def audio_dump_dir(self):
        """(audio_dump) The folder holding the audio dump's WAV files."""
        raise self._no("dump audio")


def make_target(cls, record, project, options, scenario):
    """An instance of the target class CLS for SCENARIO. A target written for the old signature
    (record, project, options) still works: it gets the scenario afterwards."""
    params = inspect.signature(cls).parameters.values()
    if any(p.kind is p.VAR_POSITIONAL for p in params) or sum(
            p.kind in (p.POSITIONAL_ONLY, p.POSITIONAL_OR_KEYWORD) for p in params) >= 4:
        return cls(record, project, options, scenario)
    tgt = cls(record, project, options)
    tgt.scenario, tgt.scenario_timeout, tgt.scenario_crashes = scenario, scenario.timeout, scenario.crashes
    return tgt


class Scenario:
    def __init__(self, fn, targets, timeout, options, file, crashes=False, writes=()):
        self.fn, self.targets, self.timeout, self.options = fn, tuple(targets), timeout, options
        self.crashes = bool(crashes)
        self.writes = _media(f"scenario {fn.__name__}", writes)
        self.name, self.file = fn.__name__, file
        self.doc = (fn.__doc__ or "").strip()

    @property
    def id(self):
        return f"{self.file.name}::{self.name}"


def scenario(targets=("dolphin",), timeout=120, crashes=False, writes=(), **options):
    """Register a scenario.

        @scenario(targets=("dolphin", "wii"), timeout=60, dolphin={"preset": "fast"})
        def boots(run):
            '''The first docstring line is the scenario's summary in `wii_run.py list`.'''
            run.boot("build/app.dol")
            run.expect(r"ready")

    targets: where it can run. timeout: seconds for the whole run. Other keywords are options
    per target (dolphin={...}, wii={...}); the command line can override them.
    crashes: True when the scenario makes the app crash on purpose. A real Wii then refuses it
    (ERROR, before anything is sent) unless the scenario also says the app brings the Wii back by
    itself (wii={"crash_recovers": "__exception_setreload"}) and a person set
    WIIKIT_ALLOW_HW_CRASH=1: a crash without that leaves the Wii on libogc's exception screen
    until someone resets it by hand (docs/instruments-wii.md). Dolphin is not affected.
    writes: the media the scenario changes on the console ("sd", "usb", "nand"; MEDIA), the
    app's own writes included. `wii_run.py list` shows them and the record keeps them; a project
    can refuse some (refuse_writes). A marked step that writes a medium the scenario does not
    declare is noted in the record (undeclared_writes), not stopped.
    """
    _media("@scenario", writes)

    def wrap(fn):
        file = pathlib.Path(sys.modules[fn.__module__].__file__).resolve()
        s = Scenario(fn, targets, timeout, options, file, crashes, writes)
        SCENARIOS[s.id] = s
        return fn
    return wrap


class Step:
    def __init__(self, fn, needs, writes=(), replaced=False):
        self.fn, self.needs, self.name = fn, tuple(needs), fn.__name__
        self.writes = tuple(writes)
        self.replaced = bool(replaced)      # True: this step replaced an earlier one (replace=True)
        self.doc = (fn.__doc__ or "").strip()


def _same_function(a, b):
    """The same function defined by the same source, even when its module was imported twice."""
    ca, cb = getattr(a, "__code__", None), getattr(b, "__code__", None)
    if ca is not None and cb is not None:
        return (ca.co_filename, ca.co_firstlineno, a.__qualname__) == \
               (cb.co_filename, cb.co_firstlineno, b.__qualname__)
    return a is b


def step(needs=(), writes=(), replace=False):
    """Register a step, callable in a scenario as run.NAME(...).

        @step(needs=("press",))
        def open_menu(run, item):
            '''Press Home, then move down to ITEM.'''
            run.press("Home")
            for _ in range(item):
                run.press("Down")

    needs: features the target must have (names in FEATURES, which lists them all); a target
    without one reports the step as not supported, so the run is a SKIP, not a FAIL. An unknown
    name is refused here, when the step is registered.
    writes: the media the step changes ("sd", "usb", "nand"; MEDIA). Mark every step that
    writes, so scenarios and projects can see it (`wii_run.py steps`) and refuse it
    (refuse_writes).
    replace: a step name can be registered once. A second, different function with the same
    name is a ValueError unless it says replace=True, which swaps it in and sets `replaced` on
    the Step (`wii_run.py steps` can show it). The same function registered again (a module
    imported twice) is not an error.
    """
    unknown = [n for n in needs if n not in FEATURES]
    if unknown:
        raise ValueError(f"@step needs unknown feature {', '.join(map(repr, unknown))}; "
                         f"the features are: {', '.join(FEATURES)}")
    writes = _media("@step", writes)

    def wrap(fn):
        old = STEPS.get(fn.__name__)
        if old is not None and not _same_function(old.fn, fn):
            if not replace:
                where = getattr(old.fn, "__module__", "?")
                raise ValueError(f"step {fn.__name__!r} is already registered (by {where}); "
                                 f"use @step(replace=True) to replace it")
            STEPS[fn.__name__] = Step(fn, needs, writes, replaced=True)
        elif old is not None:
            STEPS[fn.__name__] = Step(fn, needs, writes, replaced=old.replaced)
        else:
            STEPS[fn.__name__] = Step(fn, needs, writes)
        return fn
    return wrap


def target(name):
    """Register a target class under NAME (`--on NAME`). It should subclass `Target`."""
    def wrap(cls):
        cls.name = name
        TARGETS[name] = cls
        return cls
    return wrap


def comparison(name):
    """Register a comparison of two run records, which `wii_run.py compare` calls for every pair.

        @comparison("fps")
        def fps(old, new):
            '''Lines to print, or None when the two runs have nothing to compare.'''
            a, b = old.get("metrics", {}).get("fps"), new.get("metrics", {}).get("fps")
            return [f"fps {a['value']:g} -> {b['value']:g}"] if a and b else None

    The records are the run.json dicts (plus "_dir", the run's folder). A function may take a
    third argument, a dict of the command's options (audio_seconds, image_tolerance). A
    comparison that raises is reported and the others still run.
    """
    def wrap(fn):
        COMPARISONS[name] = fn
        return fn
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
