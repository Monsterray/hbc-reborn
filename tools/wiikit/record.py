# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Monty Perrotti (wii-bench)
"""The run record: one folder per run, the same for every target.

    .runs/<time>-<scenario>-<target>/
        run.json        what ran, where, with which build and settings, every step, the verdict
        <image>         a copy of the binary that ran, so a later rebuild cannot change it
        target.log      the target's own log (Dolphin's log, or the app's network log)
        ...             files the scenario collected (run.collect, run.artifact)

`run.json` has a `layer` field ("dolphin", "wii"): testing-layers.md asks every result to
say where it came from, and this is where tools read it.
"""
import hashlib
import json
import os
import pathlib
import platform
import shutil
import time

VERDICT_EXIT = {"PASS": 0, "FAIL": 1, "SKIP": 0, "ERROR": 2}
BETTER = ("higher", "lower")


def median(xs):
    s = sorted(xs)
    n = len(s)
    return s[n // 2] if n % 2 else (s[n // 2 - 1] + s[n // 2]) / 2


def metric_change(old, new, better):
    """(percent change or None, "better"/"worse"/"same") from OLD to NEW, for a metric whose
    BETTER is "higher" or "lower"."""
    if new == old:
        return 0.0, "same"
    pct = (new - old) / abs(old) * 100 if old else None
    up = new > old
    return pct, "better" if up == (better == "higher") else "worse"


def runs_root(project):
    return pathlib.Path(os.environ.get("WIIKIT_RUNS") or pathlib.Path(project) / ".runs")


def sha256(path):
    h = hashlib.sha256()
    with open(path, "rb") as f:
        for chunk in iter(lambda: f.read(1 << 20), b""):
            h.update(chunk)
    return h.hexdigest()


class RunRecord:
    def __init__(self, root, scenario, target):
        stamp = time.strftime("%Y%m%d-%H%M%S")
        base = pathlib.Path(root) / f"{stamp}-{scenario.name}-{target}"
        self.dir, n = base, 1
        while self.dir.exists():
            n += 1
            self.dir = base.with_name(f"{base.name}-{n}")
        self.dir.mkdir(parents=True)
        self.t0 = time.monotonic()
        self.data = {
            "id": self.dir.name, "scenario": scenario.name, "file": str(scenario.file),
            "layer": target, "target": {}, "host": platform.node(),
            "started": time.strftime("%Y-%m-%dT%H:%M:%S"), "ended": None, "seconds": None,
            "verdict": None, "reason": "", "image": None, "steps": [], "artifacts": {},
            "job": os.environ.get("WII_BENCH_JOB") or None,
        }
        self.save()

    def keep_image(self, path):
        """Copy the binary into the record and note its hash; return the copy's path."""
        path = pathlib.Path(path)
        copy = self.dir / path.name
        shutil.copy2(path, copy)
        self.data["image"] = {"name": path.name, "source": str(path), "bytes": copy.stat().st_size,
                              "sha256": sha256(copy)}
        return copy

    def step(self, name, args, status, seconds, detail="", depth=0):
        """A finished step. A step another step called has depth 1 or more and is recorded
        before its caller (which finishes later); `wii_run.py show` indents it."""
        self.data["steps"].append({"step": name, "args": args, "status": status,
                                   "seconds": round(seconds, 2), "detail": detail, "depth": depth})
        self.save()

    def metric(self, name, value, unit, better, lo=None, hi=None):
        """Add one sample of metric NAME. The entry's value is the median of its samples.
        The bounds are only stored; metric_violations() checks them on the final median."""
        if better not in BETTER:
            raise ValueError(f"metric {name!r}: better= must be 'higher' or 'lower', not {better!r}")
        if isinstance(value, bool) or not isinstance(value, (int, float)) or value != value \
                or value in (float("inf"), float("-inf")):
            raise ValueError(f"metric {name!r}: the value must be a finite number, not {value!r}")
        m = self.data.setdefault("metrics", {}).get(name)
        if m is None:
            t = self.data.get("target") or {}
            kind = self.data.get("layer")
            ctx = {"target": kind}
            if t.get("dolphin"):
                ctx["dolphin"] = t["dolphin"]
            if t.get("hbc_py"):
                ctx["hbc_tool"] = t["hbc_py"]
            m = self.data["metrics"][name] = {
                "value": None, "unit": unit, "better": better, "samples": [],
                "functional_only": kind == "dolphin", "context": ctx}
        elif (m["unit"], m["better"]) != (unit, better):
            raise ValueError(f"metric {name!r} was first measured in {m['unit']!r}, better="
                             f"{m['better']!r}; a repeat must say the same")
        if lo is not None:
            m["min"] = lo
        if hi is not None:
            m["max"] = hi
        m["samples"].append(value)
        m["value"] = median(m["samples"])
        self.save()

    def metric_violations(self):
        """Messages for every metric whose final median is outside its bounds (checked once, when
        the scenario ends)."""
        out = []
        for name, m in (self.data.get("metrics") or {}).items():
            if m.get("value") is None:
                continue
            if m.get("min") is not None and m["value"] < m["min"]:
                out.append(f"{name} = {m['value']:g} {m['unit']} is below its minimum {m['min']:g}")
            if m.get("max") is not None and m["value"] > m["max"]:
                out.append(f"{name} = {m['value']:g} {m['unit']} is above its maximum {m['max']:g}")
        return out

    def check(self, name, status, detail=""):
        """A soft check, in the order it finished (see Session.check)."""
        self.data.setdefault("checks", []).append({"name": name, "status": status, "detail": detail})
        self.save()

    def artifact(self, name, path):
        self.data["artifacts"][name] = str(pathlib.Path(path).relative_to(self.dir))
        self.save()

    def unique_name(self, name, source=None):
        """NAME, or NAME-2, NAME-3 ... (before the extension) when the record already has an
        artifact or a file of that name. SOURCE, a file that is already NAME in the record's
        folder, does not count as taking it."""
        stem, n, use = pathlib.Path(name), 1, name
        while use in self.data["artifacts"] or (
                (self.dir / use).exists() and (self.dir / use) != (source and pathlib.Path(source))):
            n += 1
            use = f"{stem.stem}-{n}{stem.suffix}"
        return use

    def keep(self, name, data):
        """Put DATA (bytes, text, or the path of a file) into the record as artifact NAME, or
        NAME-2, NAME-3 ... when the run already kept that name. Returns the name used."""
        source = pathlib.Path(data) if isinstance(data, pathlib.Path) else None
        use = self.unique_name(name, source)
        dest = self.dir / use
        if source is None:
            dest.write_bytes(data.encode() if isinstance(data, str) else bytes(data))
        elif source != dest:
            shutil.copy2(source, dest)
        self.artifact(use, dest)
        return use

    def finish(self, verdict, reason):
        self.data.update(verdict=verdict, reason=reason, ended=time.strftime("%Y-%m-%dT%H:%M:%S"),
                         seconds=round(time.monotonic() - self.t0, 1))
        self.save()

    def save(self):
        (self.dir / "run.json").write_bytes(json.dumps(self.data, indent=2).encode() + b"\n")


def load_runs(root):
    """Every run.json under ROOT, oldest first."""
    out = []
    for p in sorted(pathlib.Path(root).glob("*/run.json")):
        try:
            d = json.loads(p.read_bytes())
        except ValueError:
            continue
        d["_dir"] = str(p.parent)
        out.append(d)
    return out


def resolve(root, ref, exclude=None):
    """A run by its folder name, a unique prefix of it, a path, or -N (the Nth from last).
    A run being made is already in ROOT, so -1 is that run itself unless EXCLUDE names its id
    (Session.baseline does)."""
    ref = str(ref)
    runs = [r for r in load_runs(root) if r["id"] != exclude]
    if ref.startswith("-") and ref[1:].isdigit():
        return runs[-int(ref[1:])] if 0 < int(ref[1:]) <= len(runs) else None
    p = pathlib.Path(ref)
    if (p / "run.json").is_file():
        d = json.loads((p / "run.json").read_bytes())
        d["_dir"] = str(p)
        return d
    hits = [r for r in runs if r["id"] == ref] or [r for r in runs if r["id"].startswith(ref)]
    return hits[0] if len(hits) == 1 else None
