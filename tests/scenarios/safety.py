"""The agent's safety tools (sdk/hbc_agent/safety.c) that end without a crash:
tests/wii/wii_agent_safety.py's mallocfail, flip and reset, as scenarios. Wii only: each mode
is chosen by argv, which Dolphin cannot pass.

The old test's assert, abort, deadlock and overflow crash the app on purpose, and optin changes
HBC's reload stub in memory: they stay in the old test and are not run on a real Wii here.

    python tools/wii_run.py run tests/scenarios/safety.py --on wii --wii dev
"""
from wiikit import StepFailed, scenario

from plugins import hbc_agent  # noqa: F401  registers the steps

APP = "tests/apps/agent_app/agent_app.dol"


def status_of(run, args, settle, name):
    """Send agent_app ARGS, wait for its agent, let SETTLE seconds pass, return HBCS; the app
    is asked to exit afterwards."""
    run.send(APP, args=args)
    run.wait_agent(within=60)
    run.wait(settle)
    st = run.agent_status(name)
    run.agent_exit()
    return st


@scenario(targets=("wii",), timeout=180)
def safety_mallocfail(run):
    """A failed malloc(1.5 GB) is counted in HBCS safety.alloc_failures with its size."""
    fails = status_of(run, ["mallocfail"], 4, "status-mallocfail.json")["safety"]["alloc_failures"]
    if not (fails and fails["count"] >= 1 and fails["last_size"] == 1536 << 20):
        raise StepFailed(f"alloc_failures: {fails}")
    run.note(f"alloc_failures {fails}")


@scenario(targets=("wii",), timeout=300)
def safety_flip(run):
    """HBCS safety.frames: about 60 fps flipping every frame, 30 every second frame, and a
    single buffer with 0 fps when the app never flips."""
    rows = {}
    for n in (1, 2, 0):
        rows[n] = status_of(run, ["flip", str(n)], 5, f"status-flip{n}.json")["safety"]["frames"]
    run.measure("fps_flip1", rows[1]["fps"], "fps", better="higher", min=58, max=61)
    run.measure("fps_flip2", rows[2]["fps"], "fps", better="higher", min=29, max=31)
    if not (rows[0]["single_buffer"] and rows[0]["fps"] == 0):
        raise StepFailed(f"never flipping: {rows[0]}")
    run.note(f"frames: flip 1 {rows[1]}, flip 2 {rows[2]}, never {rows[0]}")


@scenario(targets=("wii",), timeout=180)
def safety_reset(run):
    """The Reset callback the agent installs exits to HBC: no crash report, and the kept log
    says why: exit, "Reset pressed"."""
    run.send(APP, args=["reset"])
    # The app presses Reset 2 s after it starts, often before send returns: no wait for its
    # agent (the old test's "a quick crash can be over before the agent is ever seen"); the
    # kept log shows it ran.
    run.hbc_back(within=60)
    run.wait(1)
    run.no_crash_report()
    kept = run.lastlog() or {}
    if kept.get("app") != "agent_app":
        raise StepFailed(f"the kept log is not agent_app's: {kept.get('app')!r}")
    if kept.get("why") != "exit" or "Reset pressed" not in kept.get("text", ""):
        raise StepFailed(f"kept log: why {kept.get('why')!r}, text ends "
                         f"{kept.get('text', '')[-200:]!r}")
