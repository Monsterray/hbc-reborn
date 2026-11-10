# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Monty Perrotti (wii-bench)
"""wiikit: run a scenario on Dolphin or a bench Wii and keep one record of each run.

From the wii-bench kit (docs/instruments.md). A project writes scenarios (what to boot, what
to press, what to wait for); the kit's targets carry the rules for each place a scenario can
run: Dolphin in a throwaway profile, or a bench Wii through the queue. Everything is a plugin:

    @scenario(...)   a test: a function that drives one run          (wiikit.registry)
    @step(...)       a verb a scenario can call as run.NAME(...)     (wiikit.registry)
    @target(...)     a place a scenario can run                      (wiikit.registry)
    @comparison(...) a part of `wii_run.py compare`                   (wiikit.registry)
    refuse_writes("nand")  project policy: refuse steps and scenarios marked writes=("nand",)

The command line is wii_run.py, in the project's tools folder (tools/ or scripts/);
`python wii_run.py --help` there lists what it does.
"""
from .registry import (Abort, NotSupported, StepFailed, comparison, refuse_writes,  # noqa: F401
                       scenario, step, target)
from . import compare  # noqa: F401,E402  (registers the metrics comparison, first)
from . import audio  # noqa: F401,E402  (registers audio_collect, audio_matches, tone)
from . import image  # noqa: F401,E402  (registers image_matches, image_changed, image_unchanged, region_luma)

__version__ = "0.1.0"
