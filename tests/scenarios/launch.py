"""Launch stress (tests/wii/wii_launch_stress.py as a scenario): send agent_app with `exit`
and come back to HBC, over and over; after each return HBC must list sd:/ and answer HBCS.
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
    """Send agent_app `exit` 25 times; after each, HBC is back, lists sd:/ and answers HBCS."""
    run.refuse(r"PANIC|Guru")
    for n in range(1, ROUNDS + 1):
        with run.timed("round_s"):
            run.send(APP, args=["exit"])
            run.wait(3)                      # HBC answers for a moment before the app starts
            version = run.hbc_back(within=90)
            sd = run.list_dir("sd:/")
            st = run.agent_status(f"status-{n}.json")
        if not sd:
            raise StepFailed(f"round {n}: sd:/ lists nothing")
        run.note(f"round {n}: HBC {version}, sd:/ {len(sd)} entries, inserted {st.get('inserted')}, "
                 f"heap {st.get('heap_free')}")
    run.measure("rounds", ROUNDS, "rounds", better="higher", min=ROUNDS)
