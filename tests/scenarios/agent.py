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
STOP_REPORT = "sd:/hbctest/agent_stop.txt"


@scenario(targets=("dolphin",), timeout=150, crashes=True, dolphin={"gdb": True, "mmu": True})
def agent_crash_block(run):
    """The agent records a DSI at 0x10 in its crash block in MEM2, with a good check sum."""
    run.boot(CRASH_APP)
    run.expect(r"agent_app: crashing \(crash\)", within=60)
    run.crash_block(elf="tests/apps/agent_app/agent_app-crash.elf", within=90)


@scenario(targets=("wii",), timeout=300, writes=("sd",))
def agent_stop_report(run):
    """hbc_agent_stop() then IOS_ReloadIOS(58): the app's report on sd:/, and no crash in HBC."""
    text = run.report(APP, STOP_REPORT, args=["stop"], within=120,
                      ok=r"^stop 0$", fail=r"^reload -")
    run.check_stop_report(text)
    run.no_crash_report()


@scenario(targets=("wii",), timeout=300, writes=("sd",))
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
    """The agent's lasting memory comes from the top of MEM2, the log target the PC sets while
    the app runs is still HBC's once the app has left, and the app's records stay untouched.
    The former tests/wii/wii_agent_mem2.py as a scenario: `send`, not `boot`, because `hbc.py run` owns
    the log target and would clear it when the app ends."""
    mem2_checks(run, APP)


@scenario(targets=("wii",), timeout=300)
def agent_mem2_libogc2(run):
    """agent_mem2 with agent_app built against libogc2 (`make OGC=libogc2`, devkitPPC r41-2):
    the old test's `--dol agent_app-libogc2.dol`."""
    mem2_checks(run, "tests/apps/agent_app/agent_app-libogc2.dol")


def mem2_checks(run, app):
    run.set_log_target(0)
    run.send(app, args=["mem2", "20"])
    try:
        run.wait_agent(within=60)
        run.check_agent_mem2(run.agent_status("status-running.json"))
        run.set_log_target(4406)            # nobody listens there: only HBC's record of it counts
        run.note(f"the agent's log target: {run.agent_status('status-target.json').get('log')}")
        run.hbc_back(within=120)            # the app leaves by itself after its 20 s
        run.wait(2)
        st = run.agent_status("status-back.json")       # HBCS before HBCL, as the old test
        log = (run.lastlog() or {}).get("text", "")
        if "agent_app: records untouched" not in log:
            raise StepFailed("the app's kept log lacks 'records untouched': " +
                             " | ".join(l for l in log.splitlines() if "records" in l))
        if not (st.get("log") or "").endswith(":4406"):
            raise StepFailed(f"HBC lost the log target the app's stop handed over: {st.get('log')}")
    finally:
        run.set_log_target(0)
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


@scenario(targets=("wii",), timeout=180)
def agent_listen(run):
    """hbc_agent_listen(false) frees 4299 for the app's own server; listen(true) brings the agent
    back (tests/wii/wii_agent_stop.py listen)."""
    run.send(APP, args=["listen"])
    run.wait_agent(within=60)
    run.note(f"the app's server answered {run.app_server(within=30)!r}")
    run.wait_agent(within=15)
    log = (run.lastlog() or {}).get("text", "")
    if "listen(false) 0, bind 0" not in log:
        raise StepFailed("listen(false) or the app's bind failed: " +
                         " | ".join(l for l in log.splitlines() if "listen" in l))
    run.agent_exit()


@scenario(targets=("wii",), timeout=240, writes=("sd",))
def agent_restart(run):
    """hbc_agent_stop() and IOS_ReloadIOS(58), then hbc_agent_init() again: the agent answers
    anew, and the app's report is the stopped one (tests/wii/wii_agent_stop.py restart). Writes
    sd:/hbctest/agent_stop.txt (approved for dev Wiis, 2026-11-10); deletes nothing."""
    before = run.remote_mtime(STOP_REPORT)
    run.send(APP, args=["restart"])
    run.wait(16)                            # the stop, the reload and its 12 s
    run.wait_agent(within=60)
    st = run.agent_status("status-again.json")
    if st.get("uptime_ms", 1 << 30) >= 30000:
        raise StepFailed(f"the agent that answers is not a new one: uptime {st.get('uptime_ms')} ms")
    run.note(f"agent again: uptime {st['uptime_ms']} ms, IOS {st.get('ios')}")
    run.agent_exit()
    after = run.remote_mtime(STOP_REPORT)
    if after is None or (before is not None and after <= before):
        raise StepFailed(f"the app wrote no new {STOP_REPORT} (mtime {before} -> {after})")
    run.collect(STOP_REPORT, "agent_stop.txt")
    run.check_stop_report((run.record.dir / "agent_stop.txt").read_text(errors="replace"))
