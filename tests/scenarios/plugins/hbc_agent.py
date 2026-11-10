"""HBC-specific steps for sdk/hbc_agent's scenarios: what tests/lib/agent_checks.py checks, as
steps a scenario can call. They build on the kit's agent steps (`run.agent_status`,
`run.agent_request`, `run.agent_exit`, `run.crash_report`) and its `symbols` and `region_luma`;
only what knows HBC's formats lives here.

Where the agent is: `run.target.agent_link()` (the kit's `agent` feature): the bench Wii, or this
run's Dolphin when the scenario sets `dolphin={"agent_port": 4299}`.
"""
import pathlib
import re
import struct
import sys
import time

from wiikit import Abort, StepFailed, refuse_writes, step

CRASH_ADDR = 0x91800020
CRASH_WORDS = 3 + 5 + 2 + 2 + 12                # magic .. uptime_ms, frames (hbc_crash_block)
CRASH_CHECK_WORDS = CRASH_WORDS + 5 + 2 + 16    # HBC_CRASH_V2_WORDS
CRASH_SIZE = (CRASH_CHECK_WORDS + 1 + 4) * 4
REASON_AT = CRASH_WORDS * 4 + 20 + 4 + 4
EXC_NAMES = {2: "machine check", 3: "DSI", 4: "ISI", 6: "alignment", 7: "program"}
CRASH_KINDS = {0: "exception", 1: "fatal", 2: "hang", 3: "assert", 4: "abort", 5: "stack"}  # HBC_CRASH_*
KIND_AT = CRASH_WORDS * 4 + 20                  # after app[20]
STRIP = (0, 432, 640, 480)                      # the bottom tenth of a 640x480 screenshot

# hbc-reborn's bench rule: no NAND or USB writes on a real Wii without the owner's OK for that
# exact change. SD writes under sd:/hbctest/ are allowed on dev Wiis (2026-11-10).
refuse_writes("nand", "usb")


def _hbc(run):
    """tools/hbc.py of this project, as a library (HBCV and the wait for HBC, which the kit's
    AgentLink does not offer)."""
    tools = str(pathlib.Path(run.project) / "tools")
    if tools not in sys.path:
        sys.path.insert(0, tools)
    import hbc
    return hbc


def _version(run, link, timeout):
    hbc = _hbc(run)
    old, hbc.PORT = hbc.PORT, link.port
    try:
        return hbc.version(link.host, timeout)
    finally:
        hbc.PORT = old


def _call(run, fn_name, *args):
    """hbc.py's library function FN_NAME(host, *ARGS) against the run's agent link."""
    link, hbc = run.target.agent_link(), _hbc(run)
    old, hbc.PORT = hbc.PORT, link.port
    try:
        return getattr(hbc, fn_name)(link.host, *args)
    except (OSError, hbc.HBCError) as e:
        raise StepFailed(f"{fn_name} from {link.host}:{link.port}: {e}") from e
    finally:
        hbc.PORT = old


@step(needs=("agent",))
def list_dir(run, path="sd:/"):
    """`hbc.py ls PATH` through HBC or the app's agent: the entries' names."""
    if not isinstance(path, str) or not path.startswith(("sd:/", "usb:/")):
        raise Abort(f"list_dir: {path!r} is not an sd:/ or usb:/ path")
    entries = _call(run, "list_dir", path)[0]
    return [name for _type, _size, name in entries]


@step(needs=("agent",))
def remote_mtime(run, path):
    """The modification time hbc.py reports for PATH ("sd:/..."), or None when it is not there.
    Lets a scenario tell a report the app writes now from one an earlier run left, without
    deleting anything."""
    if not isinstance(path, str) or not path.startswith("sd:/"):
        raise Abort(f"remote_mtime: {path!r} is not an sd:/ path")
    hbc = _hbc(run)
    link = run.target.agent_link()
    old, hbc.PORT = hbc.PORT, link.port
    try:
        return hbc.stat_remote(link.host, path).get("mtime")
    except hbc.HBCError:
        return None                         # not there
    except OSError as e:
        raise StepFailed(f"stat {path} from {link.host}:{link.port}: {e}") from e
    finally:
        hbc.PORT = old


@step(needs=("agent",))
def app_server(run, within=30):
    """Wait until the app's own server (agent_app `listen`, after hbc_agent_listen(false)) holds
    the agent's port: a PING there is answered MINE. Returns the reply."""
    import socket
    link = run.target.agent_link()
    end, last = time.monotonic() + within, None
    while time.monotonic() < end:
        try:
            with socket.create_connection((link.host, link.port), timeout=3) as s:
                s.sendall(b"PING" + bytes(12))
                last = s.recv(8)
            if last == b"MINE":
                return last
        except OSError as e:
            last = e
        run.poll()
        time.sleep(0.5)
    raise StepFailed(f"the app's own server did not answer on {link.port} within {within} s ({last!r})")


@step(needs=("agent",))
def wait_agent(run, within=60):
    """Wait until an app's agent (not HBC) answers HBCV; return its version text."""
    link, hbc = run.target.agent_link(), _hbc(run)
    end, last = time.monotonic() + within, None
    while time.monotonic() < end:
        try:
            last = _version(run, link, hbc.POLL_TIMEOUT)
            if hbc.is_agent(last):
                return last
        except (OSError, hbc.HBCError) as e:
            last = e
        run.poll()                          # faults and refused lines still end the run
        time.sleep(0.5)
    raise StepFailed(f"the agent did not answer within {within} s ({last})")


@step(needs=("agent",))
def hbc_back(run, within=90):
    """Wait until HBC itself (not an app's agent) answers HBCV; return its version."""
    link, hbc = run.target.agent_link(), _hbc(run)
    end, last = time.monotonic() + within, None
    while time.monotonic() < end:
        try:
            last = _version(run, link, hbc.POLL_TIMEOUT)
            if not hbc.is_agent(last):
                return last
        except (OSError, hbc.HBCError) as e:
            last = e
        run.poll()
        time.sleep(1)
    raise StepFailed(f"HBC did not answer within {within} s ({last})")


@step(needs=("agent",))
def set_log_target(run, port):
    """HBCN: tell HBC or the agent to copy the app's log to this PC:PORT; 0 clears it."""
    if not isinstance(port, int) or not 0 <= port < 65536:
        raise Abort(f"set_log_target: {port!r} is not a port")
    # The port goes inside the 16-byte header, right after the word (hbc.py: request(wii,
    # b"HBCN" + port)). agent_request pads CODE to 16 bytes and puts PAYLOAD after it, so
    # payload=port would land at offset 16 and the agent would read port 0: a clear.
    run.agent_request(b"HBCN" + struct.pack(">H", port))


@step()
def check_agent_mem2(run, st):
    """HBCS agent_mem is at the top of MEM2, and the status names the SYS arena."""
    mem = st.get("agent_mem", {})
    if not (mem.get("from") == "arena2_top" and int(mem.get("addr", "0"), 16) >= 0x93000000):
        raise StepFailed(f"the agent's lasting memory is not at the top of MEM2: {mem}")
    if not ("arena2_free" in st and "mem2_free" not in st):
        raise StepFailed("status does not name the SYS arena (arena2_free)")


@step()
def check_stop_report(run, text):
    """What agent_app wrote after hbc_agent_stop() and IOS_ReloadIOS(58) (tests/wii/wii_agent_stop.py)."""
    lines = text.splitlines()
    want = {"stop 0", "again 0", "exit_requested 0", "home_pending 0", "home -19", "listen 0"}
    missing = want - set(lines)
    if missing:
        raise StepFailed(f"the report lacks {sorted(missing)}")
    reload = next((l for l in lines if l.startswith("reload ")), "")
    if not reload or reload.startswith("reload -"):
        raise StepFailed(f"IOS_ReloadIOS(58) failed: {reload!r}")
    if " net" not in reload:
        raise StepFailed(f"the reload line has no network statuses: {reload!r}")
    statuses = reload.split("net", 1)[1].split()
    if {"0", "-16"} & set(statuses):
        raise StepFailed(f"the network started after the stop: {statuses}")


@step(needs=("crash",))
def no_crash_report(run):
    """HBC (back from the app) holds no crash report for it."""
    crash = run.crash_report()
    if crash:
        raise StepFailed(f"HBC holds a crash report: {crash}")


def _crash_dict(raw):
    w = struct.unpack(f">{CRASH_WORDS}I", raw[:CRASH_WORDS * 4])
    app = raw[CRASH_WORDS * 4:CRASH_WORDS * 4 + 20].split(b"\0")[0].decode(errors="replace")
    h = lambda v: f"{v:08x}"
    kind = struct.unpack_from(">I", raw, KIND_AT)[0]
    return {"magic": w[0], "kind": CRASH_KINDS.get(kind, f"kind {kind}"), "name": EXC_NAMES.get(w[2], "unknown"), "pc": h(w[3]), "lr": h(w[5]),
            "dar": h(w[8]), "dsisr": h(w[9]), "frames": [h(f) for f in w[12:24] if f], "app": app,
            "reason": raw[REASON_AT:REASON_AT + 64].split(b"\0")[0].decode(errors="replace")}


def _function_range(syms, name):
    """(start, end) of NAME: from its address to the next function's (symbols() has no sizes)."""
    start = syms.get(name)
    if start is None:
        return None
    later = [a for a in syms.values() if a > start]
    return start, min(later) if later else start + 0x1000


@step(needs=("peek",))
def crash_block(run, elf=None, within=60, kind="exception", reason=None):
    """Wait until the agent's crash block (HBCC at 0x91800020, read through the GDB stub) shows
    in guest memory, check its running sum, the app's name and its KIND (exception, fatal, hang,
    assert, abort, stack), and return it as a dict. An exception must be agent_app's DSI store to
    0x10; REASON, a regex, must match the reason. With ELF, the crash's pc must be inside
    agent_app_crash."""
    if kind not in CRASH_KINDS.values():
        raise Abort(f"crash_block: kind {kind!r} is not one of {', '.join(CRASH_KINDS.values())}")
    end = time.monotonic() + within
    raw = b""
    while time.monotonic() < end:
        raw = run.target.peek(CRASH_ADDR, CRASH_SIZE)
        if struct.unpack_from(">I", raw)[0] == 0x48424343:
            break
        run.poll()
        time.sleep(1)
    else:
        raise StepFailed(f"no crash block at {CRASH_ADDR:08x} within {within} s: {raw[:16].hex()}")
    run.peek(CRASH_ADDR, CRASH_SIZE)        # record it (hex in run.json)
    words = struct.unpack(f">{len(raw) // 4}I", raw)
    x = 0x5a17c0de
    for v in words[:CRASH_CHECK_WORDS]:
        x = (((x << 5) | (x >> 27)) & 0xffffffff) ^ v
    if x != words[CRASH_CHECK_WORDS]:
        raise StepFailed(f"crash block check {x:08x} != {words[CRASH_CHECK_WORDS]:08x}")
    crash = _crash_dict(raw)
    if crash["app"] != "agent_app" or crash["kind"] != kind:
        raise StepFailed(f"not agent_app's {kind}: {crash}")
    if kind == "exception" and (crash["name"] != "DSI" or crash["dar"] != "00000010"):
        raise StepFailed(f"not agent_app's store to 0x10: {crash}")
    if reason is not None and not re.search(reason, crash["reason"]):
        raise StepFailed(f"the reason {crash['reason']!r} does not match {reason!r}")
    if elf:
        where = _function_range(run.symbols(str(run.path(elf, "build the crash app"))), "agent_app_crash")
        if where is None:
            raise Abort(f"{elf} has no agent_app_crash symbol")
        if not where[0] <= int(crash["pc"], 16) < where[1]:
            raise StepFailed(f"pc {crash['pc']} is not in agent_app_crash {where[0]:08x}-{where[1]:08x}")
    run.note(f"crash block: {crash}")
    return crash


@step()
def strip_darker(run, before, after, by=20):
    """The overlay's strip (bottom tenth) in AFTER is at least BY luma darker than in BEFORE;
    both are screenshots in the record."""
    a, b = run.region_luma(before, STRIP), run.region_luma(after, STRIP)
    if not b < a - by:
        raise StepFailed(f"the strip did not appear (luma {a:.0f} -> {b:.0f})")


@step()
def strip_same(run, before, after, within=8):
    """The bottom tenth of AFTER is within WITHIN luma of BEFORE: the app's picture is back."""
    a, b = run.region_luma(before, STRIP), run.region_luma(after, STRIP)
    if abs(a - b) >= within:
        raise StepFailed(f"the app's picture did not come back (luma {a:.0f} -> {b:.0f})")
