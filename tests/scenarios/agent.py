"""sdk/hbc_agent scenarios (kit pilot): the same checks as tests/wii/wii_agent*.py and
tests/dolphin/dolphin_ogc_crash.py, as wii-bench scenarios. The originals stay.

    python tools/wii_run.py run tests/scenarios --on dolphin
    python tools/wii_run.py run tests/scenarios --on wii       # queues itself; the bench Wii

Build the apps first (tests/apps/agent_app: `make`, and `make MODE=crash`).
"""
from wiikit import StepFailed, scenario

from plugins import hbc_agent  # noqa: F401  registers the steps

APP = "tests/apps/agent_app/agent_app.dol"
CRASH_APP = "tests/apps/agent_app/agent_app-crash.dol"


@scenario(targets=("dolphin",), timeout=150, dolphin={"gdb": True, "mmu": True})
def agent_crash_block(run):
    """The agent records a DSI at 0x10 in its crash block in MEM2, with a good check sum."""
    run.boot(CRASH_APP)
    run.expect(r"agent_app: crashing \(crash\)", within=60)
    run.crash_block(elf="tests/apps/agent_app/agent_app-crash.elf", within=90)


@scenario(targets=("wii",), timeout=300)
def agent_stop_report(run):
    """hbc_agent_stop() then IOS_ReloadIOS(58): the app's report on sd:/, and no crash in HBC."""
    text = run.report(APP, "sd:/hbctest/agent_stop.txt", args=["stop"], within=120,
                      ok=r"^stop 0$", fail=r"^reload -")
    run.check_stop_report(text)
    run.no_crash_report()


@scenario(targets=("wii",), timeout=300)
def agent_overlay_save(run):
    """HOME overlay: opens over the app's picture (screenshots), DEV > Save runs the app's hook
    and writes sd:/hbctest/agent_save.txt, which the record keeps; then HOME closes it."""
    run.refuse(r"PANIC|crash")
    run.boot(APP)
    run.wait_agent(within=60)
    run.screenshot("app.png")
    run.press("Home")
    run.expect(r"agent_app: overlay\b", within=15)
    run.screenshot("overlay.png")
    run.strip_darker("app.png", "overlay.png")
    run.press("Left")
    run.press("Left")
    run.press("A")
    run.press("Down")
    run.press("A")
    run.expect(r"agent_app: saved", within=15)
    run.collect("sd:/hbctest/agent_save.txt")
    run.press("Home")
    run.expect(r"agent_app: overlay closed \(0\)", within=15)
    run.screenshot("closed.png")
    run.strip_same("app.png", "closed.png")
    run.agent_exit()


@scenario(targets=("wii",), timeout=300)
def agent_mem2(run):
    """The agent's lasting memory comes from the top of MEM2, the log target the PC sets is
    taken while the app runs, and the app's records there stay untouched.
    Not covered: the old test's last part (the target is still set once HBC is back). `boot`
    runs hbc.py run, which owns the log target and clears it when the app ends; it needs a
    boot that only sends the DOL."""
    run.boot(APP, args=["mem2", "20"])
    run.wait_agent(within=60)
    run.check_agent_mem2(run.agent_status("status-running.json"))
    run.set_log_target(4406)
    st = run.agent_status("status-target.json")
    if not (st.get("log") or "").endswith(":4406"):
        raise StepFailed(f"the agent did not take the log target: {st.get('log')}")
    run.expect(r"agent_app: records untouched", within=60)
    run.wait_exit(within=60)
    run.hbc_back()
    run.no_crash_report()


@scenario(targets=("dolphin",), timeout=150, dolphin={"mmu": True})
def agent_app_overlay(run):
    """In Dolphin (DOL boot, no 4299 traffic): the app starts its agent, HOME opens the overlay
    (the app stops to draw it) and HOME closes it, and the app runs on."""
    run.refuse(r"PANIC|crashing")
    run.boot(APP)
    run.expect(r"agent_app: agent 0", within=60)
    run.expect(r"agent_app: network", within=30)
    run.wait(2)
    run.press("Home")
    run.expect(r"agent_app: overlay\b", within=15)
    run.press("Home")
    run.expect(r"agent_app: overlay closed \(0\)", within=15)
