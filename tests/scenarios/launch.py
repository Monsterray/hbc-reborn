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
    """Send agent_app `stay 2` 25 times; after each, HBC is back, lists sd:/ and answers HBCS.

    The old test sends `exit`. Here the app stays 2 s: `run.send` (hbc.py send) waits for the
    upload's outcome, and an app that quits at once brings HBC back with its upload counter at
    0, which HBC before 1.16.1 (no `uptime_ms`) cannot tell from no result: 60 s, then a FAIL.
    An app whose agent answers is "launched" at once."""
    run.refuse(r"PANIC|Guru")
    for n in range(1, ROUNDS + 1):
        with run.timed("round_s"):
            run.send(APP, args=["stay", "2"])
            version = run.hbc_back(within=90)
            sd = run.list_dir("sd:/")
            st = run.agent_status(f"status-{n}.json")
        if not sd:
            raise StepFailed(f"round {n}: sd:/ lists nothing")
        run.note(f"round {n}: HBC {version}, sd:/ {len(sd)} entries, inserted {st.get('inserted')}, "
                 f"heap {st.get('heap_free')}")
    run.measure("rounds", ROUNDS, "rounds", better="higher", min=ROUNDS)


@scenario(targets=("wii",), timeout=180)
def overlay_after_return(run):
    """HBC's HOME overlay opened and closed right after an app returns (HOME only; nothing in
    HBC's menus is chosen); records HBCS "overlay" and "startup" (tests/wii/wii_overlay_return.py)."""
    run.send(APP, args=["stay", "8"])
    run.wait_agent(within=60)
    run.hbc_back(within=90)
    run.wait(1)
    run.press("Home")
    run.wait(4)
    run.press("Home")
    run.wait(1.5)
    st = run.agent_status("status-after.json")
    if not st.get("overlay"):
        raise StepFailed(f"HBCS has no overlay entry after an opening: {sorted(st)}")
    run.note(f"overlay {st.get('overlay')}; startup {st.get('startup')}")
