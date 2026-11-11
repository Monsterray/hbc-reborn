#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Monty Perrotti (wii-bench)
"""Run scenarios on Dolphin or a bench Wii, and read the records they leave.

A scenario is a Python function that drives one run (boot, press, expect, collect); the kit
runs it on a target with that target's rules built in, and writes one record per run in
.runs/. See wii-bench docs/instruments.md for how to write scenarios and plugins.

commands:
  list     [PATH...]            the scenarios in PATH (default tests/scenarios); [writes ...]
                                and [crashes] mark the ones a real Wii restricts
  run      PATH... --on TARGET  run them; PATH may be FILE::NAME for one scenario
  runs     [--last N]           the records, newest last, one line each, with sizes and,
                                for a Wii record, the console it ran on
  show     RUN                  one record: target, steps, verdict
  keep     RUN [--off]          never prune this run (a `keep` file in its folder)
  compare  RUN RUN              two records side by side (a Dolphin run and a Wii run, say)
  steps    [PATH...]            every step a scenario can call (the kit's and PATH's plugins)
  targets                       the targets and what each can do
  clean    [--dry-run]          prune .runs/ by the retention policy (docs/instruments.md)

RUN is a record's folder name, a unique prefix of it, its path, or -1 (the newest), -2, ...
`python tools/wii_run.py COMMAND --help` shows each command's options.
"""
import argparse
import json
import os
import pathlib
import shutil
import subprocess
import sys
import tempfile

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parent))
from wiikit import dolphin as wdolphin  # noqa: E402
from wiikit import compare, record, registry, retention, runner  # noqa: E402
from wiikit import wii as wwii  # noqa: E402
from wiikit.registry import Abort  # noqa: E402

EPILOG = """examples:
  python tools/wii_run.py list
  python tools/wii_run.py run tests/scenarios --on dolphin
  python tools/wii_run.py run tests/scenarios/menu.py::opens --on dolphin --window 0,0,960x720
  python tools/wii_run.py run tests/scenarios --on wii          # queues itself on the bench
  python tools/wii_run.py compare -2 -1
  python tools/wii_run.py clean --dry-run                       # what the retention policy would delete
  python tools/wii_run.py keep -1                               # never prune the newest run

exit codes: 0 every run passed or was skipped; 1 a run failed; 2 bad usage, or a run
could not be carried out (no Dolphin, no queue, an error in a scenario)."""


def script_path():
    """This script's path as the project knows it (scripts/wii_run.py, tools/wii_run.py, ...):
    the kit's template says tools/, and adopt.py puts the file in the project's own folder."""
    here = pathlib.Path(__file__).resolve()
    for top in here.parents:
        if (top / ".git").exists():
            return here.relative_to(top).as_posix()
    return f"{here.parent.name}/{here.name}"


def shown(text):
    """TEXT, with the template's tools/wii_run.py replaced by this script's actual path."""
    return text.replace("tools/wii_run.py", script_path())


def project_root():
    """The git checkout the command runs in, else the current folder: scenario paths and
    images are relative to it, and records go to its .runs/."""
    r = subprocess.run(["git", "rev-parse", "--show-toplevel"], capture_output=True, text=True)
    return pathlib.Path(r.stdout.strip()) if r.returncode == 0 else pathlib.Path.cwd()


def paths_or_default(paths):
    return paths or [str(project_root() / "tests" / "scenarios")]


# ---- commands -------------------------------------------------------------------------------
def cmd_list(a):
    for s in registry.find(paths_or_default(a.paths)):
        summary = s.doc.splitlines()[0] if s.doc else ""
        writes = f" [writes {', '.join(s.writes)}]" if s.writes else ""
        crashes = " [crashes]" if s.crashes else ""
        print(f"{s.id:40} {'/'.join(s.targets):14} {summary}{writes}{crashes}")
    return 0


def cmd_run(a):
    project = project_root()
    found = registry.find(a.paths)
    scenarios = [s for s in found if a.on in s.targets]
    other = [s.name for s in found if a.on not in s.targets]
    if other and scenarios:
        print(f"not for {a.on}: {', '.join(other)}", flush=True)
    if not scenarios:
        raise Abort(f"no scenario in {' '.join(a.paths)} runs on {a.on}")
    for s in scenarios:     # before a job is queued; the runner checks again
        refused = registry.refused_writes(s.writes, a.on)
        if refused:
            raise Abort(f"{s.id} writes {', '.join(refused)}, which this project refuses on "
                        f"{a.on} (refuse_writes)")
    if a.on == "wii" and not os.environ.get("WII_BENCH_JOB_START"):
        return queue_self(a, project, scenarios)
    options = {"preset": a.preset, "window": a.window, "input": a.input, "controller": a.controller,
               "mmu": a.mmu or None,
               "cache": a.cache or None, "set": a.set or None, "keep_profile": a.keep_profile or None,
               "shared_shaders": False if a.no_shared_shaders else None,
               "log_cap_mb": a.log_cap_mb, "dump_cap_mb": a.dump_cap_mb, "min_free_gb": a.min_free_gb}
    retention.prune(record.runs_root(project), _limits(a))
    worst = 0
    for s in scenarios:
        print(f"{s.id} on {a.on} ...", flush=True)
        r = runner.run(s, a.on, project, options)
        if a.on == "wii":       # inside a queue job: the queue's results and archive hold it too
            try:
                out = wwii.export_record(r["_dir"])
            except (OSError, ValueError) as e:    # a full drive or a bad WIIKIT_* value: the verdict stands
                out = None
                print(f"  note: the record was not copied to the job's folder ({type(e).__name__}: {e}); "
                      "the local .runs/ record has it", flush=True)
            if out:
                print(f"  copied to {out['dest']} ({out['files']} file(s), {len(out['skipped'])} over the cap)",
                      flush=True)
        code = record.VERDICT_EXIT[r["verdict"]]
        worst = max(worst, code)
        print(f"  {r['verdict']}: {r['reason'].splitlines()[0] if r['reason'] else ''} "
              f"({r['seconds']} s)\n  record: {r['_dir']}", flush=True)
        if r["verdict"] == "FAIL" and "\n" in r["reason"]:
            print("\n".join("  " + l for l in r["reason"].splitlines()[1:]))
    return worst


def queue_self(a, project, scenarios):
    """Outside a queue job, `--on wii` queues this same command as a job and waits for it."""
    sys.path.insert(0, str(pathlib.Path(__file__).resolve().parent))
    try:
        import wii_paths
        shim = str(wii_paths.wii_bench())
    except Exception as e:
        raise Abort(f"--on wii needs the bench queue: {e}")
    # The job names each scenario outright (absolute FILE::NAME): a whole file would mean "every
    # scenario in it when the job starts", so an edit while the job waits would change the run.
    paths = [f"{s.file}::{s.name}" for s in scenarios]
    argv = [sys.executable, str(pathlib.Path(__file__).resolve()), "run", *paths, "--on", "wii"]
    name = "wii_run: " + ", ".join(s.name for s in scenarios)[:80]
    add = [sys.executable, shim, "add", "--name", name, "--cwd", str(project)]
    if a.wii:       # without --wii the queue picks the Wii: its pool rules decide
        add += ["--wii", a.wii]
    # JOB_MARGIN_S per scenario beyond its own timeout (wii.py: prepare 30 + upload 120 + finish
    # 290 = 440 s); the queue's `add` default is 1800 s
    timeout = sum(s.timeout + wwii.JOB_MARGIN_S for s in scenarios)
    for opt, flag in (("collect", "--collect"), ("needs", "--needs")):   # wii={"collect": [...]}
        for v in dict.fromkeys(v for s in scenarios for v in _as_list(s.options.get("wii", {}).get(opt))):
            add += [flag, v]
    add += ["--timeout", str(timeout), "--", *argv]
    print("not in a queue job: queueing\n  " + subprocess.list2cmdline(add), flush=True)
    r = subprocess.run(add, capture_output=True, text=True)
    if r.returncode != 0 or not r.stdout.split():
        raise Abort(f"the queue refused the job: {(r.stderr or r.stdout).strip()}")
    job = r.stdout.split()[0]
    print(f"  job {job}; waiting (the records go to this checkout's .runs/)", flush=True)
    code = subprocess.run([sys.executable, shim, "wait", job]).returncode
    _attach_job(shim, job, project)
    return code


def _as_list(v):
    return [] if not v else [v] if isinstance(v, str) else [str(x) for x in v]


def _attach_job(shim, job, project):
    """Put the finished job's hbc_back_s, wii_left and freeze files into the run records it made
    (wii.attach_job). The records are in this checkout's .runs/ when the queue is this
    workstation's. Never fails the run: a note says why nothing was attached."""
    with tempfile.TemporaryDirectory() as tmp:
        try:
            r = subprocess.run([sys.executable, shim, "results", job, "--to", tmp],
                               capture_output=True, text=True, timeout=120)
            ids = wwii.attach_job(tmp, record.runs_root(project)) if r.returncode == 0 else []
        except (OSError, subprocess.SubprocessError, ValueError) as e:
            print(f"  the job record was not attached: {e}", flush=True)
            return
    if ids:
        print(f"  the job's hbc_back_s, wii_left and freeze files are in: {', '.join(ids)}", flush=True)


def _limits(a):
    return retention.limits(runs_budget_gb=getattr(a, "runs_budget_gb", None),
                            cache_budget_gb=getattr(a, "cache_budget_gb", None),
                            protect_hours=getattr(a, "protect_hours", None),
                            keep_newest=getattr(a, "keep_newest", None))


def _mb(n):
    return f"{n / 1e6:.1f} MB" if n < 1e9 else f"{n / 1e9:.2f} GB"


def cmd_runs(a):
    root = record.runs_root(project_root())
    runs = record.load_runs(root)
    if a.scenario:
        runs = [r for r in runs if r["scenario"] == a.scenario]
    if a.metric:
        return _metric_trend(runs, a.metric, a.last)
    for r in runs[-a.last:]:
        img = (r.get("image") or {}).get("sha256", "")[:8]
        d = pathlib.Path(r["_dir"])
        mark = " keep" if retention.is_kept(d) else ""
        print(f"{r['id']:52} {r['layer']:8} {_which_wii(r):15} {r['verdict'] or 'running':6} "
              f"{r['seconds'] if r['seconds'] is not None else '':>7} s  {img}  "
              f"{_mb(wdolphin.tree_bytes(d)):>9}{mark}  {r['reason'].splitlines()[0][:60] if r['reason'] else ''}")
    every = record.load_runs(root)
    total = sum(wdolphin.tree_bytes(r["_dir"]) for r in every)
    cache = wdolphin.tree_bytes(root / ".cache") if (root / ".cache").exists() else 0
    try:
        free = f"; {shutil.disk_usage(root if root.exists() else root.parent).free / 1e9:.1f} GB free on its drive"
    except OSError:
        free = ""
    print(f"total: {len(every)} runs {_mb(total)}, shared caches {_mb(cache)}, "
          f"{root} {_mb(total + cache)}{free}")
    return 0


def _which_wii(r):
    """For a Wii record the console it ran on (the queue's name for it when the record holds
    one, else the address); blank for any other layer."""
    if r.get("layer") != "wii":
        return ""
    q = r.get("queue") or {}
    return str(q.get("wii_name") or q.get("name") or (r.get("target") or {}).get("wii") or "?")


def _metric_trend(runs, name, last):
    """One line per recent run that measured NAME, each with its change from the run before."""
    rows = [(r, r["metrics"][name]) for r in runs if name in (r.get("metrics") or {})][-last:]
    if not rows:
        print(f"no recent run measured {name!r}")
        return 0
    prev = None
    for r, m in rows:
        change = ""
        if prev and (prev["unit"], prev["better"]) == (m["unit"], m["better"]):
            pct, word = record.metric_change(prev["value"], m["value"], m["better"])
            change = f"  {word}" + ("" if pct is None else f" ({pct:+.1f}%)")
        flag = "  functional only" if m.get("functional_only") else ""
        print(f"{r['id']:52} {r['layer']:8} {m['value']:>10g} {m['unit']:4} "
              f"x{len(m['samples'])}{change}{flag}")
        prev = m
    return 0


def cmd_keep(a):
    r = _get(a.run)
    marker = pathlib.Path(r["_dir"]) / retention.KEEP
    if a.off:
        marker.unlink(missing_ok=True)
        print(f"{r['id']}: no longer kept (the retention policy may prune it)")
    else:
        marker.write_bytes(b"kept by wii_run.py keep: the retention policy never prunes this run\n")
        print(f"{r['id']}: kept (a `keep` file in its folder; `keep {a.run} --off` undoes it)")
    return 0


def _get(ref):
    r = record.resolve(record.runs_root(project_root()), ref)
    if r is None:
        raise Abort(f"no single record matches {ref!r} (see `wii_run.py runs`)")
    return r


def cmd_show(a):
    r = _get(a.run)
    if a.json:
        print(json.dumps({k: v for k, v in r.items() if k != "_dir"}, indent=2))
        return 0
    print(f"{r['id']}  ({r['_dir']})\n  scenario {r['scenario']}  layer {r['layer']}  "
          f"{r['verdict']}: {r['reason']}\n  image {r.get('image')}")
    for k, v in (r.get("target") or {}).items():
        if k != "settings":
            print(f"  {k}: {v}")
    for st in r["steps"]:
        print(f"  {st['status']:4} {st['seconds']:>6} s  {'  ' * st.get('depth', 0)}"
              f"{st['step']}({', '.join(st['args'])})"
              + (f"  -> {st['detail']}" if st["detail"] else ""))
    if r.get("checks"):
        print("  checks (in order; a failed one can make later ones fail):")
        for c in r["checks"]:
            print(f"    {c['status']:4} {c['name']}" + (f"  -> {c['detail'].splitlines()[0]}" if c["detail"] else ""))
    for name, m in (r.get("metrics") or {}).items():
        n = len(m["samples"])
        bounds = "".join(f" {k} {m[k]:g}" for k in ("min", "max") if m.get(k) is not None)
        print(f"  metric {name}: {m['value']:g} {m['unit']}  ({m['better']} is better; "
              f"{n} sample{'s' * (n != 1)}{';' + bounds if bounds else ''})"
              + ("  [functional only: Dolphin's speed is not the console's]" if m.get("functional_only") else ""))
    return 0


def cmd_compare(a):
    x, y = _get(a.a), _get(a.b)
    rows = [("run", x["id"], y["id"]), ("layer", x["layer"], y["layer"]),
            ("verdict", x["verdict"], y["verdict"]), ("seconds", x["seconds"], y["seconds"]),
            ("same binary", *(["yes"] * 2 if (x.get("image") or {}).get("sha256") ==
                              (y.get("image") or {}).get("sha256") else ["no"] * 2))]
    top = lambda r: [st for st in r["steps"] if not st.get("depth")]  # noqa: E731
    xs, ys = top(x), top(y)
    for i in range(max(len(xs), len(ys))):
        sx = xs[i] if i < len(xs) else None
        sy = ys[i] if i < len(ys) else None
        show = lambda s: f"{s['status']} {s['step']} {s['seconds']}s" if s else "-"  # noqa: E731
        rows.append((f"step {i + 1}", show(sx), show(sy)))
    w = max(len(str(r[1])) for r in rows)
    for label, p, q in rows:
        mark = "" if str(p) == str(q) else "  <"
        print(f"{label:12} {str(p):{w}}  {q}{mark}")
    _load_project_comparisons()
    for line in compare.compare_all(x, y, {"audio_seconds": a.audio_seconds,
                                            "image_tolerance": a.image_tolerance}):
        print(line)
    return 0


def _load_project_comparisons():
    """The project's own comparisons register the way its steps do: by the modules its scenario
    files import."""
    scen = project_root() / "tests" / "scenarios"
    if scen.is_dir():
        try:
            registry.find([scen])
        except Abort:       # no scenario files: nothing to load
            pass


def cmd_steps(a):
    if a.paths:
        registry.find(a.paths)
    for name, st in sorted(registry.STEPS.items()):
        needs = f" [needs {', '.join(st.needs)}]" if st.needs else ""
        needs += f" [writes {', '.join(st.writes)}]" if st.writes else ""
        needs += " [replaces the kit's]" if getattr(st, "replaced", False) else ""
        print(f"run.{name}{needs}\n    {st.doc.splitlines()[0] if st.doc else ''}")
    return 0


def cmd_targets(a):
    for name, cls in registry.TARGETS.items():
        doc = (sys.modules[cls.__module__].__doc__ or "").strip()
        print(f"{name:8} {doc.splitlines()[0] if doc else ''}  ({cls.__module__})")
    print("\nOptions and rules: the module docstrings (python -m pydoc wiikit.dolphin).")
    return 0


def cmd_clean(a):
    root = record.runs_root(project_root())
    n = retention.prune(root, _limits(a), dry_run=a.dry_run)
    if not n:
        lim = _limits(a)
        total = sum(i["bytes"] for i in retention.survey(root))
        if total <= lim["runs_budget_gb"] * retention.GB:      # over the budget: prune() said why
            print(f"nothing to prune: the runs are {_mb(total)}, within the "
                  f"{lim['runs_budget_gb']:g} GB budget (--runs-budget-gb 0 prunes everything "
                  f"not protected)")
    return 0


def _retention_args(s):
    g = s.add_argument_group("retention (environment WIIKIT_RUNS_BUDGET_GB, WIIKIT_CACHE_BUDGET_GB, "
                             "WIIKIT_PROTECT_HOURS, WIIKIT_KEEP_NEWEST)")
    g.add_argument("--runs-budget-gb", type=float, metavar="GB",
                   help="prune only past this size of run folders (default 20)")
    g.add_argument("--cache-budget-gb", type=float, metavar="GB",
                   help="clear the shared cache past this size (default 2)")
    g.add_argument("--protect-hours", type=float, metavar="H",
                   help="never prune a run younger than this (default 24)")
    g.add_argument("--keep-newest", type=int, metavar="N",
                   help="never prune the newest N runs of each scenario and target (default 3)")


def parser():
    p = argparse.ArgumentParser(prog="wii_run.py", description=shown(__doc__), epilog=shown(EPILOG),
                                formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = p.add_subparsers(dest="cmd", metavar="COMMAND", required=True)
    fmt = argparse.RawDescriptionHelpFormatter

    s = sub.add_parser("list", help="the scenarios", formatter_class=fmt,
                       description="List scenarios: id, targets, the docstring's first line.")
    s.add_argument("paths", nargs="*", metavar="PATH")
    s.set_defaults(fn=cmd_list)

    s = sub.add_parser("run", help="run scenarios", formatter_class=fmt, epilog=shown(EPILOG),
                       description="Run each scenario in PATH that can run on --on, one record each.")
    s.add_argument("paths", nargs="+", metavar="PATH", help="a file, a folder, or FILE::NAME")
    s.add_argument("--on", required=True, metavar="TARGET", help="dolphin or wii (`targets` lists them)")
    d = s.add_argument_group("Dolphin (override the scenario's dolphin={...})")
    d.add_argument("--preset", choices=["fast", "turbo", "visual", "watch"],
                   help="fast: no video or audio (default); turbo: fast with no speed limit (no input "
                        "or app timeouts); visual: video; watch: video and audio, a normal window")
    d.add_argument("--window", metavar="MODE",
                   help="minimized (default), normal, focus, or X,Y,WxH (moved there, never activated)")
    d.add_argument("--input", choices=["script", "none", "keyboard"],
                   help="script: the scenario's pad (default); none; keyboard: needs --window focus")
    d.add_argument("--controller", choices=["wiimote", "gcpad", "both"],
                   help="which controller the scripted pad is (default wiimote)")
    d.add_argument("--set", action="append", metavar="S.S.K=V", help="an extra Dolphin setting")
    d.add_argument("--mmu", action="store_true", help="Dolphin.Core.MMU=True")
    d.add_argument("--cache", action="store_true", help="Dolphin.Core.AccurateCPUCache=True")
    d.add_argument("--keep-profile", action="store_true", help="keep the profile after a PASS")
    d.add_argument("--no-shared-shaders", action="store_true",
                   help="compile shaders into this run's own cache")
    d.add_argument("--log-cap-mb", type=float, metavar="MB",
                   help="stop the run (ERROR) when Dolphin's log passes this (default 512)")
    d.add_argument("--dump-cap-mb", type=float, metavar="MB",
                   help="the same for the whole profile: dumps, SD image (default 4096)")
    d.add_argument("--min-free-gb", type=float, metavar="GB",
                   help="refuse to start with less free on the drive holding .runs (default 5)")
    _retention_args(s)
    w = s.add_argument_group("Wii")
    w.add_argument("--wii", metavar="NAME", help="the queue's --wii: a Wii or a group (default: none, so the queue picks any free "
                        "Wii that is not pinned; the pool decides which Wii a job may use)")
    s.set_defaults(fn=cmd_run)

    s = sub.add_parser("runs", help="the records", formatter_class=fmt,
                       description="One line per record, newest last. With --metric, one line per "
                                   "recent run that measured that metric, with its change from "
                                   "the run before (docs/instruments-metrics.md)."
                                   "\n\nexample:\n  python tools/wii_run.py runs --metric load "
                                   "--scenario boots --last 10\n\nexit codes: 0 done.")
    s.add_argument("--last", type=int, default=20, metavar="N")
    s.add_argument("--scenario", metavar="NAME")
    s.add_argument("--metric", metavar="NAME", help="a trend of this metric over the recent runs")
    s.set_defaults(fn=cmd_runs)

    s = sub.add_parser("show", help="one record", description="One record's target, steps and verdict.")
    s.add_argument("run", metavar="RUN")
    s.add_argument("--json", action="store_true", help="run.json as it is")
    s.set_defaults(fn=cmd_show)

    s = sub.add_parser("compare", help="two records side by side",
                       formatter_class=fmt,
                       description="Two records side by side; '<' marks what differs. When both "
                                   "hold a WAV artifact of the same name (an audio dump or "
                                   "capture), the audio is compared too: exactly, and when it "
                                   "differs, aligned (RMS, peak, lag). PNG artifacts of the same "
                                   "name are compared pixel by pixel (count, largest step, "
                                   "bounding box). Then every comparison the project "
                                   "registers with @comparison (docs/extending.md). See "
                                   "docs/instruments-audio.md and docs/instruments-image.md."
                                   "\n\nexample:\n  python tools/wii_run.py compare -2 -1 "
                                   "--audio-seconds 30 --image-tolerance 2\n\nexit codes: 0 done; "
                                   "2 no single record matches a RUN.")
    s.add_argument("a", metavar="RUN")
    s.add_argument("b", metavar="RUN")
    s.add_argument("--audio-seconds", type=float, default=10, metavar="S",
                   help="how much of the audio, from its first sound, the aligned comparison "
                        "covers (default 10; the work is pure Python)")
    s.add_argument("--image-tolerance", type=int, default=0, metavar="N",
                   help="the largest per-channel step still counted the same when comparing "
                        "PNG artifacts (default 0: exact)")
    s.set_defaults(fn=cmd_compare)

    s = sub.add_parser("steps", help="the steps a scenario can call",
                       description="Every registered step: the kit's, and those PATH's files register.")
    s.add_argument("paths", nargs="*", metavar="PATH")
    s.set_defaults(fn=cmd_steps)

    s = sub.add_parser("targets", help="the targets", description="Each target and what it is.")
    s.set_defaults(fn=cmd_targets)

    s = sub.add_parser("keep", help="never prune a run", formatter_class=fmt,
                       description="Put a `keep` file in a run's folder: the retention policy never "
                                   "deletes it. `--off` removes the file.\n\nexample:\n"
                                   "  python tools/wii_run.py keep -1\n\nexit codes: 0 done; 2 no "
                                   "single record matches RUN.")
    s.add_argument("run", metavar="RUN")
    s.add_argument("--off", action="store_true", help="let the policy prune it again")
    s.set_defaults(fn=cmd_keep)

    s = sub.add_parser("clean", help="prune old records", formatter_class=fmt,
                       description="Apply the retention policy to .runs/: only when the runs pass "
                                   "the budget, delete the oldest passing runs, then the oldest "
                                   "failing ones, down to 80% of it. Never a run from the last 24 h, "
                                   "the newest 3 of each scenario and target, or a kept run. Also "
                                   "clears the shared cache past its budget. `wii_run.py run` does "
                                   "the same before it starts.\n\nexample:\n"
                                   "  python tools/wii_run.py clean --dry-run\n"
                                   "  python tools/wii_run.py clean --runs-budget-gb 0   # all unprotected\n\n"
                                   "exit codes: 0 done (or nothing to do).")
    s.add_argument("--dry-run", action="store_true", help="say what would go; delete nothing")
    _retention_args(s)
    s.set_defaults(fn=cmd_clean)
    return p


def main(argv=None):
    a = parser().parse_args(argv)
    try:
        return a.fn(a)
    except Abort as e:
        print(f"wii_run.py: {e}", file=sys.stderr)
        return 2


if __name__ == "__main__":
    sys.exit(main())
