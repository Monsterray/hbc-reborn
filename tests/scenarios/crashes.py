"""The agent's crash kinds that tests/wii/wii_agent_safety.py checks through HBC's report
(assert, abort, overflow), here read straight from the crash block in Dolphin's MEM2. Dolphin
only (crashes=True): an app that crashes on purpose can leave a real Wii on libogc's exception
screen until someone power-cycles it.

Build the apps first: `make -C tests/apps/agent_app MODE=assert` (and abort, overflow); a MODE
build crashes with no argv, which Dolphin cannot pass.
"""
from wiikit import scenario

from plugins import hbc_agent  # noqa: F401  registers the steps

DOLPHIN = {"gdb": True, "mmu": True}


@scenario(targets=("dolphin",), timeout=150, crashes=True, dolphin=DOLPHIN)
def crash_assert(run):
    """A failed assert() is kind assert, with the reason file:line: expression."""
    run.boot("tests/apps/agent_app/agent_app-assert.dol")
    run.crash_block(kind="assert", reason=r"^main\.c:\d+: argc == 99$", within=90)


@scenario(targets=("dolphin",), timeout=150, crashes=True, dolphin=DOLPHIN)
def crash_abort(run):
    """abort() is kind abort, with the reason "abort() called"."""
    run.boot("tests/apps/agent_app/agent_app-abort.dol")
    run.expect(r"agent_app: abort\(\)", within=60)
    run.crash_block(kind="abort", reason=r"^abort\(\) called$", within=90)


@scenario(targets=("dolphin",), timeout=150, crashes=True, dolphin=DOLPHIN)
def crash_overflow(run):
    """A runaway recursion is caught by the stack guard: kind stack, "main thread stack overflow"."""
    run.boot("tests/apps/agent_app/agent_app-overflow.dol")
    run.crash_block(kind="stack", reason=r"^main thread stack overflow", within=90)
