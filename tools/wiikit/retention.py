# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Monty Perrotti (wii-bench)
"""Keep .runs/ from growing without limit, without deleting what a diagnosis may still need.

Pruning starts only when the run folders together pass a size budget (default 20 GB), and then
stops at 80% of it. What it may delete, oldest first: passing and skipped runs, then failing
and ERROR ones. What it never touches:
  - a run from the last 24 hours;
  - the newest 3 runs of each scenario and target;
  - a run with a `keep` file in its folder (`wii_run.py keep RUN` writes it).
A passing run is small already (Dolphin deletes its profile at the end), so the budget is
mostly spent by failing runs, whose profile is kept for debugging.

The shared caches in .runs/.cache (compiled shaders) have a budget of their own: past it, they
are cleared whole (they rebuild by themselves).

Settings: environment WIIKIT_RUNS_BUDGET_GB, WIIKIT_CACHE_BUDGET_GB, WIIKIT_PROTECT_HOURS,
WIIKIT_KEEP_NEWEST; the command line (`--runs-budget-gb`, ...) wins.
"""
import os
import pathlib
import shutil
import time

from .dolphin import tree_bytes
from .record import load_runs

KEEP = "keep"
GB = 1000 ** 3
LOW_WATER = 0.8
DEFAULTS = {"runs_budget_gb": 20.0, "cache_budget_gb": 2.0, "protect_hours": 24.0, "keep_newest": 3}
ENV = {"runs_budget_gb": "WIIKIT_RUNS_BUDGET_GB", "cache_budget_gb": "WIIKIT_CACHE_BUDGET_GB",
       "protect_hours": "WIIKIT_PROTECT_HOURS", "keep_newest": "WIIKIT_KEEP_NEWEST"}
PASSING = ("PASS", "SKIP")


def limits(**given):
    """The settings: GIVEN (None means not given), else the environment, else the default."""
    out = {}
    for k, default in DEFAULTS.items():
        v = given.get(k)
        if v is None and os.environ.get(ENV[k]):
            v = os.environ[ENV[k]]
        out[k] = type(default)(float(v)) if v is not None else default
    return out


def run_time(run, folder):
    """When a run started (seconds since the epoch): its record's own stamp, else the file's."""
    try:
        return time.mktime(time.strptime(run["started"], "%Y-%m-%dT%H:%M:%S"))
    except (KeyError, TypeError, ValueError):
        try:
            return (pathlib.Path(folder) / "run.json").stat().st_mtime
        except OSError:
            return 0.0


def is_kept(folder):
    return (pathlib.Path(folder) / KEEP).exists()


def survey(root):
    """One dict per run (oldest first): run, dir, bytes, t, kept."""
    out = []
    for r in load_runs(root):
        d = pathlib.Path(r["_dir"])
        out.append({"run": r, "dir": d, "bytes": tree_bytes(d), "t": run_time(r, d),
                    "kept": is_kept(d)})
    out.sort(key=lambda i: i["t"])
    return out


def plan(root, lim, now=None, items=None):
    """What to delete: {"total", "budget", "target", "victims", "protected"}. Nothing is
    chosen while the run folders are within the budget."""
    now = time.time() if now is None else now
    items = survey(root) if items is None else items
    total = sum(i["bytes"] for i in items)
    budget = lim["runs_budget_gb"] * GB
    newest = set()
    groups = {}
    for i in items:
        groups.setdefault((i["run"].get("scenario"), i["run"].get("layer")), []).append(i)
    for g in groups.values():
        newest.update(id(i) for i in sorted(g, key=lambda i: i["t"], reverse=True)[:lim["keep_newest"]])
    protected, free = [], []
    for i in items:
        young = now - i["t"] < lim["protect_hours"] * 3600
        if i["kept"] or young or id(i) in newest:
            protected.append(i)
        else:
            free.append(i)
    free.sort(key=lambda i: (i["run"].get("verdict") not in PASSING, i["t"]))
    target = budget * LOW_WATER
    victims, left = [], total
    if total > budget:
        for i in free:
            if left <= target:
                break
            victims.append(i)
            left -= i["bytes"]
    return {"total": total, "budget": budget, "target": target, "victims": victims,
            "protected": protected, "left": left}


def _mb(n):
    return f"{n / 1e6:.1f} MB" if n < GB else f"{n / GB:.2f} GB"


def prune(root, lim, dry_run=False, say=None, now=None):
    """Apply the policy to ROOT's runs and its shared cache; one line says what went and why.
    Returns the number of runs deleted (or that would be)."""
    say = say or print
    p = plan(root, lim, now)
    v = p["victims"]
    if v:
        n_pass = sum(1 for i in v if i["run"].get("verdict") in PASSING)
        freed = sum(i["bytes"] for i in v)
        if not dry_run:
            for i in v:
                shutil.rmtree(i["dir"], ignore_errors=True)
        say(f"{'would prune' if dry_run else 'pruned'} {len(v)} runs ({n_pass} passing, "
            f"{len(v) - n_pass} failing), {_mb(freed)}: the runs were {_mb(p['total'])}, over the "
            f"{_mb(p['budget'])} budget; down to {_mb(p['left'])}; {len(p['protected'])} runs "
            f"protected (last {lim['protect_hours']:g} h, newest {lim['keep_newest']} per scenario "
            f"and target, or marked keep)")
        if p["left"] > p["target"]:
            say(f"  still over {_mb(p['target'])}: the rest are protected")
        if dry_run:
            for i in v:
                say(f"  {i['run']['id']}  {i['run'].get('verdict')}  {_mb(i['bytes'])}")
    elif p["total"] > p["budget"]:
        say(f"not pruned: the runs are {_mb(p['total'])}, over the {_mb(p['budget'])} budget, but "
            f"all {len(p['protected'])} are protected (last {lim['protect_hours']:g} h, newest "
            f"{lim['keep_newest']} per scenario and target, or marked keep)")
    _prune_cache(pathlib.Path(root) / ".cache", lim, dry_run, say, now)
    return len(v)


def _prune_cache(cache, lim, dry_run, say, now=None):
    if not cache.exists():
        return
    size = tree_bytes(cache)
    if size <= lim["cache_budget_gb"] * GB:
        return
    now = time.time() if now is None else now
    if any(now - f.stat().st_mtime < 7200 for f in cache.glob("*.lock")):
        say(f"shared caches are {_mb(size)}, over the {lim['cache_budget_gb']:g} GB budget, but a "
            f"run holds one: not cleared")
        return
    if not dry_run:
        for child in cache.iterdir():
            if child.is_dir() and not child.is_symlink():
                shutil.rmtree(child, ignore_errors=True)
            else:
                child.unlink(missing_ok=True)
    say(f"{'would clear' if dry_run else 'cleared'} the shared caches in {cache}: {_mb(size)}, over "
        f"the {lim['cache_budget_gb']:g} GB budget (shaders compile again on the next visual run)")
