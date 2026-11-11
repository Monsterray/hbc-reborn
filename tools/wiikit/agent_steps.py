# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Monty Perrotti (wii-bench)
"""Steps that talk to hbc-reborn's agent (TCP 4299): HBC itself, or an app built with the agent
SDK. Docs: docs/instruments-agent.md.

  run.agent_status()               HBCS: the status as a dict (kept as status.json)
  run.agent_request(header, payload) one raw request (header: word + header args, 1-16 bytes)
  run.agent_exit(within=90)        HBCX: ask the app to leave, wait for HBC
  run.lastlog()                    HBCL: the kept log of the last app (kept as lastlog.json)
  run.send(image, args=())         upload and launch without owning the network log (feature send)

The protocol is hbc.py's own: this module loads the tools/hbc.py the target already uses
(wii_targets.HBC_TOOL) as a library and calls its status, request, exit_app and lastlog. Nothing
of the protocol is copied here. A target gives the steps its address with `agent_link()`: the
bench Wii (HBC_PORT, default 4299), or this run's own Dolphin on the port the scenario named
(dolphin option agent_port, checked free before boot).

Moved into the kit from hbc-reborn's tests/scenarios/plugins/hbc_agent.py (same author).
These register themselves when wiikit.steps is imported.
"""
import importlib.util
import inspect
import json
import threading

from .registry import Abort, NotSupported, StepFailed, step

_LIBS = {}
_LOCK = threading.Lock()        # hbc.PORT is one module global: one call at a time


def load_hbc(tool):
    """tools/hbc.py as a module (cached). hbc.py has no import-time side effects but reading
    $HBC_PORT, so a library call is the same call the CLI makes."""
    key = str(tool)
    if key not in _LIBS:
        spec = importlib.util.spec_from_file_location("wiikit_hbc", key)
        mod = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(mod)
        _LIBS[key] = mod
    return _LIBS[key]


class AgentLink:
    """The agent at HOST:PORT, through hbc.py's library. GUARD, if given, is called before each
    call and may raise StepFailed (Dolphin: the listener must be this run's own)."""

    def __init__(self, tool, host, port, guard=None):
        self.tool, self.host, self.port, self.guard = tool, host, int(port), guard

    def _do(self, what, fn, *args, **kw):
        if self.guard:
            self.guard()
        lib = load_hbc(self.tool)
        with _LOCK:
            old, lib.PORT = lib.PORT, self.port
            try:
                return fn(lib)(self.host, *args, **kw)
            except (OSError, lib.HBCError) as e:
                raise StepFailed(f"{what} from {self.host}:{self.port}: {e}") from e
            finally:
                lib.PORT = old

    def status(self):
        return self._do("HBCS", lambda lib: lib.status)

    def request(self, code, payload=b"", timeout=None):
        kw = {} if timeout is None else {"timeout": timeout}
        return self._do(f"request {code!r}", lambda lib: lib.request, code, payload, **kw)

    def exit_app(self, seconds):
        return self._do("HBCX", lambda lib: lib.exit_app, seconds)

    def lastlog(self):
        return self._do("HBCL", lambda lib: lib.lastlog)

    def version(self):
        """HBCV: the agent's version string (hbc.py's `version`)."""
        return self._do("HBCV", lambda lib: lib.version)


@step(needs=("agent",))
def agent_status(run, name="status.json"):
    """HBCS from whoever answers on the agent port (HBC, or the app's agent): the status as a
    dict. The record keeps it as NAME (status-2.json ... for later calls)."""
    st = run.target.agent_link().status()
    run.record.keep(name, json.dumps(st, indent=1, sort_keys=True).encode() + b"\n")
    return st


@step(needs=("agent",))
def agent_request(run, code, payload=b"", timeout=None):
    """One raw request. The first argument (named CODE, used positionally) is the HEADER: 1 to 16
    bytes, the request word plus any header arguments the request carries, or a str; it is padded
    with zeros to 16 bytes. PAYLOAD is what follows the 16 bytes. Returns the reply body as
    bytes. A negative reply status is a FAIL (hbc.py's HBCError). Example: HBCN carries its port
    in the header: run.agent_request(b"HBCN" + struct.pack(">H", 4300)) sets the log target."""
    if isinstance(code, str):
        code = code.encode("ascii")
    if not code or len(code) > 16:
        raise Abort(f"request header {code!r}: 1 to 16 bytes (a 4-letter code such as b'HBCS', "
                    f"plus any header arguments)")
    return run.target.agent_link().request(bytes(code), bytes(payload or b""), timeout)


@step(needs=("agent",))
def agent_exit(run, within=90):
    """Ask the running agent app to exit (HBCX) and wait up to WITHIN seconds for HBC. FAIL when
    no agent app was running or HBC did not come back."""
    if not run.target.agent_link().exit_app(within):
        raise StepFailed("no agent app was running to exit (or HBC did not answer in time)")


@step(needs=("agent",))
def lastlog(run, name="lastlog.json"):
    """`hbc.py lastlog`: the kept log of the last app, or a running agent app's so far. Returns
    {"app", "why", "uptime_ms", "text"}, or None when nothing is kept. The record keeps it as
    NAME."""
    kept = run.target.agent_link().lastlog()
    run.record.keep(name, json.dumps(kept, indent=1, sort_keys=True).encode() + b"\n")
    return kept


@step(needs=("send",))
def send(run, image, args=(), wait=True):
    """Upload IMAGE (.dol, .elf) and launch it with ARGS through `hbc.py send`, which leaves the
    network log target alone (run.boot uses `hbc.py run`, which owns it and clears it when the
    app exits). The app's output is then empty unless it logs elsewhere. Wii: send; Dolphin:
    the same as boot (docs/instruments-agent.md says why).

    WAIT (default True): hbc.py waits up to 60 s for HBC's verdict on the launch. WAIT=False
    passes --no-wait: back after a few seconds, the outcome recorded as not waited for. Use it
    for an app that exits at once (HBC 1.16.0 may give no verdict then). Dolphin ignores WAIT; a
    target whose send(image, args) has no WAIT parameter is a SKIP with WAIT=False."""
    image = run.path(image, "build it first")
    kept = run.record.keep_image(image)
    if wait:
        # old targets: send(image, args) still works; only a new one is asked with wait
        run.target.send(kept, list(args))
    else:
        if "wait" not in inspect.signature(run.target.send).parameters:
            raise NotSupported(f"the {run.target.name} target's send has no wait option")
        run.target.send(kept, list(args), wait=False)
