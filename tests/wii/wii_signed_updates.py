#!/usr/bin/env python3
"""The signed-updates work (PR 16 and the release pipeline) on the dev Wii, in
one ATTENDED queue job: it installs this tree's HBC and lifts IOS's signature
check, so have someone at the Wii. It writes OHBC's title and ticket on the
NAND, and always puts back the OHBC that was installed before.

  1. HBC answers; OHBC's installed version is read, and its WAD must be on
     the SD card as sd:/wad/hbc-reborn-X.Y.Z-OHBC.wad (the way back);
  2. this tree's retail WAD (channel/title/channel_retail.wad) is installed
     as OHBC through tests/apps/wadinstall on IOS 249, and HBC must answer
     with this tree's build (channel/channelapp/build_tag.h);
  3. that HBC, as the installed channel, starts its update check (the
     project's key is built in), then saves the Mii faces (`hbc.py
     mii-faces`: nandperm.c's NAND permission patch) and launches
     tests/apps/sigscan_probe (the play log's patch on the launch). The
     probe then shows that HBC left MEM2_PROT at 1 and IOS's signature-check
     site as found, the one sigscan.c's table lists;
  4. tests/wii/wii_wiiupdate.py --install: the update install path on this
     HBC's IOS (refusals, the install with the lift, the lift put back), with
     this tree's WAD as its way back;
  5. ALWAYS: the OHBC of step 1 is installed again and must answer.

Build first: make -C channel (the retail WAD needs the common key), and
make -C tests/apps/X for wadinstall, nandget, sigscan_probe and
wiiupdate_install_app (the last needs keys/pr16-test-pubkey.h: tools/wadsign.py
keygen --no-passphrase keys/pr16-test.pem, then pubkey into that header).

usage: tests/wii/wii_signed_updates.py
queue: wiibench.py add --wii dev --name "signed-updates check (ATTENDED, writes OHBC)" --cwd REPO \\
           --timeout 3600 -- <venv python> tests/wii/wii_signed_updates.py
Exit status 0 when every check passed. The log and every report go to the job's
run folder ($WII_BENCH_OUT).
"""

import os
import pathlib
import re
import subprocess
import sys
import time

root = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(root / "tests" / "lib"))
import testenv  # noqa: E402,F401  tools/ and every test layer on sys.path
import wii_wiiupdate as W  # noqa: E402

PY = sys.executable
HBC = str(root / "tools" / "hbc.py")
WAD = root / "channel" / "title" / "channel_retail.wad"
BUILD_TAG = root / "channel" / "channelapp" / "build_tag.h"
APPS = root / "tests" / "apps"
OUT = pathlib.Path(os.environ.get("WII_BENCH_OUT", "."))
CHECKS = []


def log(text):
    print(text, flush=True)
    with open(OUT / "signed_updates.log", "a", encoding="utf-8") as f:
        f.write(text + "\n")


def check(ok, name, detail=""):
    CHECKS.append((name, bool(ok)))
    log(("PASS: " if ok else "FAIL: ") + name + ("" if ok else "  " + detail))
    return bool(ok)


def hbc(*args, timeout=600):
    log("$ hbc.py " + " ".join(args))
    try:
        r = subprocess.run([PY, HBC, *args], capture_output=True, text=True, timeout=timeout)
    except subprocess.TimeoutExpired:
        log("  (timed out)")
        return subprocess.CompletedProcess(args, 124, "", "timeout")
    if r.stdout.strip() or r.stderr.strip():
        log("  " + (r.stdout + r.stderr).strip().replace("\n", "\n  ")[-1500:])
    return r


def version():
    r = subprocess.run([PY, HBC, "--timeout", "3", "version"], capture_output=True, text=True)
    return r.stdout.strip() if r.returncode == 0 else None


def wait_hbc(seconds, what):
    end = time.monotonic() + seconds
    while time.monotonic() < end:
        v = version()
        if v and not v.endswith(" agent"):
            log(f"HBC answers: {v} ({what})")
            return v
        time.sleep(5)
    log(f"HBC did not answer in {seconds} s ({what})")
    return None


def install(wad_sd, what):
    """Installs a WAD from the SD card as OHBC through wadinstall on IOS 249."""
    hbc("rm", "sd:/wadinstall/result.txt")
    if hbc("send", "--no-wait", str(APPS / "wadinstall" / "wadinstall.dol"), wad_sd, "249").returncode:
        return check(False, f"{what}: wadinstall sent")
    end = time.monotonic() + 300
    text = ""
    while time.monotonic() < end and not text.strip().endswith(("done", "failed")):
        time.sleep(10)
        if not version():
            continue
        res = OUT / f"wadinstall-{what.replace(' ', '_')}.txt"
        if hbc("get", "sd:/wadinstall/result.txt", str(res)).returncode == 0 and res.exists():
            text = res.read_text(errors="replace")
    log("wadinstall:\n" + text[-600:])
    return check(text.strip().endswith("done"), f"{what}: wadinstall installed {wad_sd}")


def running(want, what):
    """HBC answers, reloading into the installed title if the old one still runs."""
    v = wait_hbc(180, what)
    if v and not v.startswith(want):
        hbc("send", "--no-wait", str(root / "channel" / "channelapp" / "channelapp-channel.dol"))
        time.sleep(20)
        v = wait_hbc(180, what + ", after a reload")
    return check(v and v.startswith(want), f"{what}: HBC {want} runs", str(v))


def main():
    wii = os.environ.get("WII_BENCH_IP")
    if wii != W.BENCH_WII or not os.environ.get("WII_BENCH_JOB_START"):
        sys.exit(f"refusing: this writes the NAND: run it as a queue job on {W.BENCH_WII} (WII_BENCH_IP is {wii!r})")
    OUT.mkdir(parents=True, exist_ok=True)
    build = re.search(r'CHANNEL_BUILD_STR "([^"]+)"', BUILD_TAG.read_text())[1]
    tree = build.split("+")[0]
    for dol in ("wadinstall/wadinstall.dol", "nandget/nandget.dol", "sigscan_probe/sigscan_probe.dol",
                "wiiupdate_install_app/wiiupdate_install_app.dol"):
        if not (APPS / dol).exists():
            sys.exit(f"refusing: tests/apps/{dol} is not built")
    if not WAD.exists():
        sys.exit("refusing: channel/title/channel_retail.wad is not built")

    # 1. what is installed, and the way back
    before = wait_hbc(120, "at the start")
    if not before:
        sys.exit("refusing: HBC does not answer")
    old = before.split("+")[0].split()[0]
    old_sd = f"sd:/wad/hbc-reborn-{old}-OHBC.wad"
    old_pc = OUT / "restore" / f"hbc-reborn-{old}-OHBC.wad"
    old_pc.parent.mkdir(parents=True, exist_ok=True)
    if hbc("get", old_sd, str(old_pc)).returncode or W.restore_wad_version(old_pc) != W.packed(old):
        sys.exit(f"refusing: {old_sd}, the WAD of the installed HBC {old}, is not on the SD card")
    log(f"installed: HBC {old}; this tree: {build}; the way back: {old_sd}")
    if W.packed(tree) <= W.packed(old):
        sys.exit(f"refusing: this tree's {tree} is not newer than the installed {old}")

    tree_sd = f"sd:/wad/hbc-reborn-{tree}-OHBC.wad"
    try:
        # 2. this tree's HBC as the installed channel
        hbc("put", str(WAD), tree_sd, timeout=300)
        if install(tree_sd, "this tree") and running(build, "this tree's HBC installed"):
            # 3. the channel: its update check at start, the Mii faces, the play log on a launch
            time.sleep(60)
            check(wait_hbc(60, "a minute after the start (the update check ran)"),
                  "HBC answers a minute after its update check")
            r = hbc("mii-faces", timeout=300)
            check(r.returncode == 0, "Save Mii faces (NAND permission patch) works")
            hbc("rm", "sd:/sigscan_probe/report.txt")
            hbc("send", "--no-wait", str(APPS / "sigscan_probe" / "sigscan_probe.dol"))
            time.sleep(30)
            wait_hbc(300, "after the probe")
            rep = OUT / "sigscan_report.txt"
            hbc("get", "sd:/sigscan_probe/report.txt", str(rep))
            text = rep.read_text(errors="replace") if rep.exists() else ""
            check("MEM2_PROT at start 0x0001" in text,
                  "HBC left MEM2_PROT at 1 after the Mii faces and the launch", text[:300])
            check(re.search(r"SCAN C.*?0x93a75626 \(above heap start\): 20 07 4b 0b.*EXACT", text, re.S),
                  "IOS's signature-check site is as found (20 07 4B 0B at 0x93A75626)")
            check(text.rstrip().endswith("done"), "the probe finished")
            wait_hbc(120, "before the update install test")

            # 4. the update install path on this HBC's IOS
            r = subprocess.run([PY, str(root / "tests" / "wii" / "wii_wiiupdate.py"), "--install",
                                "--restore", tree_sd], capture_output=True, text=True, timeout=2400,
                               env=dict(os.environ, WII_BENCH_OUT=str(OUT / "install_test")))
            (OUT / "install_test.log").write_text(r.stdout + r.stderr, encoding="utf-8")
            log("wii_wiiupdate.py --install:\n" + r.stdout[-2500:])
            check(r.returncode == 0, "wii_wiiupdate.py --install passed")
    except BaseException as e:  # noqa: BLE001 - the way back below must run
        check(False, "the checks completed", repr(e))
    finally:
        # 5. the HBC that was installed before
        log(f"-- way back: HBC {old} --")
        wait_hbc(180, "before the way back")
        if install(old_sd, "the way back"):
            v = wait_hbc(180, "after the way back")
            if v and not v.startswith(old):
                # The running HBC is this tree's: an app's return loads the installed one.
                # The probe only reads.
                hbc("send", "--no-wait", str(APPS / "sigscan_probe" / "sigscan_probe.dol"))
                time.sleep(30)
                v = wait_hbc(300, "after the way back, reloaded")
            check(v and v.startswith(old), f"HBC {old} is installed and runs again", str(v))
        else:
            log(f"THE WAY BACK FAILED: install {old_sd} with tests/apps/wadinstall on IOS 249 by hand")

    log("-- summary --")
    for name, ok in CHECKS:
        log(("PASS: " if ok else "FAIL: ") + name)
    ok = bool(CHECKS) and all(ok for _, ok in CHECKS)
    log("PASS" if ok else "FAIL")
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())
