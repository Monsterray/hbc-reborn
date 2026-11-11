# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Monty Perrotti (wii-bench)
"""The Dolphin target: one run in a throwaway profile, with the kit's rules built in.

Rules (docs/dolphin.md): a profile of its own per run (-u), every setting a -C flag (nothing
writes Dolphin.ini), only this run's Dolphin is ever stopped, no host keyboard or mouse unless
asked, a window that never takes focus unless asked, the log read as it grows and capped.

Options (scenario `dolphin={...}`, or the command line, which wins):
  preset    fast    Null video, no audio, normal speed: logic, log and input checks. (default)
            turbo   fast with no speed limit. The app's clock runs fast too (gettime() and
                    timers race ahead of the wall clock), so use it for checks without input
                    or timeouts in the app; an input scenario on turbo misses its moment.
            visual  the normal video backend, no audio, normal speed: rendering, frame dumps.
            watch   video and audio, normal speed, a normal window: for a person watching.
  window    minimized (default; shown on the taskbar, never activated), normal (shown, not
            activated), focus (shown and activated: a person will use it), or X,Y,WxH: shown,
            not activated, moved and sized there. DolphinQt ignores Dolphin's own
            RenderWindowXPos/Width settings (only its NoGUI build reads them), so the kit moves
            this run's window through the OS (Windows; elsewhere the request is noted and
            skipped).
  input     script (default: a scripted pad, wiikit.inputs), none, keyboard (needs focus).
  controller  which emulated controller the scripted pad is: wiimote (default), gcpad, or
            both. With both, an app that reads both sees each press twice, once per
            controller, often on different frames.
  mmu, cache                 Dolphin.Core.MMU / AccurateCPUCache (docs/dolphin.md)
  set=[...]                  extra System.Section.Key=Value settings
  nand=DIR                   a NAND folder to start from (Miis, saves), copied per run into the
                             profile (the folder is never changed by a run; `dolphin_nand.py
                             --nand DIR ...` prepares it: install a channel, clone, back up)
  gecko=True                 emulate a USB Gecko in EXI slot B (Dolphin.Core.SlotB=7) and read it
                             over TCP: each line the app prints to it joins the output stream
                             as "gecko: LINE" (so expect and refuse see it), and the whole
                             stream is the artifact gecko.log (docs/instruments-dolphin.md)
  gdb=True                   Dolphin's GDB stub on a free port (Dolphin.General.GDBPort); adds the
                             steps peek, poke, pc, regs, paused, backtrace, xfb (and symbols, which
                             needs no stub) (wiikit.dolphin_steps, wiikit.gdbstub)
  shared_shaders             True (default): one shader cache for every run with the same
                             video backend, so a visual run compiles each shader once
  keep_profile               keep the profile after a PASS (it is always kept after a FAIL,
                             without the shared shader cache)
  log_cap_mb     512         stop the run (ERROR) when Dolphin's log passes this; the record
                             keeps the head and the tail of the log
  dump_cap_mb    4096        the same when the profile (frame and audio dumps, the SD image)
                             passes this
  agent_port     None        a TCP port the guest's agent listens on (4299 for hbc-reborn's). Before
                             boot the kit checks it is free on every address and refuses the run
                             (ERROR) naming the process that holds it; the steps agent_status,
                             agent_request, agent_exit and lastlog (feature agent) then talk only to
                             this run's own Dolphin (docs/instruments-agent.md)
  ports=[...]                more TCP ports to check free before boot (the guest listens on them)
  min_free_gb    5           refuse to start (ERROR) when the drive holding .runs has less free
Defaults and reasons: docs/instruments.md, "Disk space". The environment (WIIKIT_LOG_CAP_MB,
WIIKIT_DUMP_CAP_MB, WIIKIT_MIN_FREE_GB) sets them for every run.
"""
import contextlib
import os
import pathlib
import platform
import re
import shutil
import socket
import subprocess
import sys
import time

from . import agent_steps as _agent
from . import gecko as _gecko
from . import gdbstub as _gdb
from . import sdimage as _sdimage
from .inputs import NONE_INI, DSUPad, script_ini
from .registry import Abort, NotSupported, StepFailed, Target, target

BASE = [
    "Dolphin.Interface.ConfirmStop=False", "Dolphin.Interface.UsePanicHandlers=False",
    "Dolphin.Analytics.PermissionAsked=True", "Dolphin.Analytics.Enabled=False",
    "Dolphin.Core.CPUThread=True", "Dolphin.Display.Fullscreen=False",
    "Logger.Options.WriteToFile=True", "Logger.Options.Verbosity=4",
    "Logger.Logs.MASTER=True", "Logger.Logs.BOOT=True", "Logger.Logs.OSREPORT=True",
    "Logger.Logs.OSREPORT_HLE=True", "Logger.Logs.IOS=True",
    "Logger.Logs.POWERPC=True", "Logger.Logs.MEMMAP=True",
]
# Settings names and values: Dolphin's Core/Config/MainSettings.cpp, GraphicsSettings.cpp
# (Dolphin.Core.GFXBackend "Null"; Dolphin.DSP.Backend "No Audio Output"; EmulationSpeed 0).
PRESETS = {
    "fast": ["Dolphin.Core.GFXBackend=Null", "Dolphin.DSP.Backend=No Audio Output"],
    "turbo": ["Dolphin.Core.GFXBackend=Null", "Dolphin.DSP.Backend=No Audio Output",
              "Dolphin.Core.EmulationSpeed=0"],
    "visual": ["Dolphin.DSP.Backend=No Audio Output", "Graphics.Hacks.XFBToTextureEnable=False"],
    "watch": [],
}
FAULTS = re.compile(r"Unknown instruction|Invalid (read|write)|PANIC|Exception")
SEGMENT = re.compile(r"Starting core = (Wii|GameCube) mode")
MB = 1 << 20
KEEP_ENDS = 1 << 20             # a truncated log keeps this much of its start and of its end
READ_MAX = 16 * MB              # one poll reads at most this much of the log
GECKO_PREFIX = "gecko: "        # starts each USB Gecko line in the output stream
DUMP_EVERY = 5.0               # seconds between two walks of the profile folder


def _env_num(*names, default):
    for n in names:
        if os.environ.get(n):
            return float(os.environ[n])
    return default
GEOMETRY = re.compile(r"^(-?\d+),(-?\d+),(\d+)x(\d+)$")


def find_dolphin():
    sys.path.insert(0, str(pathlib.Path(__file__).resolve().parents[1]))
    try:
        import wii_paths
        if (platform.system() == "Darwin" and not wii_paths._env_path("DOLPHIN")
                and os.path.exists("/Applications/Dolphin.app")):
            return "/Applications/Dolphin.app"
        return str(wii_paths.dolphin())
    except ImportError:
        found = shutil.which("Dolphin") or shutil.which("dolphin-emu")
        if found:
            return found
        raise Abort("no Dolphin: set DOLPHIN, or add wii_paths.py beside wii_run.py")
    except Exception as e:      # wii_paths.NotFound
        raise Abort(str(e))
    finally:
        sys.path.pop(0)


def _hbc_tool():
    from .wii import _targets
    return _targets().HBC_TOOL


def lan_address():
    """This PC's outbound IPv4 address: where Dolphin binds a guest's listening socket."""
    with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as udp:
        udp.connect(("192.0.2.1", 9))           # no packet is sent
        return udp.getsockname()[0]


def _local_addresses():
    addrs = {"", "127.0.0.1"}
    try:
        addrs.add(lan_address())
        addrs.update(socket.gethostbyname_ex(socket.gethostname())[2])
    except OSError:
        pass
    return sorted(addrs)


def port_taken(port):
    """The address (or "all addresses") on which TCP PORT cannot be bound now, else None. It
    binds, never connects (a connection would reach a guest's agent), on every local address:
    on Windows a bind to one address can succeed beside a listener on another (gecko.py)."""
    for host in _local_addresses():
        s = socket.socket()
        try:
            if os.name != "nt":
                s.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)   # a TIME_WAIT is not a listener
            s.bind((host, port))
        except OSError:
            return host or "all addresses"
        finally:
            s.close()
    return None


def port_listeners(port):
    """PIDs listening on TCP PORT (netstat on Windows, lsof elsewhere); [] when none or when
    the tool is missing."""
    try:
        if os.name == "nt":
            out = subprocess.run(["netstat", "-ano", "-p", "TCP"], capture_output=True, text=True,
                                 timeout=20).stdout
            pids = []
            for line in out.splitlines():
                f = line.split()
                if len(f) >= 5 and f[3] == "LISTENING" and f[1].rsplit(":", 1)[-1] == str(port):
                    pids.append(int(f[4]))
            return pids
        out = subprocess.run(["lsof", "-nP", f"-iTCP:{port}", "-sTCP:LISTEN", "-Fp"],
                             capture_output=True, text=True, timeout=20).stdout
        return [int(l[1:]) for l in out.splitlines() if l.startswith("p")]
    except (OSError, ValueError, subprocess.SubprocessError):
        return []


def port_owner(port):
    """"name (pid N)" of what listens on PORT, or "a process this user cannot see"."""
    found = []
    for pid in dict.fromkeys(port_listeners(port)):
        name = "?"
        try:
            if os.name == "nt":
                out = subprocess.run(["tasklist", "/FI", f"PID eq {pid}", "/FO", "CSV", "/NH"],
                                     capture_output=True, text=True, timeout=20).stdout.strip()
                name = out.split(",")[0].strip('"') if out.startswith('"') else "?"
            else:
                name = subprocess.run(["ps", "-p", str(pid), "-o", "comm="], capture_output=True,
                                      text=True, timeout=20).stdout.strip() or "?"
        except (OSError, subprocess.SubprocessError):
            pass
        found.append(f"{name} (pid {pid})")
    return ", ".join(found) or "a process this user cannot see"


def tree_bytes(path):
    total = 0
    for root, dirs, files in os.walk(path):
        dirs[:] = [d for d in dirs if not os.path.islink(os.path.join(root, d))
                   and not _is_junction(os.path.join(root, d))]
        for f in files:
            try:
                total += os.path.getsize(os.path.join(root, f))
            except OSError:         # gone since the listing (a file Dolphin just removed)
                pass
    return total


def _is_junction(p):
    return hasattr(os.path, "isjunction") and os.path.isjunction(p)


def _link_dir(link, target_dir):
    """A directory link that needs no admin rights: a junction on Windows, a symlink elsewhere."""
    if os.name == "nt":
        subprocess.run(["cmd", "/c", "mklink", "/J", str(link), str(target_dir)],
                       check=True, capture_output=True)
    else:
        os.symlink(target_dir, link, target_is_directory=True)


def _unlink_dir(link):
    if os.path.islink(link):
        os.unlink(link)
    elif _is_junction(link) or (os.name == "nt" and os.path.isdir(link)):
        os.rmdir(link)          # removes a junction, never what it points to


@target("dolphin")
class Dolphin(Target):
    """The Dolphin target; the interface is wiikit.registry.Target. `profile` is this run's
    Dolphin user folder (audio_dump_dir() is the audio dump's folder inside it)."""
    FAULTS = FAULTS

    def __init__(self, record, project, options, scenario=None):
        super().__init__(record, project, options, scenario)
        self.opt = {"preset": "fast", "window": None, "input": "script", "controller": "wiimote",
                    "mmu": False,
                    "cache": False, "set": [], "nand": None, "shared_shaders": True,
                    "gecko": False, "gdb": False, "agent_port": None, "ports": [],
                    "keep_profile": False,
                    "log_cap_mb": _env_num("WIIKIT_LOG_CAP_MB", "DOLPHIN_LOG_MAX_MB", default=512),
                    "dump_cap_mb": _env_num("WIIKIT_DUMP_CAP_MB", default=4096),
                    "min_free_gb": _env_num("WIIKIT_MIN_FREE_GB", default=5)}
        self.opt.update({k: v for k, v in options.items() if v is not None})
        if self.opt["preset"] not in PRESETS:
            raise Abort(f"no Dolphin preset {self.opt['preset']!r}: {', '.join(PRESETS)}")
        if self.opt["window"] is None:
            self.opt["window"] = "normal" if self.opt["preset"] == "watch" else "minimized"
        if self.opt["input"] == "keyboard" and self.opt["window"] != "focus":
            raise Abort("input=keyboard reads the host keyboard: use it with window=focus only")
        self.features = ({"sd", "files", "send", "audio_dump"}
                         | ({"agent"} if self.opt["agent_port"] else set())
                         | ({"press", "pad"} if self.opt["input"] == "script" else set())
                         | ({"gecko"} if self.opt["gecko"] else set())
                         | ({"peek", "xfb", "poke", "regs"} if self.opt["gdb"] else set()))
        self.gecko, self.gdb, self.gdb_port, self.ports_before = None, None, None, None
        self.proc, self.pad, self.pos, self.text = None, None, 0, ""
        self.placed, self.shader_lock, self.stopped = False, None, None
        self.runaway, self.next_dump_check = None, 0.0
        self.profile = record.dir / "profile"
        self.log = self.profile / "Logs" / "dolphin.log"
        self.sd_dir = self.profile / "sd"

    # ---- before boot ---------------------------------------------------------------------
    def prepare(self):
        self.exe = find_dolphin()
        self._check_free_space()
        self._check_ports()
        cfg = self.profile / "Config"
        cfg.mkdir(parents=True)
        if self.opt["input"] == "script":
            self.pad = DSUPad()
            files = script_ini(self.pad.port, self.opt["controller"])
        elif self.opt["input"] == "none":
            files = NONE_INI
        else:
            files = {}
        for name, text in files.items():
            (cfg / name).write_bytes(text.encode())
        if self.opt["nand"]:
            shutil.copytree(self.project / self.opt["nand"], self.profile / "Wii")
        if self.opt["gecko"]:
            self.ports_before = _gecko.free_ports()
        if self.opt["gdb"]:
            with socket.socket() as s:      # a free port: ask the OS, then hand it to Dolphin
                s.bind(("127.0.0.1", 0))
                self.gdb_port = s.getsockname()[1]
        self._shaders()

    def _check_ports(self):
        """Refuse to start when a TCP port the guest will listen on is taken (agent_port, ports):
        a guest listener binds the host's LAN address, so a second Dolphin (or anything) holding
        the port would be talked to as if it were this run's guest."""
        ports = ([int(self.opt["agent_port"])] if self.opt["agent_port"] else [])
        ports += [int(p) for p in (self.opt["ports"] or [])]
        taken = []
        for port in dict.fromkeys(ports):
            where = port_taken(port)
            if where:
                taken.append(f"TCP port {port} is already in use (bind failed on {where}); "
                             f"held by {port_owner(port)}")
        if taken:
            raise Abort("; ".join(taken) + ". A guest listener answers on this PC's LAN address, so a "
                        "scenario would reach that listener's guest, not this run's. Stop the other "
                        "Dolphin (or whatever holds the port) and run again.")

    def agent_link(self):
        """This run's own Dolphin: the PC's outbound address (where Dolphin binds guest sockets)
        on agent_port, and each call first checks the listener belongs to this Dolphin."""
        port = self.opt["agent_port"]
        if not port:
            raise NotSupported("set the dolphin option agent_port (4299 for hbc-reborn's agent)")
        return _agent.AgentLink(_hbc_tool(), lan_address(), port,
                                lambda: self._own_listener(int(port)))

    def _own_listener(self, port):
        if not self.alive():
            raise StepFailed("Dolphin is not running, so there is no guest agent to talk to")
        if self.exe.endswith(".app"):       # `open` starts it: the process is not ours to match
            return
        pids = port_listeners(port)
        if pids and self.proc.pid not in pids:
            raise StepFailed(f"TCP port {port} is held by {port_owner(port)}, not by this run's "
                             f"Dolphin (pid {self.proc.pid}): refusing to talk to it")

    def send(self, image, args, wait=True):
        """run.send on Dolphin is run.boot: Dolphin has no uploader, and its output is its own
        log, which nothing in the guest can own or clear. WAIT is ignored. A second send (or a
        send after run.boot) stops the run, as a second run.boot does."""
        from .session import RunStop
        if args:
            raise NotSupported("the dolphin target cannot pass argv to an app")
        if self.proc:
            raise RunStop("run.send on Dolphin is a boot, and a scenario boots once; make the "
                          "second send its own scenario")
        self.boot(image, args)

    def _check_free_space(self):
        """Refuse to start on a nearly full drive: a run can write gigabytes."""
        need = float(self.opt["min_free_gb"])
        where = self.record.dir.parent
        free = shutil.disk_usage(where).free
        if free < need * 1000 ** 3:
            raise Abort(f"only {free / 1e9:.1f} GB free on the drive holding {where}; a run needs "
                        f"{need:g} GB (min_free_gb; `wii_run.py clean` frees space)")

    def _shaders(self):
        """Share Cache/Shaders between runs of one video backend, one run at a time (a lock);
        a run that finds the lock taken compiles into its own cache instead."""
        if self.opt["preset"] in ("fast", "turbo") or not self.opt["shared_shaders"]:
            return
        backend = next((s.split("=", 1)[1] for s in self.opt["set"]
                        if s.startswith("Dolphin.Core.GFXBackend=")), "default")
        shared = self.record.dir.parent / ".cache" / f"shaders-{backend}"
        shared.mkdir(parents=True, exist_ok=True)
        lock = shared.with_suffix(".lock")
        try:
            fd = os.open(lock, os.O_CREAT | os.O_EXCL | os.O_WRONLY)
            os.write(fd, str(os.getpid()).encode())
            os.close(fd)
        except FileExistsError:
            if time.time() - lock.stat().st_mtime < 7200:
                return
            lock.write_bytes(str(os.getpid()).encode())       # a lock left by a crash
        (self.profile / "Cache").mkdir(exist_ok=True)
        _link_dir(self.profile / "Cache" / "Shaders", shared)
        self.shader_lock = lock

    def sd(self, folder, to=""):
        if self.proc:
            raise Abort("run.sd(...) must come before run.boot(...)")
        shutil.copytree(folder, self.sd_dir / to, dirs_exist_ok=True)

    def boot(self, image, args):
        settings = list(BASE) + PRESETS[self.opt["preset"]]
        if self.opt["input"] == "script":
            settings.append("Dolphin.Input.BackgroundInput=True")   # its window never has focus
        if self.sd_dir.exists():
            # Sized to the content: Dolphin's "Auto" adds at least 512 MiB of free space
            # (Common/FatFsUtil.cpp), a 537 MB image per run; 64 MiB is its smallest choice.
            mib = max(64, -(-tree_bytes(self.sd_dir) * 2 // (1 << 20)))
            settings += ["Dolphin.Core.WiiSDCard=True", "Dolphin.Core.WiiSDCardAllowWrites=True",
                         "Dolphin.Core.WiiSDCardEnableFolderSync=True",
                         f"Dolphin.Core.WiiSDCardFilesize={mib << 20}",
                         f"Dolphin.General.WiiSDCardSyncFolder={self.sd_dir}",
                         f"Dolphin.General.WiiSDCardPath={self.profile / 'sd.raw'}"]
        else:
            # No card unless the scenario stages one. Dolphin creates a 128 MiB image whenever
            # the app opens the SD device, card or not (IOS/SDIO/SDIOSlot0.cpp, OpenInternal),
            # unless the image path opens: an empty file does, and costs nothing.
            (self.profile / "sd.raw").write_bytes(b"")
            settings += ["Dolphin.Core.WiiSDCard=False",
                         f"Dolphin.General.WiiSDCardPath={self.profile / 'sd.raw'}"]
        if self.opt["mmu"]:
            settings.append("Dolphin.Core.MMU=True")
        if self.opt["cache"]:
            settings.append("Dolphin.Core.AccurateCPUCache=True")
        if image.suffix.lower() == ".wad":
            settings.append("Dolphin.Core.EnableCheats=True")       # keeps HBReload out of HBC
        if self.opt["gecko"]:
            settings.append("Dolphin.Core.SlotB=7")     # EXIDeviceType::Gecko (EXI_Device.h)
        if self.opt["gdb"]:
            settings.append(f"Dolphin.General.GDBPort={self.gdb_port}")
        settings += self.opt["set"]
        args = ["-b","-e", str(image), "-u", str(self.profile)]
        for s in settings:
            args += ["-C", s]
        cmd = (["open", "-n", "-W", "-a", self.exe, "--args"] + args if self.exe.endswith(".app")
               else [self.exe] + args)
        (self.record.dir / "command.txt").write_bytes(subprocess.list2cmdline(cmd).encode() + b"\n")
        kw = {}
        if os.name == "nt":
            si = subprocess.STARTUPINFO()
            si.dwFlags |= subprocess.STARTF_USESHOWWINDOW
            # 7 SW_SHOWMINNOACTIVE, 4 SW_SHOWNOACTIVATE, 1 SW_SHOWNORMAL (activates)
            si.wShowWindow = {"minimized": 7, "focus": 1}.get(self.opt["window"], 4)
            kw["startupinfo"] = si
        self.record.data["target"] = {
            "dolphin": self.exe, "preset": self.opt["preset"], "window": self.opt["window"],
            "input": self.opt["input"], "controller": self.opt["controller"], "settings": settings,
            "shared_shaders": bool(self.shader_lock)}
        self.record.save()
        self.t_boot = time.monotonic()
        self.proc = subprocess.Popen(cmd, **kw)
        if self.opt["gecko"]:
            self.gecko = _gecko.GeckoReader(self.ports_before,
                                            cap_bytes=int(float(self.opt["log_cap_mb"]) * MB))
        if self.opt["gdb"]:
            # Dolphin boots no further until a client connects; this one lets the CPU go on.
            try:
                self.gdb = _gdb.GdbStub(self.gdb_port, wait=60)
            except _gdb.GdbError as e:
                self.stop()
                raise Abort(str(e))
            self.record.data["target"]["gdb_port"] = self.gdb_port
            self.record.save()

    # ---- guest memory, through the GDB stub (option gdb=True) -----------------------------
    def _gdb_call(self, method, *args):
        if not self.gdb or not self.alive():
            raise StepFailed("Dolphin is not running (or has no GDB stub), so guest memory "
                             "cannot be read")
        try:
            return getattr(self.gdb, method)(*args)
        except (_gdb.GdbError, OSError) as e:
            raise StepFailed(f"GDB stub: {e}") from e

    def peek(self, addr, length):
        return self._gdb_call("peek", addr, length)

    def pc(self):
        return self._gdb_call("pc")

    def poke(self, addr, data):
        return self._gdb_call("poke", addr, data)

    def regs(self):
        return self._gdb_call("regs")

    def backtrace(self, elf, depth):
        return self._gdb_call("backtrace", elf, depth)

    @contextlib.contextmanager
    def paused(self):
        """Stop the CPU for the block (reads inside see one moment); it runs on after."""
        self._gdb_call("pc")            # the same checks and error as any read
        try:
            with self.gdb.paused():
                yield
        except (_gdb.GdbError, OSError) as e:
            raise StepFailed(f"GDB stub: {e}") from e

    # ---- while it runs -------------------------------------------------------------------
    def poll(self):
        if not self.placed and GEOMETRY.match(str(self.opt["window"])):
            self._place()
        if self.runaway:                # already stopped for size: read nothing more
            return ""
        self._check_caps()
        try:
            with open(self.log, "rb") as f:
                f.seek(self.pos)
                data = f.read(READ_MAX)
        except OSError:
            return ""
        self.pos += len(data)
        new = data.decode(errors="replace")
        seg = list(SEGMENT.finditer(new))
        if seg and self.text:           # a second boot in one run: its own segment
            new = new[seg[-1].start():]
        if self.gecko:                  # USB Gecko lines, told apart by their prefix
            new += self.gecko.read(GECKO_PREFIX)
        self.text += new
        return new

    def _check_caps(self):
        """Runaway output: a guest has made Dolphin log gigabytes (WiiStation: 28.5 GB in 25
        minutes). Stop it, cut the log's middle, and end the run as an ERROR."""
        try:
            size = self.log.stat().st_size
        except OSError:
            size = 0
        cap = float(self.opt["log_cap_mb"]) * MB
        what = None
        if size > cap:
            what = f"log passed {self.opt['log_cap_mb']:g} MB"
        elif time.monotonic() >= self.next_dump_check and self.profile.exists():
            self.next_dump_check = time.monotonic() + DUMP_EVERY
            used = tree_bytes(self.profile)
            if used > float(self.opt["dump_cap_mb"]) * MB:
                what = (f"profile passed {self.opt['dump_cap_mb']:g} MB "
                        f"({used / MB:.0f} MB: dumps, SD image)")
        if not what:
            return
        self.runaway = what
        self.stop()
        tail = self._cut_log(cap)
        if not what.startswith("log"):
            self._cut_dumps()
        raise Abort(f"{what}: runaway output; the last lines were:\n{tail}")

    def _cut_log(self, cap):
        """Keep the log's first and last bytes, drop the middle, say so at the cut. Returns
        the last few lines."""
        keep = int(min(KEEP_ENDS, cap // 4)) or 1
        try:
            size = self.log.stat().st_size
            with open(self.log, "rb") as f:
                head = f.read(keep)
                f.seek(max(keep, size - keep))
                tail = f.read()
        except OSError:
            return "    (no log)"
        if size > 2 * keep:
            head = head[:head.rfind(b"\n") + 1] or head
            tail = tail[tail.find(b"\n") + 1:] if b"\n" in tail else tail
            note = (f"\n[wiikit: log cut here: {size - len(head) - len(tail)} of {size} bytes "
                    f"dropped, the run was stopped for runaway output]\n").encode()
            tmp = self.log.with_name(self.log.name + ".cut")
            tmp.write_bytes(head + note + tail)
            os.replace(tmp, self.log)
        lines = tail.decode(errors="replace").rstrip().splitlines()[-5:]
        return "\n".join("    " + l[:200] for l in lines) or "    (nothing)"

    def _cut_dumps(self):
        """Keep the first few files of the Dump folder as samples, delete the rest."""
        dump = self.profile / "Dump"
        files = sorted(f for f in dump.rglob("*") if f.is_file()) if dump.exists() else []
        for f in files[5:]:
            f.unlink(missing_ok=True)
        if files:
            (dump / "WIIKIT-CUT.txt").write_bytes(
                f"wiikit: the run was stopped for runaway output; {max(0, len(files) - 5)} of "
                f"{len(files)} dump files were deleted, the first 5 kept.\n".encode())

    def alive(self):
        return self.proc is not None and self.proc.poll() is None

    def tap(self, button, hold=0.2, wait=time.sleep):
        self.buttons(add=button)
        wait(hold)
        self.buttons(remove=button)

    def buttons(self, add=None, remove=None):
        self.pad.set(add, remove)

    def audio_dump_dir(self):
        return self.profile / "Dump" / "Audio"

    def stick(self, x, y):
        self.pad.stick(x, y)

    def _windows(self):
        """This run's visible top-level windows (Windows only)."""
        import ctypes
        from ctypes import wintypes
        user32, found = ctypes.windll.user32, []
        proto = ctypes.WINFUNCTYPE(wintypes.BOOL, wintypes.HWND, wintypes.LPARAM)

        def each(hwnd, _):
            pid = wintypes.DWORD()
            user32.GetWindowThreadProcessId(hwnd, ctypes.byref(pid))
            if pid.value == self.proc.pid and user32.IsWindowVisible(hwnd):
                found.append(hwnd)
            return True
        user32.EnumWindows(proto(each), 0)
        return found

    def _place(self):
        if os.name != "nt" or time.monotonic() - self.t_boot > 30:
            self.placed = True
            if os.name != "nt":
                self.record.data["target"]["window_note"] = "window geometry is Windows-only for now"
            return
        x, y, w, h = map(int, GEOMETRY.match(self.opt["window"]).groups())
        wins = self._windows()
        if wins:
            import ctypes
            for hwnd in wins:       # SWP_NOZORDER 0x4 | SWP_NOACTIVATE 0x10
                ctypes.windll.user32.SetWindowPos(hwnd, 0, x, y, w, h, 0x14)
            self.placed = True

    # ---- after ---------------------------------------------------------------------------
    def stop(self):
        """Stop this run's Dolphin: a clean close first (Dolphin then writes the synced SD
        folder back), then a kill after 10 s."""
        if self.proc is None or self.stopped:
            return
        if self.gdb:                    # leave the CPU running: the stub has no detach
            self.gdb.close()
        if self.alive():
            try:
                if os.name == "nt":
                    import ctypes
                    for hwnd in self._windows():
                        ctypes.windll.user32.PostMessageW(hwnd, 0x0010, 0, 0)     # WM_CLOSE
                elif not self.exe.endswith(".app"):
                    self.proc.terminate()          # SIGTERM: DolphinQt stops cleanly on it
                self.proc.wait(10)
                self.stopped = "clean"
            except Exception:
                if self.exe.endswith(".app"):
                    subprocess.run(["pkill", "-f", str(self.profile)])
                self.proc.kill()                   # this run's process only
                self.proc.wait()
                self.stopped = "killed"
        else:
            self.stopped = f"exited ({self.proc.returncode})"
        self.record.data.setdefault("target", {})["stopped"] = self.stopped
        if self.gecko:                  # Dolphin closed its end: read what was left
            self.gecko.close()
        self.poll()

    def _fetch_sd_image(self, rel, dest):
        """sd:/REL from the run's SD image (sd.raw), read without mounting it. Returns False
        when there is no usable image (the caller falls back to the synced folder); raises
        FileNotFoundError when the image is fine and the file is not in it."""
        image = self.profile / "sd.raw"
        try:
            if image.stat().st_size == 0:
                return False
            img = _sdimage.FatImage(image)
        except (OSError, _sdimage.NotFat32):
            return False
        with img:
            short = img.extract(rel, dest)
            info = self.record.data["target"]
            how = "image"
            if img.dirty:
                how += " (card left dirty)"
            if self.stopped == "killed":
                how += " (Dolphin was killed: what it still held in memory is lost)"
            info.setdefault("sd_reads", {})[rel] = how
            if short:
                info.setdefault("sd_short", []).extend(short)
            self.record.save()
        return True

    def fetch(self, path, dest):
        """sd:/... from the run's SD image, else the synced folder; nand:/... from the
        profile's NAND. Stops the run first (Dolphin closes the card, and writes the folder
        back, only when it shuts down).

        The image is the main path: it holds what the app wrote even when Dolphin was killed
        or never synced the folder back, and a killed run's folder still holds the files that
        were staged (an old copy of what the app rewrote), which would be returned as if the
        app had written them. The folder is the fallback, for a run with no readable image."""
        self.stop()
        kind, _, rel = path.partition(":/")
        if kind == "sd":
            try:
                if self._fetch_sd_image(rel, dest):
                    return
            except FileNotFoundError:
                raise FileNotFoundError(f"{path}: not in this run's SD image") from None
        base = {"sd": self.sd_dir, "nand": self.profile / "Wii"}.get(kind)
        src = base / rel if base else None
        if not src or not src.exists():
            raise FileNotFoundError(f"{path}: not in this run's {kind or 'profile'}")
        (shutil.copytree if src.is_dir() else shutil.copy2)(src, dest)

    def finish(self, verdict, reason=""):
        self.stop()
        if self.pad:
            self.pad.close()
        if self.log.exists():
            shutil.copy2(self.log, self.record.dir / "target.log")
            self.record.artifact("log", self.record.dir / "target.log")
        if self.gecko:
            (self.record.dir / "gecko.log").write_bytes(bytes(self.gecko.raw))
            self.record.artifact("gecko.log", self.record.dir / "gecko.log")
            self.record.data["target"]["gecko"] = {"port": self.gecko.port,
                                                   "bytes": len(self.gecko.raw),
                                                   "capped": self.gecko.capped}
        link = self.profile / "Cache" / "Shaders"
        if self.shader_lock:
            _unlink_dir(link)
            self.shader_lock.unlink(missing_ok=True)
        t = self.record.data["target"]
        t["stop"] = self.stopped
        t["profile_bytes"] = tree_bytes(self.profile) if self.profile.exists() else 0
        if self.profile.exists() and verdict in ("PASS", "SKIP") and not self.opt["keep_profile"]:
            shutil.rmtree(self.profile, ignore_errors=True)
            t["profile"] = "deleted"
        else:
            t["profile"] = str(self.profile)
        self.record.save()


from . import dolphin_steps  # noqa: E402,F401  (registers run.peek, run.pc, run.xfb)
