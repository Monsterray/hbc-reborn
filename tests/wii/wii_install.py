#!/usr/bin/env python3
"""Install this tree's HBC WADs on a bench Wii, then check what runs.

Each WAD is put on the SD card (sd:/wad/<its name>) and installed by
tests/apps/wadinstall through IOS 249 (a d2x cIOS, whose ES takes fakesigned
titles). The installer is sent with --no-wait (it never closes its log) and
its report, sd:/wadinstall/result.txt, must end in "done" and name the
installed version. It exits to the reload stub, which starts the installed
HBC, so give the WAD of the title the Wii runs last: after it HBC must
answer with this tree's build (channel/channelapp/build_tag.h). At the end
tests/apps/netlog_app is sent once: its exit relaunches the installed HBC,
which must join the network by itself within 180 s, so a WAD whose network
start is broken fails here. Every wait and every hbc.py call has a deadline;
exit 1 on any failure, before anything else runs.

usage (a queue job):
  wiibench.py add --wii devwii --name install --cwd REPO --timeout 1200 -- \\
      <python> tests/wii/wii_install.py LULZ.wad OHBC.wad [-- CMD ARGS...]
Anything after "--" runs only when every install passed (install and test
in one job, so a test never runs on the old HBC)."""
import os
import pathlib
import re
import subprocess
import sys
import tempfile
import time

ROOT = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "tools"))
import hbc as H  # noqa: E402

INSTALLER = ROOT / "tests/apps/wadinstall/wadinstall.dol"
RELAUNCH = ROOT / "tests/apps/netlog_app/netlog_app.dol"   # exits by itself
IOS = "249"


def log(msg):
    print(f"[{time.strftime('%H:%M:%S')}] {msg}", flush=True)


def hbc(ip, *args, timeout=180):
    cmd = [sys.executable, str(ROOT / "tools/hbc.py"), "--wii", ip, *args]
    try:
        r = subprocess.run(cmd, capture_output=True, text=True, timeout=timeout)
    except subprocess.TimeoutExpired:
        r = subprocess.CompletedProcess(cmd, 1, "", f"no answer in {timeout} s")
    out = (r.stdout + r.stderr).strip()
    log(f"hbc.py {' '.join(args)} -> {r.returncode}" + (f"\n{out[-800:]}" if out else ""))
    return r


def running(ip):
    """HBC's version, or None while it does not answer (or an app runs)."""
    try:
        v = H.version(ip)
    except Exception:
        return None
    return None if v.endswith(H.AGENT_SUFFIX) else v


def wait_hbc(ip, seconds, what):
    end = time.monotonic() + seconds
    while time.monotonic() < end:
        v = running(ip)
        if v:
            log(f"HBC answers: {v} ({what})")
            return v
        time.sleep(5)
    log(f"HBC did not answer in {seconds} s ({what})")
    return None


def install(ip, wad, work):
    """Installs one WAD; its report's "installed: version ..." line, or None."""
    sd = f"sd:/wad/{wad.name}"
    log(f"== install {wad.name}")
    hbc(ip, "rm", "sd:/wadinstall/result.txt")
    if hbc(ip, "put", str(wad), sd, timeout=300).returncode:
        return None
    if hbc(ip, "send", "--no-wait", str(INSTALLER), sd, IOS).returncode:
        return None
    report, text = work / "wadinstall.txt", ""
    end = time.monotonic() + 300
    while time.monotonic() < end:
        time.sleep(10)
        if not running(ip):
            continue                 # the installer still runs
        if hbc(ip, "get", "sd:/wadinstall/result.txt", str(report)).returncode == 0:
            text = report.read_text(errors="replace")
            if text.strip().endswith(("done", "failed")):
                break
    log("wadinstall's report:\n" + text[-800:])
    m = re.search(r"^installed: version .*$", text, re.M)
    return m.group(0) if text.strip().endswith("done") and m else None


def relaunch(ip, build):
    """Leaves HBC for an app and comes back: the installed HBC starts afresh
    and joins the network with nobody's help."""
    log("== relaunch")
    start = time.monotonic()
    if hbc(ip, "send", "--no-wait", str(RELAUNCH)).returncode:
        log("FAIL: the relaunch app was not sent")
        return False
    try:
        H.relaunch_wait(ip, build, 180)
        up = H.status(ip)["uptime_ms"] / 1000
        if up > time.monotonic() - start + 5:
            raise H.HBCError(f"HBC never left: it has run for {up:.0f} s")
    except (H.HBCError, OSError) as e:
        log(f"FAIL: after a relaunch, {e}")
        return False
    log(f"PASS: after a relaunch HBC {build} answers ({time.monotonic() - start:.0f} s)")
    return True


def main(argv):
    ip = os.environ.get("WII_BENCH_IP") or sys.exit("no WII_BENCH_IP: run it through the bench queue")
    then = argv[argv.index("--") + 1:] if "--" in argv else []
    wads = [pathlib.Path(a) for a in (argv[:argv.index("--")] if "--" in argv else argv)]
    if not wads or not all(w.is_file() for w in wads):
        sys.exit(__doc__)
    for app in (INSTALLER, RELAUNCH):
        if not app.exists():
            sys.exit(f"build {app.relative_to(ROOT)} first")
    build = re.search(r'CHANNEL_BUILD_STR "([^"]+)"',
                      (ROOT / "channel/channelapp/build_tag.h").read_text()).group(1)
    log(f"Wii {ip}: {wait_hbc(ip, 120, 'before') or 'no HBC'}; installing build {build}")
    with tempfile.TemporaryDirectory() as tmp:
        for wad in wads:
            done = install(ip, wad, pathlib.Path(tmp))
            if not done:
                log(f"FAIL: {wad.name} was not installed")
                return 1
            log(f"PASS: {wad.name}: {done}")
            if not wait_hbc(ip, 180, f"after {wad.name}"):
                return 1
    v = wait_hbc(ip, 60, "at the end")
    if v != build:
        log(f"FAIL: HBC answers {v}, not this tree's build {build}")
        return 1
    log(f"PASS: HBC {build} runs")
    if not relaunch(ip, build):
        return 1
    if then:
        log("== " + " ".join(then))
        return subprocess.run(then, cwd=ROOT).returncode
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
