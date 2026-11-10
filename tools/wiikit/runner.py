# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Monty Perrotti (wii-bench)
"""Run one scenario on one target and return its record."""
import inspect
import traceback

from . import dolphin, steps, wii  # noqa: F401  (register the kit's targets and steps)
from .record import RunRecord, runs_root
from .registry import TARGETS, Abort, NotSupported, StepFailed, make_target, refused_writes
from .session import Session


def _first_line(text):
    lines = str(text).splitlines()
    return lines[0] if lines else ""


def _finish(tgt, verdict, reason):
    """tgt.finish(verdict, reason); a target written for finish(verdict) still works."""
    try:
        inspect.signature(tgt.finish).bind(verdict, reason)
    except TypeError:
        return tgt.finish(verdict)
    return tgt.finish(verdict, reason)


def run(scen, target_name, project, options=None):
    if target_name not in TARGETS:
        raise Abort(f"no target {target_name!r}: {', '.join(TARGETS)}")
    rec = RunRecord(runs_root(project), scen, target_name)
    opts = dict(scen.options.get(target_name, {}))
    opts.update({k: v for k, v in (options or {}).items() if v is not None})
    tgt = make_target(TARGETS[target_name], rec, project, opts, scen)
    sess = Session(scen, tgt, rec, project)
    verdict, reason = "PASS", "every step held"
    if scen.writes:
        rec.data["writes"] = list(scen.writes)
    try:
        refused = refused_writes(scen.writes, target_name)
        if refused:
            raise Abort(f"refusing to run: the scenario writes {', '.join(refused)}, which this "
                        f"project refuses on {target_name} (refuse_writes). Nothing was sent.")
        tgt.prepare()
        scen.fn(sess)
        sess.poll()                         # a fault printed after the last step still counts
    except StepFailed as e:
        verdict, reason = "FAIL", str(e)
    except NotSupported as e:
        verdict, reason = "SKIP", str(e)
    except Abort as e:
        verdict, reason = "ERROR", str(e)
    except SystemExit as e:                 # a script's sys.exit inside a plugin
        verdict, reason = "ERROR", str(e.code)
    except Exception as e:
        verdict, reason = "ERROR", f"{type(e).__name__}: {e}"
        (rec.dir / "traceback.txt").write_bytes(traceback.format_exc().encode())
    finally:
        try:
            over = _finish(tgt, verdict, reason)
            if over and verdict == "PASS":  # the target found a problem after the last step
                verdict, reason = over
        except Exception as e:
            if verdict == "PASS":
                verdict, reason = "ERROR", f"cleanup: {type(e).__name__}: {e}"
    stopped = reason
    if sess.failed_checks and verdict in ("PASS", "FAIL", "SKIP"):
        names = ", ".join(n for n, _ in sess.failed_checks)
        first = f"{sess.failed_checks[0][0]}: {_first_line(sess.failed_checks[0][1])}"
        reason = f"failed checks: {names}; first: {first}"
        if verdict in ("FAIL", "SKIP"):
            reason += f"; then the run stopped: {_first_line(stopped)}"
        verdict = "FAIL"
    bad = rec.metric_violations() if verdict == "PASS" else []
    if bad:
        verdict, reason = "FAIL", "metric out of bounds: " + "; ".join(bad)
    rec.finish(verdict, reason)
    return rec.data | {"_dir": str(rec.dir)}
