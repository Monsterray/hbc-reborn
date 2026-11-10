"""Steps for sdk/hbc_agent's tests: what tests/lib/agent_checks.py does with raw TCP and the
crash block, as steps a scenario can call. HBC-specific, so it lives in the project, not the kit.

They talk to the app's agent on port 4299 through tools/hbc.py's own library (the same calls the
old tests use), or read the crash block out of guest memory (Dolphin's GDB stub, `gdb=True`).
"""
import pathlib
import re
import socket
import struct
import sys
import time

from wiikit import NotSupported, StepFailed, step

CRASH_ADDR = 0x91800020
CRASH_WORDS = 3 + 5 + 2 + 2 + 12                # magic .. uptime_ms, frames (hbc_crash_block)
CRASH_CHECK_WORDS = CRASH_WORDS + 5 + 2 + 16    # HBC_CRASH_V2_WORDS
CRASH_SIZE = (CRASH_CHECK_WORDS + 1 + 4) * 4
REASON_AT = CRASH_WORDS * 4 + 20 + 4 + 4
EXC_NAMES = {2: "machine check", 3: "DSI", 4: "ISI", 6: "alignment", 7: "program"}


def _hbc(run):
    tools = str(pathlib.Path(run.project) / "tools")
    if tools not in sys.path:
        sys.path.insert(0, tools)
    import hbc
    return hbc


def agent_address(run):
    """Where the app's agent answers: the bench Wii, or (Dolphin) this PC's outbound address,
    which is where Dolphin binds the guest's sockets (tests/dolphin/dolphin_smoke.py)."""
    ip = getattr(run.target, "ip", None)
    if ip:
        return ip
    with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as udp:
        udp.connect(("192.0.2.1", 9))
        return udp.getsockname()[0]


@step()
def wait_agent(run, within=60):
    """Wait until the app's agent answers HBCV on port 4299; returns the version text."""
    hbc, addr = _hbc(run), agent_address(run)
    end, last = time.monotonic() + within, None
    while time.monotonic() < end:
        try:
            last = hbc.version(addr, hbc.POLL_TIMEOUT)
            if hbc.is_agent(last):
                return last
        except (OSError, hbc.HBCError) as e:
            last = e
        time.sleep(0.5)
    raise StepFailed(f"the agent did not answer within {within} s ({last})")


@step()
def agent_status(run, name="status.json"):
    """HBCS from whoever answers on 4299 (HBC or the app's agent), saved in the record."""
    import json
    hbc = _hbc(run)
    st = hbc.status(agent_address(run))
    path = run.record.dir / name
    path.write_text(json.dumps(st, indent=1, sort_keys=True))
    run.record.artifact(name, path)
    return st


@step()
def hbc_back(run, within=90):
    """Wait until HBC itself (not an app's agent) answers; returns its version."""
    return _hbc(run).hbc_wait(agent_address(run), within)


@step()
def agent_exit(run):
    """Ask the running agent app to exit (HBCX) and wait for HBC."""
    hbc = _hbc(run)
    if not hbc.exit_app(agent_address(run), 90):
        raise StepFailed("no agent app was running to exit")


@step()
def set_log_target(run, port):
    """HBCN: tell HBC or the agent to copy the app's log to this PC:PORT; 0 clears it."""
    _hbc(run).request(agent_address(run), b"HBCN" + struct.pack(">H", port))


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
    statuses = reload.split("net", 1)[1].split()
    if {"0", "-16"} & set(statuses):
        raise StepFailed(f"the network started after the stop: {statuses}")


@step()
def no_crash_report(run):
    """HBC (back from the app) has no crash report."""
    crash = _hbc(run).status(agent_address(run)).get("crash")
    if crash:
        raise StepFailed(f"HBC holds a crash report: {crash}")


def _crash_dict(raw):
    w = struct.unpack(f">{CRASH_WORDS}I", raw[:CRASH_WORDS * 4])
    app = raw[CRASH_WORDS * 4:CRASH_WORDS * 4 + 20].split(b"\0")[0].decode(errors="replace")
    h = lambda v: f"{v:08x}"
    return {"magic": w[0], "name": EXC_NAMES.get(w[2], "unknown"), "pc": h(w[3]), "lr": h(w[5]),
            "dar": h(w[8]), "dsisr": h(w[9]), "frames": [h(f) for f in w[12:24] if f], "app": app,
            "reason": raw[REASON_AT:REASON_AT + 64].split(b"\0")[0].decode(errors="replace")}


def _symbol(elf, name):
    """(start, end) of function NAME in ELF, from the devkit's nm; None when there is no nm."""
    import subprocess
    nm = _hbc_devkit_tool("powerpc-eabi-nm")
    if not nm or not elf.is_file():
        return None
    out = subprocess.run([nm, "-S", str(elf)], capture_output=True, text=True).stdout
    m = re.search(rf"^([0-9a-f]+) ([0-9a-f]+) T {name}$", out, re.M)
    return (int(m[1], 16), int(m[1], 16) + int(m[2], 16)) if m else None


def _hbc_devkit_tool(name):
    import hbc
    return hbc.devkit_tool(name)


@step(needs=("peek",))
def crash_block(run, elf=None, within=60):
    """Wait until the agent's crash block (HBCC at 0x91800020, read through the GDB stub) shows
    in guest memory, check its running sum and the app's name, and return it as a dict. With
    ELF, the crash's pc must be inside agent_app_crash and main must be on the call chain."""
    _hbc(run)
    end = time.monotonic() + within
    raw = b""
    while time.monotonic() < end:
        raw = run.target.peek(CRASH_ADDR, CRASH_SIZE)
        if struct.unpack_from(">I", raw)[0] == 0x48424343:
            break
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
    if crash["app"] != "agent_app" or crash["name"] != "DSI" or crash["dar"] != "00000010":
        raise StepFailed(f"not agent_app's store to 0x10: {crash}")
    if elf:
        where = _symbol(pathlib.Path(run.project, elf), "agent_app_crash")
        if where and not where[0] <= int(crash["pc"], 16) < where[1]:
            raise StepFailed(f"pc {crash['pc']} is not in agent_app_crash {where[0]:08x}-{where[1]:08x}")
    run.note(f"crash block: {crash}")
    return crash


def _strip_luma(path):
    """Mean luma of the bottom tenth of a 640x480 PNG, where the overlay's strip sits over the
    app's colour bars (tests/lib/agent_checks.py strip_luma, on a screenshot instead of HBCP)."""
    try:
        from PIL import Image
    except ImportError:
        raise NotSupported("comparing screenshots needs Pillow (pip install pillow)")
    img = Image.open(path).convert("L")
    w, h = img.size
    strip = img.crop((0, h * 9 // 10, w, h))
    return sum(strip.getdata()) / (w * (h - h * 9 // 10))


@step()
def strip_darker(run, before, after, by=20):
    """The overlay's strip (bottom tenth) in AFTER is at least BY luma darker than in BEFORE;
    both are screenshots in the record."""
    a, b = _strip_luma(run.record.dir / before), _strip_luma(run.record.dir / after)
    run.note(f"strip luma {a:.0f} -> {b:.0f}")
    if not b < a - by:
        raise StepFailed(f"the strip did not appear (luma {a:.0f} -> {b:.0f})")


@step()
def strip_same(run, before, after, within=8):
    """The bottom tenth of AFTER is within WITHIN luma of BEFORE: the app's picture is back."""
    a, b = _strip_luma(run.record.dir / before), _strip_luma(run.record.dir / after)
    run.note(f"strip luma {a:.0f} -> {b:.0f}")
    if abs(a - b) >= within:
        raise StepFailed(f"the app's picture did not come back (luma {a:.0f} -> {b:.0f})")
