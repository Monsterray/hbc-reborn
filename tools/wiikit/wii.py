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
  input      run.press: `hbc.py key` (same need). No hold, release or stick: a real controller
             cannot be driven; the agent takes one key press at a time.
What it cannot: put files on the SD card unless the scenario says wii={"sd_writes": True} with
the owner's OK (docs/bench.md, "Things that change the console"). Two writes are allowed
without it, because the scenario names each file: deleting a report's path before run.report,
and putting back a file a manifest lists (run.restore_originals).

Options: timeout (s for hbc.py run, default the scenario's), sd_writes (False), upload_timeout
(s the boot step waits for the app's first line, default 60), agent (True: the app or HBC
answers `screen` and `key`; False takes those features away), keys ("key": the agent's
alphabet, `hbc.py key`; "buttons": HBC's own menu, `hbc.py buttons`).

Moved into the kit from hbc-reborn/tools/hbc.py's `screen` and `key` use, d2x-cios/tests/wii/
umsbench.py, sdbench.py and priiloader-reborn/tests/wii/nand_state/run.py (same author); hbc.py
is called as a program, not copied.
"""
import pathlib
import re
import subprocess
import sys
import threading
import time

from . import originals
from .registry import Abort, NotSupported, StepFailed, target

FAULTS = re.compile(r"PANIC wiikit:")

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
    if path.lower().startswith(REPORT_REFUSED):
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


@target("wii")
class Wii:
    FAULTS = FAULTS

    def __init__(self, record, project, options):
        self.record, self.project, self.opt = record, pathlib.Path(project), dict(options)
        self.features = {"argv", "files", "report", "originals"} \
            | ({"sd"} if self.opt.get("sd_writes") else set()) \
            | ({"input", "screen"} if self.opt.get("agent", True) else set())
        self.restores = []          # manifests to put back at finish(), even after a FAIL
        self.proc, self.buf, self.lock, self.read = None, [], threading.Lock(), 0
        self.end = None
        self.started = threading.Event()

    def prepare(self):
        self.wt = _targets()
        self.ip = self.wt.bench_wii("wii_run.py")          # exits outside a job / on prod
        self.hbc = [sys.executable, self.wt.HBC_TOOL, "--wii", self.ip]
        self.record.data["target"] = {"wii": self.ip, "hbc_py": self.wt.HBC_TOOL}
        self.record.save()

    def sd(self, folder, to=""):
        for f in sorted(p for p in pathlib.Path(folder).rglob("*") if p.is_file()):
            dest = "sd:/" + "/".join(x for x in (to.strip("/"), f.relative_to(folder).as_posix()) if x)
            self.wt.hbc(self.ip, "put", str(f), dest, timeout=300)

    def boot(self, image, args):
        # hbc.py takes its own options only before the file: everything after it goes to the app
        cmd = self.hbc + ["run", str(image)] + list(args or [])
        (self.record.dir / "command.txt").write_bytes(subprocess.list2cmdline(cmd).encode() + b"\n")
        self.proc = subprocess.Popen(cmd, stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
        threading.Thread(target=self._read, daemon=True).start()
        # The upload takes 10-15 s on the bench Wii (2026-11-09), so the app's first line comes
        # that late. Wait for it here, so that `expect(..., within=N)` counts the app's own time
        # on both targets. An app without the network log prints nothing here; then this waits
        # until hbc.py ends or the upload limit passes.
        t0 = time.monotonic()
        self.started.wait(float(self.opt.get("upload_timeout") or 60))
        self.record.data["target"]["upload_seconds"] = round(time.monotonic() - t0, 1)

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
        rc = self.proc.wait()
        self.started.set()
        with self.lock:
            if rc == 3:
                self.buf.append("PANIC wiikit: the app crashed (hbc.py run exit 3)\n")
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

    def tap(self, button):
        """One press of BUTTON through hbc.py key (or buttons): the agent presses it for a frame
        and lets go. How long it stays down is not ours to set."""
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

    def buttons(self, add=None, remove=None):
        raise NotSupported("a real Wii can only tap a button (run.press); no hold, release or stick")

    stick = buttons

    def screenshot(self, dest):
        r = self.wt.hbc(self.ip, "screen", str(dest), timeout=60)
        if r.rc or not pathlib.Path(dest).is_file():
            raise StepFailed(f"hbc.py screen failed ({r.text[-200:]}): the Wii must run HBC or an "
                             "app built with hbc-reborn's agent")

    def wait_hbc(self, within):
        """True once HBC itself answers (not an app's agent), polling up to WITHIN seconds. The
        first 5 s are not polled: the app that was just sent has not left HBC yet."""
        end = time.monotonic() + within
        time.sleep(5)
        while not self.wt.in_hbc(self.ip):
            if time.monotonic() > end:
                return False
            time.sleep(5)
        return True

    def report(self, image, path, args, within):
        """Delete the old report, send IMAGE with ARGS, wait for HBC, fetch PATH. Returns the
        local copy in the record. StepFailed when the send fails, HBC does not come back, or
        the app left no report."""
        remote = report_path(path)
        self.wt.hbc(self.ip, "rm", remote, timeout=30)           # an old report must not count
        r = self.wt.hbc(self.ip, "send", str(image), *map(str, args), timeout=120)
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

    def finish(self, verdict):
        if self.proc and self.proc.poll() is None:
            # The app is still running: ask it to leave for HBC (`hbc.py exit`, the same request
            # `hbc.py run` makes before an upload) and let hbc.py run end by itself.
            r = subprocess.run(self.hbc + ["exit"], capture_output=True, text=True)
            self.record.data["target"]["exit_requested"] = (r.stdout or r.stderr).strip()[-200:]
            try:
                self.proc.wait(15)
            except subprocess.TimeoutExpired:
                pass
        if self.proc and self.proc.poll() is None:
            self.proc.terminate()
            self.proc.wait(10)
        self.poll()
        if (self.record.dir / "target.log").exists():
            self.record.artifact("log", self.record.dir / "target.log")
        # The job must leave the Wii in HBC (an app that returned, or one hbc.py run replaced).
        r = subprocess.run(self.hbc + ["wait", "90"], capture_output=True, text=True)
        self.record.data["target"]["back_in_hbc"] = r.returncode == 0
        self.record.data["target"]["hbc"] = (r.stdout or r.stderr).strip()[-200:]
        self.record.save()
        self._restore_originals(r.returncode == 0)

    def _restore_originals(self, in_hbc):
        """Leave the Wii as found: put back what the scenario's manifests list, whatever the
        verdict. Raises when it cannot, so a PASS becomes an ERROR; a FAIL stays a FAIL and the
        record says what is still changed."""
        todo, info, problems = list(getattr(self, "restores", ())), [], []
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
