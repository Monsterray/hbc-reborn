#!/usr/bin/env python3
"""End-to-end test of the update install in Dolphin, with no real Wii.

What it runs: the same verify + install code HBC's update.c uses
(sdk/wiiupdate: wiiupdate_verify, wiiupdate_wad_install, and nandperm.c's
sigcheck lift), on signed blobs read from the emulated SD card instead of
downloaded, in tests/apps/wiiupdate_install_app. The key is a throwaway test key
(keys/pr16-test.pem, git-ignored), never the project's.

  1. a throwaway Dolphin profile (-u) gets this build's retail WAD installed
     (the channel as the installed version);
  2. session A: blobs that must be refused (tampered WAD, signature by another
     key, a 63-byte signature, a lower version, the same version): the title's
     files in the NAND must be byte for byte as before;
  3. session B: a good signature on a higher version: it passes the
     signature, the parse and the version check, reaches ES_AddTicket and is
     stopped there (-2011, IOSC_FAIL_CHECKVALUE), with the NAND unchanged;
  4. session C: all of them again: unchanged.

What Dolphin can not show: a successful install. Its ES verifies signatures
for real (a WAD import at boot is the exception), and the release WAD is
fakesigned, which a real IOS accepts only with the signature check lifted
(nandperm.c). There is no IOS code in the guest's memory to patch here, so the
lift finds nothing and the app runs in "mode dolphin", where an install goes on
without it. The install itself, the lift and the restore need the real Wii
(tests/wii/wii_wiiupdate.py --install). The pure scan that finds the patch sites is
tested on the PC (tests/host/test_wiiupdate.py).

usage: tests/dolphin/dolphin_wiiupdate_install.py [--keep]
needs: channel/title/channel_retail.wad (make -C channel), the app
       (make -C tests/apps/wiiupdate_install_app), keys/pr16-test.pem.
"""

import hashlib
import pathlib
import re
import subprocess
import sys
import tempfile
import time

root = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(root / "tests" / "lib"))
import testenv  # noqa: E402,F401  tools/ and every test layer on sys.path
import dolphin_smoke  # noqa: E402

WAD = root / "channel" / "title" / "channel_retail.wad"
APP = root / "tests" / "apps" / "wiiupdate_install_app" / "wiiupdate_install_app.dol"
MAKE_BLOBS = root / "tests" / "lib" / "make_update_blobs.py"
SESSION_S = 45

REFUSED = ["tampered", "wrongkey", "shortsig", "down", "same"]


def title_files(profile):
    """{relative path: sha1} of the channel's NAND title folder and ticket."""
    nand = profile / "Wii"
    found = {}
    for base in (nand / "title" / "00010001" / "4f484243", nand / "ticket" / "00010001"):
        for path in sorted(base.rglob("*")) if base.exists() else []:
            if path.is_file() and (base.name != "00010001" or path.name == "4f484243.tik"):
                found[path.relative_to(nand).as_posix()] = hashlib.sha1(path.read_bytes()).hexdigest()
    return found


def tmd_version(profile):
    tmd = profile / "Wii" / "title" / "00010001" / "4f484243" / "content" / "title.tmd"
    if not tmd.exists():
        return None
    return int.from_bytes(tmd.read_bytes()[0x1DC:0x1DE], "big")


def packed(version):
    major, minor, patch = (int(x) for x in version.split("."))
    return major << 11 | minor << 5 | patch


def close_dolphin(run):
    """A normal close, so Dolphin copies its SD card back to the folder."""
    subprocess.run(["taskkill", "/PID", str(run.proc.pid)], capture_output=True)
    try:
        run.proc.wait(timeout=30)
    except subprocess.TimeoutExpired:
        run.stop()


def boot(run, image):
    """Another Dolphin on the same profile (the NAND and the SD card stay)."""
    args = ["-b", "-e", str(image), "-u", str(run.profile)]
    for setting in dolphin_smoke.SETTINGS + dolphin_smoke.SD_SETTINGS:
        args += ["-C", setting]
    run.proc = subprocess.Popen([run.dolphin] + args, cwd=run.profile)


def session(run, sd, cases, label):
    """One run of the app on cases [(name, expect)]; the report's text."""
    (sd / "cases.txt").write_text("mode dolphin\n" + "".join(
        f"case {name} sd:/wiiupdate_test/{name}.wad sd:/wiiupdate_test/{name}.wad.sig {expect}\n"
        for name, expect in cases))
    report = sd / "install_result.txt"
    report.unlink(missing_ok=True)
    print(f"-- session {label}: {', '.join(n + '=' + e for n, e in cases)}", flush=True)
    boot(run, APP)
    time.sleep(SESSION_S)
    close_dolphin(run)
    text = report.read_text(errors="replace") if report.exists() else ""
    for line in run.faults():
        print("fault: " + line[:160])
    print(text, flush=True)
    return text


def check_session(text, cases):
    ok = text.rstrip().endswith("done")
    for i, (name, _) in enumerate(cases, 1):
        m = re.search(rf"^RESULT {i} {name} (PASS|FAIL)", text, re.M)
        ok = ok and bool(m) and m[1] == "PASS"
    return ok and "fails: 0" in text


def main():
    for need in (WAD, APP):
        if not need.exists():
            sys.exit(f"{need} is missing (see the usage)")
    blobs = pathlib.Path(tempfile.mkdtemp(prefix="hbc-update-blobs-"))
    subprocess.run([sys.executable, str(MAKE_BLOBS), str(blobs)], check=True)
    files = {}
    for path in blobs.iterdir():
        files["Load/WiiSDSync/wiiupdate_test/" + path.name] = path.read_bytes()

    run = dolphin_smoke.Dolphin(WAD, sd=True, net=False, files=files)
    sd = run.profile / "Load" / "WiiSDSync" / "wiiupdate_test"
    problems = []
    try:
        # 1. the installed channel: Dolphin imports the WAD into the profile's NAND
        time.sleep(40)
        close_dolphin(run)
        base_version = tmd_version(run.profile)
        base = title_files(run.profile)
        print(f"installed channel: version {base_version}, {len(base)} NAND files")
        if base_version is None or not base:
            sys.exit("FAIL: Dolphin did not install the channel WAD")

        # 2. blobs that must be refused
        refused = [(n, "refused") for n in REFUSED]
        if not check_session(session(run, sd, refused, "A (refused)"), refused):
            problems.append("session A: a refused blob was not refused as expected")
        after_a = title_files(run.profile)
        if after_a != base:
            problems.append("session A: the NAND changed: " + ", ".join(
                k for k in set(base) | set(after_a) if base.get(k) != after_a.get(k)))
        if tmd_version(run.profile) != base_version:
            problems.append("session A: the TMD version changed")

        # 3. the good update: passes every check of ours, then Dolphin's ES
        # (which, unlike a patched IOS, does check signatures) rejects the
        # WAD's fakesigned ticket with -2011 before anything is written.
        up = [("up", "refused")]
        text = session(run, sd, up, "B (good signature, ES says no)")
        if not check_session(text, up) or "ES_AddTicket: -2011" not in text:
            problems.append("session B: the good update did not reach ES and stop there")
        if title_files(run.profile) != base or tmd_version(run.profile) != base_version:
            problems.append("session B: ES's refusal changed the NAND")

        # 4. everything again
        again = refused + up
        if not check_session(session(run, sd, again, "C (all refused again)"), again):
            problems.append("session C: a blob was not refused as expected")
        if title_files(run.profile) != base or tmd_version(run.profile) != base_version:
            problems.append("session C: the NAND changed")
    finally:
        run.close()
    print("PASS" if not problems else "FAIL")
    for p in problems:
        print("  " + p)
    return 1 if problems else 0


if __name__ == "__main__":
    sys.exit(main())
