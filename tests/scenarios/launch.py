"""Launch stress (tests/wii/wii_launch_stress.py as a scenario): send agent_app and come back to HBC, over and over; after each return HBC must list sd:/ and answer HBCS.
For the random crashes seen with HBC built on libogc 3.2.1 (HBC's Guru Meditation, the network
going quiet, the SD card gone). Wii only: Dolphin runs no HBC to come back to.

    python tools/wii_run.py run tests/scenarios/launch.py --on wii --wii dev
"""
from wiikit import StepFailed, scenario

from plugins import hbc_agent  # noqa: F401  registers the steps

APP = "tests/apps/agent_app/agent_app.dol"
ROUNDS = 25


@scenario(targets=("wii",), timeout=ROUNDS * 60)
def launch_stress(run):
    """Send agent_app `exit` 25 times; after each, HBC is back, lists sd:/ and answers HBCS.

    `wait=False` (hbc.py send --no-wait), as the old test's library send: an app that quits at
    once brings HBC back with its upload counter at 0, which HBC before 1.16.1 (no `uptime_ms`)
    cannot tell from no result, so a waiting send would FAIL after 60 s."""
    run.refuse(r"PANIC|Guru")
    for n in range(1, ROUNDS + 1):
        with run.timed("round_s"):
            run.send(APP, args=["exit"], wait=False)
            run.wait(3)                      # HBC answers for a moment before the app starts
            version = run.hbc_back(within=90)
            sd = run.list_dir("sd:/")
            st = run.agent_status(f"status-{n}.json")
        if not sd:
            raise StepFailed(f"round {n}: sd:/ lists nothing")
        run.note(f"round {n}: HBC {version}, sd:/ {len(sd)} entries, inserted {st.get('inserted')}, "
                 f"heap {st.get('heap_free')}")
    run.measure("rounds", ROUNDS, "rounds", better="higher", min=ROUNDS)


@scenario(targets=("wii",), timeout=240)
def overlay_after_return(run):
    """HBC's HOME overlay opened and closed right after an app returns, and again about 30 s
    later (HOME only; nothing in HBC's menus is chosen); records HBCS "overlay" and "startup"
    for each (the former tests/wii/wii_overlay_return.py, with and without --later)."""
    run.send(APP, args=["stay", "8"])
    run.wait_agent(within=60)
    run.hbc_back(within=90)
    run.wait(1)
    first = open_close(run, "status-after.json")
    run.wait(25)
    later = open_close(run, "status-later.json")
    # metrics, so `wii_run.py compare` lines builds up (HBCS times are microseconds)
    for when, st in (("return", first), ("later", later)):
        run.measure(f"overlay_avg_ms_{when}", st["overlay"]["avg_us"] / 1000, "ms", better="lower")
        run.measure(f"overlay_max_ms_{when}", st["overlay"]["max_us"] / 1000, "ms", better="lower")
    if "first_frame" in (first.get("startup") or {}):
        run.measure("startup_first_frame_ms", first["startup"]["first_frame"], "ms", better="lower")
    run.note(f"startup {first.get('startup')}")


def open_close(run, name):
    """HOME, 4 s, HOME, 1.5 s, then HBCS as NAME; it must report an overlay opening."""
    run.press("Home")
    run.wait(4)
    run.press("Home")
    run.wait(1.5)
    st = run.agent_status(name)
    if not st.get("overlay"):
        raise StepFailed(f"HBCS has no overlay entry after an opening: {sorted(st)}")
    return st
