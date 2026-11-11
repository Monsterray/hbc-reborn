# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Monty Perrotti (wii-bench)
"""The Wii target: a bench Wii, inside a queue job, through hbc-reborn's hbc.py.

Rules (docs/bench.md): only inside a queue job, never on a protected Wii
(wii_targets.bench_wii), and the job must leave the Wii in the Homebrew Channel, which the
target checks with `hbc.py wait` at the end. `wii_run.py run ... --on wii` outside a job
queues itself through the workstation's shim, so a scenario never reaches a Wii behind the
queue.

What it can do: boot a DOL/ELF with argv (`hbc.py run`, whose output is the app's network
log: the app must use hbc-reborn's sdk/hbc_netlog/hbc_netlog.h), and fetch sd:/ files after
the run (`hbc.py get`). Features added 2026-11-10 (docs/instruments-wii.md):
  report     run.report: send a DOL that may reload IOS, wait for HBC, fetch its sd:/ report
  originals  run.require_originals / run.restore_originals: SD files checked by SHA-256
  screen     run.screenshot: `hbc.py screen` (needs HBC or an app with hbc-reborn's agent)
  press      run.press: `hbc.py key` (same need). No `pad` feature (hold, release, stick): a real
             controller cannot be driven; the agent takes one key press at a time.
  agent      run.agent_status, agent_request, agent_exit, lastlog: hbc.py's library, on port
             4299 (wiikit/agent_steps.py, docs/instruments-agent.md); option agent=False takes it away
  send       run.send: `hbc.py send`, no log ownership (run.boot's `hbc.py run` owns the log target)
  crash      run.crash_report: HBC's crash report (`hbc.py crash --json`, and `--elf` for names and
             lines) saved in the record; saved by itself too when `hbc.py run` exits 3. `crash
             --clear` runs before every send and report, so a scenario never sees an older crash
Inside a queue job the finished record is also copied to $WII_BENCH_OUT/wiikit/<run id>
(export_record), and the queue's own job record (hbc_back_s, wii_left, freeze files) is put into
the local record when `wii_run.py run --on wii` has waited for the job (attach_job).
What it cannot: put files on the SD card unless the scenario says wii={"sd_writes": True} with
the owner's OK (docs/bench.md, "Things that change the console"). Two writes are allowed
without it, because the scenario names each file: deleting a report's path before run.report,
and putting back a file a manifest lists (run.restore_originals).

Options: timeout (s for hbc.py run --timeout, default the scenario's; hbc.py's own default is
300 s), sd_writes (False), upload_timeout
(s the boot step waits for the app's first line, default 60), agent (True: the app or HBC
answers `screen` and `key`; False takes those features away), keys ("key": the agent's
alphabet, `hbc.py key`; "buttons": HBC's own menu, `hbc.py buttons`).

Moved into the kit from hbc-reborn/tools/hbc.py's `screen` and `key` use, d2x-cios/tests/wii/
umsbench.py, sdbench.py and priiloader-reborn/tests/wii/nand_state/run.py (same author); hbc.py
is called as a program, not copied.
"""
import os
import pathlib
import posixpath
import json
import re
import shutil
import subprocess
import sys
import threading
import time

from . import agent_steps, originals
from .registry import Abort, NotSupported, StepFailed, Target, target

FAULTS = re.compile(r"PANIC wiikit:")
# hbc.py run, upload not "launched" and no error: prints "[hbc log] unknown" and exits 0
REFUSED_UPLOAD = re.compile(r"\[hbc log\] (?!listening|the running app)\w+\s*$")
# finish()'s worst case, in seconds (hbc.py calls through wii_targets.hbc, each with its own
# subprocess timeout): exit 30 + proc.wait 15 + terminate wait 10 + exit (after run.send) 30
# + reader join 5 + wait_hbc 110 + fetch_crash (crash --json 30 + crash --elf 60) = 290;
# restoring originals is not counted (each manifest is its own, bounded by the scenario).
FINISH_MAX_S = 30 + 15 + 10 + 30 + 5 + 110 + 30 + 60
READER_JOIN_S = 5
# prepare(): save_status (hbc.py status --json) 30
PREPARE_MAX_S = 30
# hbc.py run's upload and its wait for the outcome (60) happen before its --timeout starts
# counting (hbc.py:2148-2152): send ~60 + outcome 60
UPLOAD_MAX_S = 60 + 60
# What a queue job needs beyond the scenarios' own timeouts, per scenario (wii_run.py):
# 30 + 120 + 290 = 440 s
JOB_MARGIN_S = PREPARE_MAX_S + UPLOAD_MAX_S + FINISH_MAX_S

# The kit's button names (wiikit.inputs.BUTTONS) -> hbc.py's alphabets. `hbc.py key` (the agent,
# also HBC's HOME overlay): u d l r a b h 1 2 w. `hbc.py buttons` (HBC's own menu): u d l r a b
# 1 2 + - m p. Wiikit's X and Y are the Wii Remote's 1 and 2, as in the Dolphin pad. A name with
# no key (L, R, Z; Home on `buttons`) is NotSupported.
_DIRS = {"Up": "u", "Down": "d", "Left": "l", "Right": "r", "A": "a", "B": "b",
         "1": "1", "X": "1", "2": "2", "Y": "2"}
KEYMAP = {"key": {**_DIRS, "Home": "h", "Start": "h"},
          "buttons": {**_DIRS, "Plus": "+", "Minus": "-"}}

# run.report deletes its path first without sd_writes; never these (apps and boot files).
REPORT_REFUSED = ("sd:/apps/", "sd:/bootmii/", "sd:/private/", "sd:/nus/", "sd:/wad/")


def report_path(path):
    """PATH if run.report may delete it without sd_writes: one named sd:/ file, no wildcard,
    no '..', not under apps, bootmii and the like. Abort otherwise."""
    try:
        originals.check_path(path)
    except originals.ManifestError as e:
        raise Abort(f"report path: {e}")
    norm = "sd:/" + posixpath.normpath("/" + path[3:].lower().replace("\\", "/")).lstrip("/")
    if any(norm == r.rstrip("/") or norm.startswith(r) for r in REPORT_REFUSED):
        raise Abort(f"report path {path}: run.report deletes it first, and never under "
                    f"{', '.join(REPORT_REFUSED)}")
    return path


def _targets():
    sys.path.insert(0, str(pathlib.Path(__file__).resolve().parents[1]))
    try:
        import wii_targets
        return wii_targets
    except ImportError:
        raise Abort("the Wii target needs wii_targets.py beside the wiikit folder")
    finally:
        sys.path.pop(0)


def split_lines(chunk, cr):
    """Bytes from hbc.py -> (text with every line ending as \\n, whether the chunk ended in \\r).
    An app's printf can reach the PC ending in a bare \\r (the bench Wii, 2026-11-09:
    hello-input with SYS_STDIO_Report and hbc_netlog), so \\r ends a line at once; a \\n right
    after it (here or at the start of the next chunk) is the same line end."""
    if cr and chunk.startswith(b"\n"):
        chunk = chunk[1:]
    text = chunk.decode("utf-8", "replace").replace("\r\n", "\n").replace("\r", "\n")
    return text.splitlines(keepends=True), chunk.endswith(b"\r")


OUT_CAP_MB = 200        # what one record may copy into the job's results (WIIKIT_OUT_CAP_MB)
OUT_MIN_FREE_GB = 5     # the drive of the results must keep this free (WIIKIT_MIN_FREE_GB, as Dolphin)
QUEUE_FIELDS = ("id", "hbc_back_s", "hbc_version", "wii_left", "chained", "freeze", "exit", "secs")


def export_record(rec_dir, out=None):
    """Inside a queue job ($WII_BENCH_OUT, or OUT), copy the finished record folder REC_DIR to
    <out>/wiikit/<run id>, so the queue's `results` and its archive hold it. Disk caps: nothing
    is copied when the drive has less than WIIKIT_MIN_FREE_GB (5) free; run.json goes first and
    the rest smallest first until WIIKIT_OUT_CAP_MB (200) is reached; what was left out is
    listed in SKIPPED.txt. Returns {"dest", "files", "bytes", "skipped"}, or None outside a job."""
    out = out or os.environ.get("WII_BENCH_OUT")
    if not out:
        return None
    rec_dir = pathlib.Path(rec_dir)
    cap = float(os.environ.get("WIIKIT_OUT_CAP_MB") or OUT_CAP_MB) * 1e6
    need = float(os.environ.get("WIIKIT_MIN_FREE_GB") or OUT_MIN_FREE_GB) * 1e9
    dest = pathlib.Path(out) / "wiikit" / rec_dir.name
    dest.mkdir(parents=True, exist_ok=True)
    if shutil.disk_usage(dest).free < need:
        (dest / "SKIPPED.txt").write_bytes(b"record not copied: the drive is below WIIKIT_MIN_FREE_GB\n")
        return {"dest": str(dest), "files": 0, "bytes": 0, "skipped": ["*"]}
    files = sorted((p for p in rec_dir.rglob("*") if p.is_file()),
                   key=lambda p: (p.name != "run.json", p.stat().st_size))
    used, copied, skipped = 0, 0, []
    for p in files:
        size = p.stat().st_size
        rel = p.relative_to(rec_dir)
        if p.name != "run.json" and used + size > cap:
            skipped.append(rel.as_posix())
            continue
        (dest / rel).parent.mkdir(parents=True, exist_ok=True)
        shutil.copyfile(p, dest / rel)
        used, copied = used + size, copied + 1
    if skipped:
        (dest / "SKIPPED.txt").write_bytes(
            ("over WIIKIT_OUT_CAP_MB, not copied (the local .runs/ record has them):\n"
             + "\n".join(skipped) + "\n").encode())
    return {"dest": str(dest), "files": copied, "bytes": used, "skipped": skipped}


def attach_job(results_dir, runs_root):
    """After a queue job: `wiibench.py results ID --to RESULTS_DIR` holds the job's record
    (job.json) and the records the job exported (wiikit/<id>/). For every one of those that is
    also in RUNS_ROOT, put the job's hbc_back_s, wii_left, freeze and the like into its run.json
    ("queue") and copy the job's freeze/ files into the record. Returns the run ids touched."""
    results_dir, runs_root = pathlib.Path(results_dir), pathlib.Path(runs_root)
    try:
        job = json.loads((results_dir / "job.json").read_bytes())
    except (OSError, ValueError):
        return []
    touched = []
    for exported in sorted((results_dir / "wiikit").glob("*/run.json")):
        local = runs_root / exported.parent.name
        if not (local / "run.json").is_file():
            continue
        data = json.loads((local / "run.json").read_bytes())
        data["queue"] = {k: job[k] for k in QUEUE_FIELDS if job.get(k) is not None}
        freeze = results_dir / "freeze"
        for p in sorted(freeze.rglob("*")) if freeze.is_dir() else ():
            if p.is_file():
                rel = p.relative_to(results_dir)
                (local / rel).parent.mkdir(parents=True, exist_ok=True)
                shutil.copyfile(p, local / rel)
                data.setdefault("artifacts", {})[rel.as_posix()] = rel.as_posix()
        (local / "run.json").write_bytes(json.dumps(data, indent=2).encode() + b"\n")
        touched.append(exported.parent.name)
    return touched


@target("wii")
class Wii(Target):
    """The bench Wii; the interface is wiikit.registry.Target. It has no `pad` feature: a real
    controller cannot be held or moved, only tapped."""
    FAULTS = FAULTS
    sent, reader, end = False, None, None       # until a step sets them
    seen_tail, restores = [], ()

    def __init__(self, record, project, options, scenario=None):
        super().__init__(record, project, options, scenario)
        self.features = {"argv", "files", "report", "originals", "send"} \
            | ({"sd"} if self.opt.get("sd_writes") else set()) \
            | ({"press", "screen", "agent"} if self.opt.get("agent", True) else set()) \
            | {"crash"}
        self.restores = []          # manifests to put back at finish(), even after a FAIL
        self.proc, self.buf, self.lock, self.read = None, [], threading.Lock(), 0
        self.end, self.sent = None, False
        self.reader, self.seen_tail = None, []
        self.started = threading.Event()
        self.image = None           # the file boot or send was given, for crash --elf
        # The PC port of this Wii's network log: the queue sets it per Wii (4300 devwii, 4301
        # lrwii, 4302 prod) and hbc.py run reads it by itself. For a step with its own listener.
        self.log_port = int(os.environ.get("WII_BENCH_LOG_PORT") or 0) or None

    def check_crash_allowed(self):
        """Refuse (Abort) a scenario that crashes the app on purpose unless it declares that the
        app recovers by itself AND a person set WIIKIT_ALLOW_HW_CRASH=1. Checked before anything
        is sent: an app that crashes without __exception_setreload leaves the Wii on libogc's
        exception screen until someone resets it by hand (happened on both dev Wiis, 2026-11-10)."""
        if not self.scenario_crashes:
            return
        how = str(self.opt.get("crash_recovers") or "").strip()
        if not how:
            raise Abort("refusing to run: this scenario crashes the app on purpose, and it does not "
                        "declare that the app recovers (wii={'crash_recovers': '__exception_setreload'}). "
                        "A crash without it leaves the Wii on the exception screen until someone "
                        "resets it by hand. Nothing was sent.")
        if os.environ.get("WIIKIT_ALLOW_HW_CRASH", "").strip() != "1":
            raise Abort(f"refusing to run: a deliberate crash on a real Wii (the app says it recovers "
                        f"with {how}). A person must set WIIKIT_ALLOW_HW_CRASH=1 for this run. "
                        "Nothing was sent.")

    def prepare(self):
        self.check_crash_allowed()
        self.wt = _targets()
        self.ip = self.wt.bench_wii("wii_run.py")          # exits outside a job / on prod
        self.hbc = [sys.executable, self.wt.HBC_TOOL, "--wii", self.ip]
        self.record.data["target"] = {"wii": self.ip, "hbc_py": self.wt.HBC_TOOL,
                                      "log_port": self.log_port}
        self.record.save()
        self.save_status()

    def save_status(self):
        """`hbc.py status --json` as hbc-status.json in the record: what HBC (and which version)
        the run started with. Never fails the run: a Wii that does not answer says so."""
        r = self.wt.hbc(self.ip, "status", "--json", timeout=30)
        self.record.data["target"]["status_rc"] = r.rc
        if r.rc == 0 and r.out.strip():
            (self.record.dir / "hbc-status.json").write_bytes(r.out.strip().encode() + b"\n")
            self.record.artifact("hbc-status.json", self.record.dir / "hbc-status.json")
        self.record.save()

    def clear_crash(self):
        """`hbc.py crash --clear`, so the crash a scenario reads is this app's, not an older one's.
        `hbc.py run` does it by itself (hbc.py:2135-2136); `send` does not, so send and report
        call this first. A refusal is noted, not fatal."""
        r = self.wt.hbc(self.ip, "crash", "--clear", timeout=30)
        if r.rc:
            self.record.data["target"]["crash_clear_failed"] = r.text[-200:]
        return r.rc == 0

    def fetch_crash(self):
        """HBC's crash report, from `hbc.py crash --json`, saved as crash.json in the record; with
        the app's .elf beside the image, `crash --elf` also saves the named text as crash.txt.
        Returns the report (a dict) or None when there is none or HBC does not answer. An agent
        app that is still running cannot be asked (hbc.py:2078-2080)."""
        r = self.wt.hbc(self.ip, "crash", "--json", timeout=30)
        crash = None
        if r.rc == 0:
            try:
                crash = json.loads(r.out)
            except ValueError:
                pass
        (self.record.dir / "crash.json").write_bytes(json.dumps(crash, indent=1).encode() + b"\n")
        self.record.artifact("crash.json", self.record.dir / "crash.json")
        if crash:
            elf = self._elf()
            args = ["crash"] + (["--elf", str(elf)] if elf else [])
            t = self.wt.hbc(self.ip, *args, timeout=60)
            (self.record.dir / "crash.txt").write_bytes((t.out or t.text).encode("utf-8", "replace"))
            self.record.artifact("crash.txt", self.record.dir / "crash.txt")
            self.record.data["target"]["crash"] = {"elf": str(elf) if elf else None}
            self.record.save()
        return crash

    def _elf(self):
        """The .elf for crash --elf: the image if it is one, else the .elf beside the original."""
        src = (self.record.data.get("image") or {}).get("source") or self.image
        if not src:
            return None
        src = pathlib.Path(src)
        for p in (src, src.with_suffix(".elf")):
            if p.suffix == ".elf" and p.is_file():
                return p
        return None

    def sd(self, folder, to=""):
        for f in sorted(p for p in pathlib.Path(folder).rglob("*") if p.is_file()):
            dest = "sd:/" + "/".join(x for x in (to.strip("/"), f.relative_to(folder).as_posix()) if x)
            self.wt.hbc(self.ip, "put", str(f), dest, timeout=300)

    def boot(self, image, args):
        # hbc.py takes its own options only before the file: everything after it goes to the app
        # --timeout is hbc.py's own, before the command (hbc.py:1995, 2153): without it run gives
        # up on the app after 300 s whatever the scenario allows.
        timeout = self.opt.get("timeout") or self.scenario_timeout
        cmd = self.hbc + (["--timeout", str(timeout)] if timeout else []) + ["run", str(image)] \
            + list(args or [])
        self.image = image
        (self.record.dir / "command.txt").write_bytes(subprocess.list2cmdline(cmd).encode() + b"\n")
        self.proc = subprocess.Popen(cmd, stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
        self.reader = threading.Thread(target=self._read, daemon=True)
        self.reader.start()
        # The upload takes 10-15 s on the bench Wii (2026-11-09), so the app's first line comes
        # that late. Wait for it here, so that `expect(..., within=N)` counts the app's own time
        # on both targets. An app without the network log prints nothing here; then this waits
        # until hbc.py ends or the upload limit passes.
        t0 = time.monotonic()
        self.started.wait(float(self.opt.get("upload_timeout") or 60))
        self.record.data["target"]["upload_seconds"] = round(time.monotonic() - t0, 1)

    def send(self, image, args, wait=True):
        """Upload and launch IMAGE through `hbc.py send`: no log target is set or cleared, and
        nothing is read back, so the run's output stays empty unless the app logs elsewhere.
        WAIT=False passes --no-wait: back after a few seconds, without HBC's verdict (it can
        take up to 60 s, and an app that exits at once can leave HBC 1.16.0 with none).
        finish() asks the app to leave for HBC."""
        opts = [] if wait else ["--no-wait"]
        cmd = self.hbc + ["send"] + opts + [str(image)] + list(map(str, args or []))
        (self.record.dir / "command.txt").write_bytes(subprocess.list2cmdline(cmd).encode() + b"\n")
        self.image = image
        self.clear_crash()
        t0 = time.monotonic()
        r = self.wt.hbc(self.ip, "send", *opts, str(image), *map(str, args or []), timeout=180)
        self.record.data["target"]["send"] = {"rc": r.rc, "seconds": round(time.monotonic() - t0, 1),
                                              "text": r.text[-200:], "waited": bool(wait)}
        self.record.save()
        if r.rc:
            raise StepFailed(f"hbc.py send failed: {r.text[-300:]}")
        self.sent = True

    def agent_link(self):
        """Where the agent answers: this bench Wii ($HBC_PORT, which the queue sets, else 4299)."""
        return agent_steps.AgentLink(self.wt.HBC_TOOL, self.ip, int(os.environ.get("HBC_PORT") or 4299))

    def _read(self):
        cr = False
        while True:
            chunk = self.proc.stdout.read1(4096)
            if not chunk:
                break
            lines, cr = split_lines(chunk, cr)
            if any(not l.startswith("[hbc log] listening") for l in lines):
                self.started.set()                  # the app connected, printed, or hbc.py said why not
            with self.lock:
                self.buf.extend(lines)
                self.seen_tail = (self.seen_tail + lines)[-20:]
        rc = self.proc.wait()
        self.started.set()
        with self.lock:
            # hbc.py (hbc.py:2146-2152, 2156): exit 3 = the app crashed; a refused or unknown
            # upload prints "[hbc log] <result>" and exits 0; a timeout is HBCError, exit 1.
            if rc == 3:
                self.buf.append("PANIC wiikit: the app crashed (hbc.py run exit 3)\n")
            elif rc != 0:
                self.buf.append(f"PANIC wiikit: hbc.py run exit {rc}\n")
            elif any(REFUSED_UPLOAD.match(l) for l in self.seen_tail):
                self.buf.append("PANIC wiikit: hbc.py run did not launch the app (see its output)\n")
            self.end = rc

    def poll(self):
        with self.lock:
            new, self.buf = "".join(self.buf), []
        if new:
            with open(self.record.dir / "target.log", "a", encoding="utf-8") as f:
                f.write(new)
        return new

    def alive(self):
        with self.lock:
            return self.proc is not None and (self.end is None or bool(self.buf))

    def tap(self, button, hold=0.2, wait=None):
        """One press of BUTTON through hbc.py key (or buttons): the agent presses it for a frame
        and lets go. How long it stays down is not ours to set (HOLD and WAIT are not used)."""
        mode = self.opt.get("keys", "key")
        if mode not in KEYMAP:
            raise Abort(f"the wii option keys is key or buttons, not {mode!r}")
        code = KEYMAP[mode].get(button)
        if code is None:
            raise NotSupported(f"hbc.py {mode} has no {button!r}; it takes {', '.join(KEYMAP[mode])}")
        r = self.wt.hbc(self.ip, mode, code, timeout=30)
        if r.rc:
            raise StepFailed(f"hbc.py {mode} {code} failed ({r.text[-200:]}): the Wii must run HBC "
                             "or an app built with hbc-reborn's agent")

    def screenshot(self, dest):
        r = self.wt.hbc(self.ip, "screen", str(dest), timeout=60)
        if r.rc or not pathlib.Path(dest).is_file():
            raise StepFailed(f"hbc.py screen failed ({r.text[-200:]}): the Wii must run HBC or an "
                             "app built with hbc-reborn's agent")

    def wait_hbc(self, within):
        """True once HBC itself answers (not an app's agent), waiting up to WITHIN seconds with
        `hbc.py wait N` (hbc.py:2042-2043; it polls once a second and prints the version, which
        ends in " agent" when an app's agent answered: that is not HBC). The first 5 s are not
        waited: the app that was just sent has not left HBC yet."""
        end = time.monotonic() + within
        time.sleep(5)
        while True:
            left = end - time.monotonic()
            if left <= 0:
                return False
            r = self.wt.hbc(self.ip, "wait", max(1, int(left)), timeout=left + 30)
            if r.rc:
                return False                # hbc.py waited the whole time, or timed out itself
            if not r.out.strip().endswith("agent"):
                return True
            time.sleep(2)                   # an app is still up: ask again

    def report(self, image, path, args, within):
        """Delete the old report, send IMAGE with ARGS, wait for HBC, fetch PATH. Returns the
        local copy in the record. StepFailed when the send fails, HBC does not come back, or
        the app left no report."""
        remote = report_path(path)
        self.wt.hbc(self.ip, "rm", remote, timeout=30)           # an old report must not count
        self.image = image
        self.clear_crash()                                       # nor an older app's crash
        r =self.wt.hbc(self.ip, "send", str(image), *map(str, args), timeout=120)
        if r.rc:
            raise StepFailed(f"hbc.py send failed: {r.text[-300:]}")
        if not self.wait_hbc(within):
            raise StepFailed(f"HBC did not come back within {within} s (look at the TV)")
        dest = self.record.dir / pathlib.PurePosixPath(remote).name
        r = self.wt.hbc(self.ip, "get", remote, str(dest), timeout=60)
        if r.rc or not dest.is_file():
            raise StepFailed(f"no report at {remote} ({r.text[-200:]})")
        return dest

    def sd_io(self):
        return originals.HbcIO(self.wt, self.ip)

    def restore_at_finish(self, manifest):
        if manifest not in self.restores:
            self.restores.append(manifest)

    def fetch(self, path, dest):
        if not path.startswith("sd:/"):
            raise FileNotFoundError(f"{path}: a Wii run can fetch sd:/ paths only")
        self.wt.hbc(self.ip, "get", path, str(dest), timeout=300)
        if not pathlib.Path(dest).exists():
            raise FileNotFoundError(f"{path}: hbc.py get found nothing")

    def finish(self, verdict, reason=""):
        """Leave the Wii in HBC and the files as found. Returns (verdict, reason) to turn a PASS
        into a FAIL: the Wii did not come back to HBC, or the app faulted after the last step."""
        if self.proc and self.proc.poll() is None:
            # The app is still running: ask it to leave for HBC (`hbc.py exit`, the same request
            # `hbc.py run` makes before an upload) and let hbc.py run end by itself.
            r = self.wt.hbc(self.ip, "exit", timeout=30)
            self.record.data["target"]["exit_requested"] = r.text[-200:]
            try:
                self.proc.wait(15)
            except subprocess.TimeoutExpired:
                pass
        if self.proc and self.proc.poll() is None:
            self.proc.terminate()
            self.proc.wait(10)
        if self.sent:
            # run.send left the app running: ask it to leave (no answer when HBC already is back)
            r = self.wt.hbc(self.ip, "exit", timeout=30)
            self.record.data["target"]["exit_requested"] = r.text[-200:]
        if self.reader is not None:
            self.reader.join(READER_JOIN_S)     # end is set once the reader has drained the pipe
        late = self.poll()
        if FAULTS.search(late):
            # A fault that came after the last step (a crash while finish() waited): the
            # session no longer polls, so finish() turns this into FAIL (below).
            self.record.data["target"]["late_fault"] = next(
                l.strip() for l in late.splitlines() if FAULTS.search(l))
        if (self.record.dir / "target.log").exists():
            self.record.artifact("log", self.record.dir / "target.log")
        # The job must leave the Wii in HBC (an app that returned, or one hbc.py run replaced).
        # `hbc.py wait 90` through wii_targets.hbc: its subprocess timeout keeps a hung call from
        # holding the queue's lease. The sum of all of finish()'s bounds is FINISH_MAX_S; the
        # scenario that wii_run.py adds to the job's timeout (JOB_MARGIN_S above).
        r = self.wt.hbc(self.ip, "wait", 90, timeout=110)
        back = r.rc == 0 and not r.out.strip().endswith("agent")
        self.record.data["target"]["back_in_hbc"] = back
        self.record.data["target"]["hbc"] = r.text[-200:]
        self.record.save()
        if self.end == 3 and "crash.json" not in self.record.data["artifacts"] and back:
            self.fetch_crash()              # hbc.py run exit 3: the app crashed, HBC holds the report
        self._restore_originals(back)
        if not back:
            return "FAIL", "the Wii did not come back to the Homebrew Channel"
        if self.record.data["target"].get("late_fault"):
            return "FAIL", f"after the last step: {self.record.data['target']['late_fault']}"
        return None

    def _restore_originals(self, in_hbc):
        """Leave the Wii as found: put back what the scenario's manifests list, whatever the
        verdict. Raises when it cannot, so a PASS becomes an ERROR; a FAIL stays a FAIL and the
        record says what is still changed."""
        todo, info, problems = list(self.restores), [], []
        for manifest in todo:
            try:
                if not in_hbc:
                    raise originals.ManifestError("the Wii is not in HBC")
                done = originals.restore(self.sd_io(), originals.load(manifest), self.project)
                info.append({"manifest": str(manifest), "restored": done})
            except originals.ManifestError as e:
                info.append({"manifest": str(manifest), "error": str(e)})
                problems.append(f"{manifest}: {e}")
        if todo:
            self.record.data["target"]["restore_at_finish"] = info
            self.record.save()
        if problems:
            raise Abort("restoring the originals failed: " + "; ".join(problems))
