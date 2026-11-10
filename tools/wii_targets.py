# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Monty Perrotti (wii-bench)
"""wii_targets.py -- which Wiis a test tool may touch, and the helpers bench jobs share.

From the wii-bench kit (docs/bench.md). Two kinds of console:

  bench       the shared test Wii. Reached only from inside a wii-bench queue job, which
              sets $WII_BENCH_IP and $WII_BENCH_JOB_START. Unattended runs, logs and
              cleanups happen here.
  protected   everyday consoles with real saves and settings. Test tools refuse them,
              in every spelling of the address (scheme, port, decimal, hex, trailing dot).

The queue is the authority on which Wii a job may use. Inside a queue job the Wii it granted
($WII_BENCH_IP: the pool's decision under its pinned, group and lacks rules) is accepted,
except where the project or the person set a guard on purpose: $WII_PROTECTED, or the
project's .dev/wiis.json "protected". The workstation's wiis.json is not such a guard (it
mirrors the pool, and goes stale when an admin changes the pool), so a job ignores its
protected list, and a job with no guard at all is accepted (no fail-closed there). Why: an
admin changes the pool and every script follows; a project that must never touch a console
sets its own guard. A pinned Wii still takes only jobs that name it: that is the queue's rule.

No queue on the workstation: a contributor with one Wii and no queue sets WII_IP, and
bench_wii() runs directly on it (one line says so). There is no pool to ask, so the protected
list applies (all three sources, the workstation's wiis.json included) and fails closed:
with no list, every Wii is refused. With a queue ($WII_BENCH set, or the shim `wiibench.py
setup` wrote), outside a job it still refuses. With neither a queue nor WII_IP it refuses and
says how to get a Wii.

Addresses are local to each workstation, never in the repo:
  $WII_BENCH_IP                 the bench Wii (the queue sets it inside a job)
  $WII_IP                       the one Wii of a workstation with no queue
  $WII_PROTECTED                comma-separated protected Wiis ("none" if there are none)
  .dev/wiis.json (ignored)      {"bench": "...", "protected": ["...", "..."]}: a guard, also in jobs
  the workstation's wiis.json   the same, for every project: in the queue's folder
                                (wiis.example.json in wii-bench; its tools/wiis.py writes it).
                                A mirror of the pool, used by direct runs only
Tools, found as wii_paths.py finds them (docs/paths.md):
  $HBC_PY                       hbc-reborn's tools/hbc.py (else $HBC_REBORN/tools/hbc.py,
                                else ../hbc-reborn beside the project)
  $WII_BENCH                    the queue, wiibench.py (else the shim `wiibench.py setup`
                                wrote, when wii_paths.py is beside this file)
  The older names $HBC_TOOL and $WII_BENCH_QUEUE still work.

Helpers:
  bench_wii(what)       the bench Wii's address inside a queue job; outside one, exits when the
                        workstation has a queue, else uses $WII_IP (see below)
  refuse_production(ip, what), is_production(ip)
  queue_cmd(args)       the command line that queues a script, for --help and errors
  parser(doc)           an ArgumentParser whose --help is the script's docstring
  hbc(wii, *args)       one hbc.py call with a timeout; never hangs the queue lease
  hbc_ready(wii, s)     TCP 4299 answers (probing the way HBC tolerates)
  in_hbc(wii)           HBC itself answers, not an app's agent
  card_ls(wii, dir)     {name: size} of the files in an SD card folder
  wiiload(wii, dol, args), local_ip_towards(wii)

Self-check (touches no Wii): python tools/wii_targets.py
"""
import argparse
import importlib
import json
import os
import pathlib
import socket
import struct
import subprocess
import sys
import time
import zlib

REPO = pathlib.Path(__file__).resolve().parents[1]

try:                    # an optional link: beside wiikit, a refusal is an Abort (verdict ERROR)
    _Base = importlib.import_module("wiikit.registry").Abort
except Exception:       # alone: still importable
    _Base = Exception


class Refused(_Base, SystemExit):
    """This tool will not (or could not) use the Wii: outside a queue job, a protected Wii, no
    Wii to run on. Raised, never sys.exit, so a caller can catch it; it is also a SystemExit
    carrying the message, so a script that does not catch it exits with the same message and
    status 1 as before. Inside wiikit it is an Abort: the run is an ERROR."""
    def __init__(self, message):
        SystemExit.__init__(self, message)


def _workstation_list():
    """The workstation's Wii list, wiis.json in the queue's folder ($WII_BENCH_HOME, else
    C:/tools/wii-bench or ~/.wii-bench), found through wii_paths.py beside this file."""
    sys.path.insert(0, str(pathlib.Path(__file__).resolve().parent))
    try:
        import wii_paths
        return wii_paths.bench_home() / "wiis.json"
    except Exception:       # no wii_paths.py, or no home folder
        return None
    finally:
        sys.path.pop(0)


def _read_list(path):
    try:
        data = json.loads(path.read_text(encoding="utf-8-sig"))
        return data if isinstance(data, dict) else {}
    except (OSError, ValueError, AttributeError):
        return {}


def _config():
    """(bench, protected). Read from, in order: $WII_BENCH_IP / $WII_PROTECTED, the project's
    .dev/wiis.json, the workstation's wiis.json (tools/wiis.py in wii-bench writes it). The
    protected lists of both files add up. protected is None when nothing says which Wiis are
    protected: the guards then refuse to run (fail closed) instead of protecting nothing. A
    workstation with no protected Wii says so: WII_PROTECTED=none, or "protected": []."""
    lists = [_read_list(REPO / ".dev" / "wiis.json")]
    ws = _workstation_list()
    if ws:
        lists.append(_read_list(ws))
    bench = os.environ.get("WII_BENCH_IP") or next((d["bench"] for d in lists if d.get("bench")), "")
    env = os.environ.get("WII_PROTECTED", "").strip()
    if env:
        protected = () if env.lower() == "none" else tuple(p.strip() for p in env.split(",") if p.strip())
    elif any("protected" in d for d in lists):
        protected = tuple(dict.fromkeys(p for d in lists for p in d.get("protected") or ()))
    else:
        protected = None
    return bench, protected


def _project_guard():
    """The protected list the project or the person set on purpose: $WII_PROTECTED, else the
    project's .dev/wiis.json. None when neither is set. The workstation's wiis.json is not
    one: it mirrors the queue's pool, and inside a queue job the pool decides."""
    env = os.environ.get("WII_PROTECTED", "").strip()
    if env:
        return () if env.lower() == "none" else tuple(p.strip() for p in env.split(",") if p.strip())
    d = _read_list(REPO / ".dev" / "wiis.json")
    if "protected" in d:
        return tuple(dict.fromkeys(d.get("protected") or ()))
    return None


BENCH_WII, PROTECTED_WIIS = _config()
def _queue_default():
    """The shim `wiibench.py setup` wrote, via wii_paths.py beside this file; else a bare name."""
    sys.path.insert(0, str(pathlib.Path(__file__).resolve().parent))
    try:
        import wii_paths
        return str(wii_paths.wii_bench())
    except Exception:       # no wii_paths.py, or no shim on this workstation
        return "wiibench.py"
    finally:
        sys.path.pop(0)


def _hbc_default():
    """hbc.py as wii_paths.py beside this file finds it; else ../hbc-reborn beside the project."""
    sys.path.insert(0, str(pathlib.Path(__file__).resolve().parent))
    try:
        import wii_paths
        return str(wii_paths.hbc_py())
    except Exception:       # no wii_paths.py, or no checkout found
        return str(pathlib.Path(os.environ.get("HBC_REBORN") or REPO.parent / "hbc-reborn") / "tools" / "hbc.py")
    finally:
        sys.path.pop(0)


HBC_TOOL = os.environ.get("HBC_PY") or os.environ.get("HBC_TOOL") or _hbc_default()
QUEUE = os.environ.get("WII_BENCH") or os.environ.get("WII_BENCH_QUEUE") or _queue_default()
PY = sys.executable


def _canon(ip):
    """Normalize an address for comparison, so a scheme, port, user, trailing dot or case
    cannot slip past an exact-string match. Hostnames are not resolved: the gate must stay
    fast and must not depend on the network."""
    s = (ip or "").strip().lower()
    for scheme in ("http://", "https://"):
        if s.startswith(scheme):
            s = s[len(scheme):]
    if s.startswith("::ffff:"):
        s = s[len("::ffff:"):]
    s = s.split("@")[-1]
    return s.split("/")[0].split(":")[0].rstrip(".")


def _same(a, b):
    a, b = _canon(a), _canon(b)
    if a == b:
        return True
    try:
        nb = socket.inet_aton(b)
    except OSError:
        return False
    if a.isdigit():
        return int(a) == int.from_bytes(nb, "big")
    try:
        return socket.inet_aton(a) == nb      # 0xC0A80001, 192.168.1, ...
    except OSError:
        return False


def in_job():
    """True inside a wii-bench queue job (the queue sets $WII_BENCH_JOB_START)."""
    return bool(os.environ.get("WII_BENCH_JOB_START"))


def _active_list():
    """The protected list that applies now. Inside a queue job: only the guard the project or
    the person set ($WII_PROTECTED, the project's .dev/wiis.json), or () when there is none:
    the queue's pool already chose the Wii. In a direct run: every list, or None (fail closed)
    when nothing says which Wiis are protected."""
    if in_job():
        return _project_guard() or ()
    return PROTECTED_WIIS


def is_production(ip, protected=None):
    """True for a protected Wii, in any spelling of its address."""
    return any(_same(ip, p) for p in (_active_list() if protected is None else protected) or ())


def refuse_production(ip, what):
    """Stop a test tool aimed at a protected Wii. Direct runs (no queue job) also refuse every
    Wii when the protected list is not configured; a queue job does not, because the pool is
    the list."""
    if not in_job() and PROTECTED_WIIS is None:
        raise Refused(f"{what}: refused -- no protected-Wii list on this workstation. Set "
                 "WII_PROTECTED (comma-separated, or none) or .dev/wiis.json "
                 '{"protected": [...]}; see docs/bench.md in wii-bench.')
    if is_production(ip):
        raise Refused(f"{what}: refused -- {ip} is a protected Wii (real saves and data). "
                 "Test tools run on the bench Wii through the queue; see docs/bench.md "
                 "in wii-bench.")


def queue_cmd(args, timeout=None):
    """The line that queues ARGS (a script in this folder, tools/ or scripts/) as a bench job."""
    t = f" --timeout {timeout}" if timeout else ""
    here = pathlib.Path(__file__).resolve().parent.relative_to(REPO).as_posix()   # tools/ or scripts/
    return f"{PY} {QUEUE} add --cwd {REPO.as_posix()}{t} -- {PY} {here}/{args}"


def queue_configured():
    """True when this workstation has a bench queue: $WII_BENCH is set, or wii_paths.py beside
    this file finds the shim `wiibench.py setup` wrote."""
    if os.environ.get("WII_BENCH") or os.environ.get("WII_BENCH_QUEUE"):
        return True
    sys.path.insert(0, str(pathlib.Path(__file__).resolve().parent))
    try:
        import wii_paths
        wii_paths.wii_bench()
        return True
    except Exception:       # no wii_paths.py, or no shim on this workstation
        return False
    finally:
        sys.path.pop(0)


def _wii_ip():
    """$WII_IP, the one Wii of a workstation with no queue: wii_paths.get("WII_IP") (environment,
    then ~/.wii-tools.env); the environment alone with an older wii_paths.py."""
    sys.path.insert(0, str(pathlib.Path(__file__).resolve().parent))
    try:
        import wii_paths
        return str(wii_paths.get("WII_IP") or "").strip()
    except AttributeError:      # an older wii_paths.py without get()
        return os.environ.get("WII_IP", "").strip()
    except Exception:           # no wii_paths.py, or the name is not set
        return os.environ.get("WII_IP", "").strip()
    finally:
        sys.path.pop(0)


def bench_wii(what, ip=None):
    """The bench Wii's address for a job the queue started. Outside a job:
      - a queue is configured on this workstation: exits without touching any Wii (the queue
        keeps two workstations, or two agents, off one console);
      - no queue: runs directly on $WII_IP (or ip), after the protected-Wii check, and says so;
      - no queue and no WII_IP: exits, naming both ways to get a Wii."""
    if not in_job():
        if queue_configured():
            raise Refused(f"{what}: run it as a wii-bench queue job, not directly (nothing was sent):\n"
                     f"  {queue_cmd(what + ' ...')}\n"
                     f"then: {PY} {QUEUE} wait ID")
        ip = ip or _wii_ip()
        if not ip:
            raise Refused(f"{what}: no Wii to run on (nothing was sent). Either set up a queue "
                     "(python <wii-bench>/bench/wiibench.py setup, then run this as a queue job) "
                     "or set WII_IP to your Wii's address; see docs/bench.md in wii-bench.")
        refuse_production(ip, what)
        print(f"{what}: no queue on this workstation; running directly on WII_IP {ip}", flush=True)
        return ip
    # In a job the Wii the queue granted is the only one: no other address, no fallback.
    granted = os.environ.get("WII_BENCH_IP", "").strip()
    if not granted:
        raise Refused(f"{what}: inside a queue job but $WII_BENCH_IP is not set, so no Wii was granted "
                 "(nothing was sent)")
    if ip and str(ip).strip() != granted:
        raise Refused(f"{what}: refusing {ip}: inside a queue job the only Wii is the granted one "
                 f"({granted}) (nothing was sent)")
    refuse_production(granted, what)
    return granted


def parser(doc):
    """ArgumentParser whose --help prints the docstring as written. No abbreviated flags:
    a typo must be an error, never a different option."""
    return argparse.ArgumentParser(description=doc, allow_abbrev=False,
                                   formatter_class=argparse.RawDescriptionHelpFormatter)


def existing_file(s):
    """argparse type: a file that exists, as a Path."""
    p = pathlib.Path(s)
    if not p.is_file():
        raise argparse.ArgumentTypeError(f"{s}: no such file")
    return p


class Result:
    """What hbc() returns: rc (124 after a timeout), out (stdout), text (stdout + stderr)."""
    def __init__(self, rc, out, err=""):
        self.rc, self.out, self.text = rc, out, (out + err).strip()


def hbc(wii, *args, timeout=120, show=False, env=None):
    """One hbc.py call. A wedged Wii costs at most `timeout` seconds and comes back as
    rc 124, never a hang of the queue lease."""
    try:
        r = subprocess.run([PY, HBC_TOOL, "--wii", wii, *map(str, args)],
                           capture_output=True, text=True, errors="replace",
                           timeout=timeout, env=env)
        res = Result(r.returncode, r.stdout, r.stderr)
    except subprocess.TimeoutExpired:
        res = Result(124, "", f"timed out after {timeout} s")
    if show:
        print(f"$ hbc.py {' '.join(map(str, args))} -> {res.rc}: {res.text[-300:]}", flush=True)
    return res


def hbc_port():
    """The agent/loader port: $HBC_PORT (the queue sets it per Wii), else 4299."""
    try:
        return int(os.environ.get("HBC_PORT") or 4299)
    except ValueError:
        return 4299


def hbc_ready(wii, secs):
    """True once TCP 4299 accepts a connection. The probe sends a header HBC rejects at
    once: a bare connect and close holds HBC's loader for 10 s, and repeated bare probes
    filled its listen backlog until it stopped answering."""
    end = time.monotonic() + secs
    while time.monotonic() < end:
        try:
            with socket.create_connection((wii, hbc_port()), timeout=2) as s:
                s.sendall(b"PING" + bytes(12))
            return True
        except OSError:
            time.sleep(1)
    return False


def in_hbc(wii):
    """HBC itself answers: its version does not end in ' agent' (an app's agent does)."""
    r = hbc(wii, "version", timeout=20)
    return r.rc == 0 and not r.out.strip().endswith("agent")


def card_ls(wii, folder, timeout=60):
    """{name: size} of the files in a card folder; None when ls fails. Uses --json: the
    text listing's column layout has changed between HBC versions."""
    r = hbc(wii, "ls", "--json", folder, timeout=timeout)
    if r.rc:
        return None
    try:
        return {e["name"]: e["size"] for e in json.loads(r.out) if e["type"] == "f"}
    except (ValueError, KeyError, TypeError):
        return None


def wiiload(wii, dol, args):
    """The Wiiload protocol, version 0.5: HAXX, version, argument length, compressed and
    uncompressed sizes (big-endian), the zlib data, then NUL-separated arguments."""
    data = pathlib.Path(dol).read_bytes()
    z = zlib.compress(data, 6)
    argb = b"".join(a.encode() + b"\0" for a in [pathlib.Path(dol).name] + list(args)) + b"\0"
    for attempt in range(6):          # HBC takes one connection at a time
        try:
            with socket.create_connection((wii, hbc_port()), timeout=10) as s:
                s.sendall(b"HAXX" + bytes([0, 5]) + struct.pack(">HII", len(argb), len(z), len(data)))
                s.sendall(z)
                s.sendall(argb)
            return
        except OSError as e:
            print(f"  wiiload attempt {attempt + 1}: {e}")
            time.sleep(5)
    raise Refused("HBC did not take the DOL")


def local_ip_towards(wii):
    with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as u:
        u.connect((wii, hbc_port()))
        return u.getsockname()[0]


def self_check():
    # documentation addresses (RFC 5737), not any real console
    protected = ("192.0.2.200",)
    for ip in ("192.0.2.200", "http://192.0.2.200:4299", "3221226184", "0xC00002C8",
               "192.0.2.200.", "user@192.0.2.200", "::ffff:192.0.2.200"):
        assert is_production(ip, protected), ip
    assert not is_production("192.0.2.13", protected)
    saved = dict(os.environ)
    try:
        os.environ.pop("WII_BENCH_JOB_START", None)
        os.environ["WII_BENCH"] = "queue"      # a queue is configured: refuse outside a job
        try:
            bench_wii("self-check", "192.0.2.13")
            raise AssertionError("bench_wii ran outside a queue job")
        except SystemExit as e:
            assert "queue job" in str(e.code)
    finally:
        os.environ.clear()
        os.environ.update(saved)
    print("wii_targets self-check ok")


if __name__ == "__main__":
    argparse.ArgumentParser(
        prog="wii_targets.py", description=__doc__,
        formatter_class=argparse.RawDescriptionHelpFormatter,
        epilog="Run with no arguments for the self-check (touches no Wii).\n\n"
               "exit codes: 0 self-check ok; 1 a check failed (AssertionError); 2 bad usage.",
    ).parse_args()
    self_check()
