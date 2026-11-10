# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Monty Perrotti (wii-bench)
"""`wii_run.py compare`: every registered comparison (wiikit.registry.comparison) on two records.

The kit's own are "metrics" (here), "audio" (wiikit.audio) and "images" (wiikit.image); a project
adds its own with @comparison in a module its scenarios import, as it adds steps.
"""
from . import record
from .registry import COMPARISONS, comparison


@comparison("metrics")
def compare_metrics(old, new):
    """Each metric both records hold: the old and new value, the change and whether it is better."""
    mx, my = old.get("metrics") or {}, new.get("metrics") or {}
    if not (mx or my):
        return None
    lines = ["metrics:"]
    for name in dict.fromkeys([*mx, *my]):
        p, q = mx.get(name), my.get(name)
        if not (p and q):
            lines.append(f"  {name:24} {'only in the first' if p else 'only in the second'}")
            continue
        if p["unit"] != q["unit"] or p["better"] != q["better"]:
            lines.append(f"  {name:24} not comparable: {p['unit']} ({p['better']}) vs {q['unit']} ({q['better']})")
            continue
        pct, word = record.metric_change(p["value"], q["value"], q["better"])
        change = "" if pct is None else f" ({pct:+.1f}%)"
        note = ""
        if p.get("functional_only") or q.get("functional_only"):
            note = "  [functional only: a Dolphin number says nothing about the console]"
        elif (p.get("context") or {}).get("target") != (q.get("context") or {}).get("target"):
            note = "  [different targets]"
        lines.append(f"  {name:24} {p['value']:g} -> {q['value']:g} {q['unit']}{change}  {word}{note}")
    return lines


def _takes_options(fn):
    import inspect
    return len(inspect.signature(fn).parameters) >= 3


def compare_all(old, new, opts=None):
    """The lines of every registered comparison, in registration order. One that raises gives a
    line saying so; the others still run."""
    lines = []
    for name, fn in COMPARISONS.items():
        try:
            out = fn(old, new, opts or {}) if _takes_options(fn) else fn(old, new)
        except Exception as e:
            out = [f"{name}: comparison failed: {type(e).__name__}: {e}"]
        lines += out or []
    return lines
