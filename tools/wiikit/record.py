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

    def artifact(self, name, path):
        self.data["artifacts"][name] = str(pathlib.Path(path).relative_to(self.dir))
        self.save()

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


def resolve(root, ref):
    """A run by its folder name, a unique prefix of it, a path, or -N (the Nth from last)."""
    runs = load_runs(root)
    if ref.startswith("-") and ref[1:].isdigit():
        return runs[-int(ref[1:])] if 0 < int(ref[1:]) <= len(runs) else None
    p = pathlib.Path(ref)
    if (p / "run.json").is_file():
        d = json.loads((p / "run.json").read_bytes())
        d["_dir"] = str(p)
        return d
    hits = [r for r in runs if r["id"] == ref] or [r for r in runs if r["id"].startswith(ref)]
    return hits[0] if len(hits) == 1 else None
