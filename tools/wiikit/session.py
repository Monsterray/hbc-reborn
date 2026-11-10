# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Monty Perrotti (wii-bench)
"""A Session is the `run` a scenario gets: the target, the record, and every step as a method.

run.NAME(...) looks NAME up among the registered steps (wiikit.steps, and any a project
registers with @step), checks the target has what the step needs, times it and records it in
run.json. While a step waits, the session reads the target's output and stops the run on a
fault line (the target's own list, such as Dolphin's "Invalid write") or on a pattern the
scenario refused with run.refuse(...).
"""
import re
import time

from .registry import STEPS, NotSupported, StepFailed


class Session:
    def __init__(self, scenario, target, record, project):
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
            missing = [n for n in st.needs if n not in self.target.features]
            if missing:
                raise NotSupported(f"run.{name} needs {', '.join(missing)}, which the "
                                   f"{self.target.name} target does not have")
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
                    raise StepFailed(f"{self._line(start + m.start())}  (matched {rx.pattern!r})")
            self._checked = len(self.text)
        if time.monotonic() > self.deadline:
            raise StepFailed(f"the scenario's timeout ({self.scenario.timeout} s) passed")
        return new

    def _line(self, pos):
        a = self.text.rfind("\n", 0, pos) + 1
        b = self.text.find("\n", pos)
        return self.text[a:b if b >= 0 else None].strip()

    def wait_for(self, pattern, within):
        """The first match of PATTERN after the cursor, waiting up to WITHIN seconds."""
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
                raise StepFailed(f"{self.target.name} exited before {pattern!r} appeared; "
                                 f"last lines:\n{self.tail()}")
            if time.monotonic() > end:
                raise StepFailed(f"no {pattern!r} within {within} s; last lines:\n{self.tail()}")
            self.poll()
            time.sleep(0.1)

    def tail(self, n=8):
        return "\n".join("    " + l for l in self.text.rstrip().splitlines()[-n:]) or "    (nothing)"

    def idle(self, seconds):
        """Wait SECONDS while still watching for faults."""
        end = time.monotonic() + seconds
        while time.monotonic() < end:
            self.poll()
            time.sleep(min(0.1, max(0, end - time.monotonic())))
