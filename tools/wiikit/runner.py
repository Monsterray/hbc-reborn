# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Monty Perrotti (wii-bench)
"""Run one scenario on one target and return its record."""
import traceback

from . import dolphin, steps, wii  # noqa: F401  (register the kit's targets and steps)
from .record import RunRecord, runs_root
from .registry import TARGETS, Abort, NotSupported, StepFailed
from .session import Session


def run(scen, target_name, project, options=None):
    if target_name not in TARGETS:
        raise Abort(f"no target {target_name!r}: {', '.join(TARGETS)}")
    rec = RunRecord(runs_root(project), scen, target_name)
    opts = dict(scen.options.get(target_name, {}))
    opts.update({k: v for k, v in (options or {}).items() if v is not None})
    tgt = TARGETS[target_name](rec, project, opts)
    sess = Session(scen, tgt, rec, project)
    verdict, reason = "PASS", "every step held"
    try:
        tgt.prepare()
        scen.fn(sess)
        sess.poll()                         # a fault printed after the last step still counts
    except StepFailed as e:
        verdict, reason = "FAIL", str(e)
    except NotSupported as e:
        verdict, reason = "SKIP", str(e)
    except Abort as e:
        verdict, reason = "ERROR", str(e)
    except SystemExit as e:                 # wii_targets refusing (outside a job, a protected Wii)
        verdict, reason = "ERROR", str(e.code)
    except Exception as e:
        verdict, reason = "ERROR", f"{type(e).__name__}: {e}"
        (rec.dir / "traceback.txt").write_bytes(traceback.format_exc().encode())
    finally:
        try:
            tgt.finish(verdict)
        except Exception as e:
            if verdict == "PASS":
                verdict, reason = "ERROR", f"cleanup: {type(e).__name__}: {e}"
    if verdict == "PASS" and rec.data["target"].get("back_in_hbc") is False:
        verdict, reason = "FAIL", "the Wii did not come back to the Homebrew Channel"
    rec.finish(verdict, reason)
    return rec.data | {"_dir": str(rec.dir)}
