# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Monty Perrotti (wii-bench)
"""A Session is the `run` a scenario gets: the target, the record, and every step as a method.

run.NAME(...) looks NAME up among the registered steps (wiikit.steps, and any a project
registers with @step), checks the target has what the step needs, times it and records it in
run.json. While a step waits, the session reads the target's output and stops the run on a
fault line (the target's own list, such as Dolphin's "Invalid write") or on a pattern the
scenario refused with run.refuse(...).
"""
import contextlib
import pathlib
import re
import time

from . import record as _record
from .registry import STEPS, Abort, NotSupported, StepFailed, missing_features, refused_writes


class RunStop(StepFailed):
    """A failure that ends the run at once and that `run.check` does not catch: a target
    fault, a refused pattern, the scenario's timeout, a dead target, a second boot."""


class Session:
    def __init__(self, scenario, target, record, project):
        self.failed_checks = []    # (name, message) of every soft check that failed, in order
        self.booted = False
        self.scenario, self.target, self.record, self.project = scenario, target, record, project
        self.text = ""             # everything the target printed since the first boot
        self.cursor = 0            # run.expect searches from here: each match moves it on
        self._checked = 0          # fault and refusal checks have read up to here
        self.refusals = []
        self.deadline = time.monotonic() + scenario.timeout
        self._depth = 0

    # ---- steps ---------------------------------------------------------------------------
    def __getattr__(self, name):
        if name.startswith("_") or name not in STEPS:
            raise AttributeError(f"no step named {name!r}; `wii_run.py steps` lists them")
        st = STEPS[name]

        def call(*args, **kw):
            missing = missing_features(self.target.features, st.needs)
            if missing:
                raise NotSupported(f"run.{name} needs {', '.join(missing)}, which the "
                                   f"{self.target.name} target does not have")
            if st.writes:
                self._note_writes(name, st.writes)
            shown = [repr(a) for a in args] + [f"{k}={v!r}" for k, v in kw.items()]
            t0, depth = time.monotonic(), self._depth
            self._depth += 1
            try:
                result = st.fn(self, *args, **kw)
            except StepFailed as e:
                self.record.step(name, shown, "fail", time.monotonic() - t0, str(e), depth)
                raise
            except NotSupported as e:
                self.record.step(name, shown, "skip", time.monotonic() - t0, str(e), depth)
                raise
            finally:
                self._depth -= 1
            detail = result.group(0) if isinstance(result, re.Match) else ""
            self.record.step(name, shown, "ok", time.monotonic() - t0, detail[:200], depth)
            return result
        call.__doc__ = st.doc
        return call

    def _note_writes(self, name, media):
        """Before a marked step runs: ERROR if the project refuses one of its media here; note
        the media the scenario did not declare in the record's undeclared_writes."""
        refused = refused_writes(media, self.target.name)
        if refused:
            raise Abort(f"refusing run.{name}: it writes {', '.join(refused)}, which this project "
                        f"refuses on {self.target.name} (refuse_writes)")
        notes = self.record.data.setdefault("undeclared_writes", [])
        for m in media:
            note = f"run.{name}: {m}"
            if m not in self.scenario.writes and note not in notes:
                notes.append(note)
        if not notes:
            del self.record.data["undeclared_writes"]

    # ---- soft checks and timing ----------------------------------------------------------
    @contextlib.contextmanager
    def check(self, name):
        """`with run.check("files"):` runs the block; a step failure inside it is recorded as a
        failed check and the scenario goes on. The run ends FAIL naming every failed check.
        Faults, refused patterns, the timeout and a dead target still stop the run at once."""
        t0, depth = time.monotonic(), self._depth
        self._depth += 1
        try:
            yield
        except RunStop:
            self._depth -= 1
            self.record.step("check", [repr(name)], "fail", time.monotonic() - t0, "stopped the run", depth)
            self.record.check(name, "fail", "stopped the run")
            raise
        except StepFailed as e:
            self._depth -= 1
            self.failed_checks.append((name, str(e)))
            self.record.step("check", [repr(name)], "fail", time.monotonic() - t0, str(e), depth)
            self.record.check(name, "fail", str(e))
        except BaseException:
            self._depth -= 1
            raise
        else:
            self._depth -= 1
            self.record.step("check", [repr(name)], "ok", time.monotonic() - t0, "", depth)
            self.record.check(name, "ok")

    @contextlib.contextmanager
    def timed(self, name, **bounds):
        """`with run.timed("load"):` measures the block's host seconds as metric NAME (lower is
        better; min=/max= as in run.measure). Repeat it for more samples; the value is the median."""
        t0 = time.monotonic()
        yield
        self.measure(name, round(time.monotonic() - t0, 3), "s", better="lower", **bounds)

    # ---- files and earlier runs (docs/instruments.md has the table of what a step can use) ----
    def path(self, p, hint=""):
        """P as a Path: absolute as given, else relative to the project. Abort (the scenario is
        wrong, so the run is an ERROR) when it does not exist; HINT is added to the message."""
        p = pathlib.Path(p)
        full = p if p.is_absolute() else pathlib.Path(self.project, p)
        if not full.exists():
            raise Abort(f"no {full}" + (f": {hint}" if hint else ""))
        return full

    def baseline(self, ref):
        """Another run's record (its run.json dict, plus "_dir"), by REF: a number -N (the Nth
        run before this one: -1 is the previous run), a run id or a unique prefix of it, or a
        folder path. This run is never a candidate (in `wii_run.py compare` and record.resolve,
        -1 counts the newest run, which inside a run is the live one). Abort when none matches."""
        found = _record.resolve(self.record.dir.parent, ref, exclude=self.record.data["id"])
        if found is None:
            raise Abort(f"no earlier run matches {ref!r} (see `wii_run.py runs`)")
        return found

    # ---- reading the target --------------------------------------------------------------
    def poll(self):
        """Read the target's new output; raise StepFailed on a fault or a refused pattern, or
        when the scenario's whole timeout has passed."""
        new = self.target.poll()
        if new:
            self.text += new
            start = max(0, self.text.rfind("\n", 0, self._checked) + 1)
            window = self.text[start:]
            for rx in [self.target.FAULTS] + self.refusals:
                m = rx.search(window) if rx else None
                if m:
                    raise RunStop(f"{self._line(start + m.start())}  (matched {rx.pattern!r})")
            self._checked = len(self.text)
        if time.monotonic() > self.deadline:
            raise RunStop(f"the scenario's timeout ({self.scenario.timeout} s) passed")
        return new

    def _line(self, pos):
        a = self.text.rfind("\n", 0, pos) + 1
        b = self.text.find("\n", pos)
        return self.text[a:b if b >= 0 else None].strip()

    def _match(self, pattern, within):
        """The first match of PATTERN after the cursor, waiting up to WITHIN seconds (the step
        `expect` is this, recorded; `wait_for` is the old name)."""
        rx = re.compile(pattern)
        end = time.monotonic() + within
        while True:
            m = rx.search(self.text, self.cursor)
            if m:
                self.cursor = m.end()
                return m
            if not self.target.alive():
                self.poll()
                m = rx.search(self.text, self.cursor)
                if m:
                    self.cursor = m.end()
                    return m
                raise RunStop(f"{self.target.name} exited before {pattern!r} appeared; "
                                 f"last lines:\n{self.tail()}")
            if time.monotonic() > end:
                raise StepFailed(f"no {pattern!r} within {within} s; last lines:\n{self.tail()}")
            self.poll()
            time.sleep(0.1)

    wait_for = _match

    def tail(self, n=8):
        return "\n".join("    " + l for l in self.text.rstrip().splitlines()[-n:]) or "    (nothing)"

    def idle(self, seconds):
        """Wait SECONDS while still watching for faults."""
        end = time.monotonic() + seconds
        while time.monotonic() < end:
            self.poll()
            time.sleep(min(0.1, max(0, end - time.monotonic())))
