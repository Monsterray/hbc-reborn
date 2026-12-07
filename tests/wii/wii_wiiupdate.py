#!/usr/bin/env python3
"""sdk/wiiupdate's HTTPS on the bench Wii, read-only (tests/apps/wiiupdate_app).

The app brings up the network, seeds the TLS random generator, opens a
session on a MEM2 region, GETs GitHub's latest release of Monsterray/hbc-reborn
and the SHA256SUMS of v1.15.0 through the redirect chain, checks the RTC and
that a host off the allowlist is refused before any connect. No update
signature is checked, nothing is installed, nothing is written to the NAND.
Its report is sd:/wiiupdate_test/result.txt; each step is checked here.

IOS's net_poll(POLLOUT) waits its whole timeout on a real Wii (Dolphin does
not): a TLS step that takes 15-20 s means the 10 ms poll slices stopped
working. Each TLS step must finish within a few seconds.

--install is the other test, and it WRITES THE NAND of the bench Wii (see
install_test below): it installs the update test WAD over the installed
OHBC through tests/apps/wiiupdate_install_app, then puts back the OHBC that
was installed before, from the WAD given with --restore. ATTENDED: the
install lifts IOS's signature check; have someone at the Wii.

usage: tests/wii/wii_wiiupdate.py            (a wii-bench queue job on 192.168.8.213)
       tests/wii/wii_wiiupdate.py --dolphin  (in Dolphin, after make -C tests/apps/wiiupdate_app)
       tests/wii/wii_wiiupdate.py --install --restore WAD
           (WRITES THE NAND; devwii only; the owner's OK first.) WAD is the
           OHBC WAD of the version the Wii holds now, on the PC or on the
           Wii's SD card (sd:/wad/hbc-reborn-X.Y.Z-OHBC.wad); it is checked
           against the installed TMD before anything is written.
build first: make -C tests/apps/wiiupdate_app (read-only run), or for --install
       tests/apps/wiiupdate_install_app, tests/apps/nandget and tests/apps/wadinstall
queue: wiibench.py add --wii devwii --name "wiiupdate read-only" --cwd REPO -- <venv python> tests/wii/wii_wiiupdate.py
       wiibench.py add --wii devwii --name "update install test (writes OHBC)" --cwd REPO --timeout 1800 \\
           -- <venv python> tests/wii/wii_wiiupdate.py --install --restore sd:/wad/hbc-reborn-X.Y.Z-OHBC.wad
"""

import hashlib
import os
import pathlib
import re
import subprocess
import sys
import time

root = pathlib.Path(__file__).resolve().parents[2]
BENCH_WII = "192.168.8.213"
PY = sys.executable
HBC = str(root / "tools" / "hbc.py")
APP = root / "tests" / "apps" / "wiiupdate_app" / "wiiupdate_app.dol"
RESULT = "sd:/wiiupdate_test/result.txt"

# Seconds (ms in the report) each step may take. The two TLS GETs include a
# DNS lookup, a connect, a handshake and the transfer.
LIMITS_MS = {1: 15000, 3: 8000, 4: 6000, 5: 8000, 7: 200}


def check_report(text):
    """True when every step passed in time and the report ended in done."""
    ok = True
    steps = {}
    for m in re.finditer(r"^RESULT (\d+) (.+?) (PASS|FAIL) ms=(\d+)", text, re.M):
        n, name, verdict, ms = int(m[1]), m[2], m[3], int(m[4])
        steps[n] = verdict
        limit = LIMITS_MS.get(n)
        slow = limit is not None and ms > limit
        print(f"step {n} {name}: {verdict} {ms} ms" + (f" TOO SLOW (limit {limit})" if slow else ""))
        ok = ok and verdict == "PASS" and not slow
    for n in (1, 2, 3, 4, 5, 6, 7, 8):
        if n not in steps:
            print(f"step {n}: missing from the report")
            ok = False
    if not text.rstrip().endswith("done"):
        print("report does not end in done")
        ok = False
    mem = re.findall(r"^MEM (\w+): .*malloc in use (\d+)", text, re.M)
    if len(mem) == 2 and int(mem[1][1]) > int(mem[0][1]) + 32768:
        print(f"malloc in use grew from {mem[0][1]} to {mem[1][1]}: a leak?")
        ok = False
    return ok


# ---- --install: the real install on the bench Wii, and the way back ----

OHBC_ID = 0x000100014F484243
LULZ_ID = 0x000100014C554C5A
UP_VERSION = "1.15.31"  # make_update_blobs.py's default for the good blob
TESTDIR = "sd:/wiiupdate_test"
BACKUP_SD = "sd:/pr16_backup"
# NAND folders backed up first, read-only (nandget --unlock). The data
# folders may not exist; every other one must copy cleanly.
# nandget copies the files of one folder, so each title folder is two entries
BACKUPS = {
    "ohbc_content": "/title/00010001/4f484243/content",
    "ohbc_data": "/title/00010001/4f484243/data",
    "lulz_content": "/title/00010001/4c554c5a/content",
    "lulz_data": "/title/00010001/4c554c5a/data",
    "tickets": "/ticket/00010001",
}
OPTIONAL_BACKUPS = ("ohbc_data", "lulz_data")

# The cases of the install run, in the order the app runs them: name, the
# outcome the app must report, and where a refusal must come from.
INSTALL_CASES = [
    ("tampered", "refused", "signature"),
    ("wrongkey", "refused", "signature"),
    ("shortsig", "refused", "signature"),
    ("down", "refused", "precheck"),
    ("same", "refused", "precheck"),
    ("up", "installed", "ok"),
]


def packed(version):
    major, minor, patch = (int(x) for x in version.split("."))
    return major << 11 | minor << 5 | patch


def unpacked(version):
    return f"{version >> 11}.{(version >> 5) & 63}.{version & 31}"


def tmd_fields(tmd):
    """(title id, title version) of a TMD blob; None when it is not one."""
    if len(tmd) < 4:
        return None
    body = {0x10000: 0x240, 0x10001: 0x140, 0x10002: 0x80}.get(int.from_bytes(tmd[:4], "big"))
    if body is None or len(tmd) < body + 0x9E:
        return None
    return int.from_bytes(tmd[body + 0x4C:body + 0x54], "big"), int.from_bytes(tmd[body + 0x9C:body + 0x9E], "big")


def wad_title(wad):
    """(title id, title version) of an installable WAD; None when it is not one."""
    if len(wad) < 0x20 or int.from_bytes(wad[:4], "big") != 0x20 or wad[4:6] not in (b"Is", b"ib"):
        return None

    def align(n):
        return (n + 63) & ~63

    cert, tik, tmd = (int.from_bytes(wad[i:i + 4], "big") for i in (8, 16, 20))
    at = align(0x20) + align(cert) + align(tik)
    if at + tmd > len(wad):
        return None
    return tmd_fields(wad[at:at + tmd])


def restore_wad_version(path):
    """The TMD version of the OHBC restore WAD at path. Exits when it is
    missing or is not an OHBC WAD."""
    path = pathlib.Path(path)
    if not path.exists():
        sys.exit(f"refusing: the restore WAD {path} is missing")
    data = path.read_bytes()
    fields = wad_title(data)
    if fields is None or fields[0] != OHBC_ID:
        sys.exit(f"refusing: {path} reads {fields}, not an OHBC WAD")
    print(f"restore WAD: version {fields[1]} ({fields[1]:#06x}), sha256 {hashlib.sha256(data).hexdigest()}")
    return fields[1]


def cases_text():
    return "mode wii\n" + "".join(
        f"case {n} {TESTDIR}/{n}.wad {TESTDIR}/{n}.wad.sig {expect}\n" for n, expect, _ in INSTALL_CASES)


def check_install_report(text, lulz_version, start, up_version=UP_VERSION):
    """Checks wiiupdate_install_app's report from the real Wii, where OHBC
    held version start before the run. Returns a list of (name, ok, detail);
    the detail is empty when it passed."""
    checks = []

    def check(name, ok, detail=""):
        checks.append((name, bool(ok), "" if ok else detail))

    new = packed(up_version)
    rows = {}
    for m in re.finditer(r"^RESULT (\d+) (\w+) (PASS|FAIL) expect=(\w+) outcome=(\d+) \((.*?)\) "
                         r"sites_lifted=(-?\d+) wad_version=(\d+) version (-?\d+) -> (-?\d+)", text, re.M):
        rows[m[2]] = dict(n=int(m[1]), verdict=m[3], outcome=int(m[5]), why=m[6], lifted=int(m[7]),
                          wad=int(m[8]), before=int(m[9]), after=int(m[10]))
    for i, (name, expect, why) in enumerate(INSTALL_CASES, 1):
        r = rows.get(name)
        if r is None:
            check(f"case {name}", False, "no RESULT line")
            continue
        ok = r["verdict"] == "PASS" and r["n"] == i
        if expect == "refused":
            ok = ok and r["outcome"] != 0 and r["why"].startswith(why) and r["before"] == r["after"] == start
            if why in ("signature", "precheck"):
                # refused before the IOS was touched (the version check comes
                # before the lift, so a downgrade never patches IOS)
                ok = ok and r["lifted"] == -1 and (why == "signature" or "not newer" in r["why"])
            else:
                ok = ok and 1 <= r["lifted"] <= 4
            check(f"case {name} refused ({why}), version stays {start}", ok, str(r))
        else:
            ok = ok and r["outcome"] == 0 and 1 <= r["lifted"] <= 4 and r["wad"] == new \
                and r["before"] == start and r["after"] == new
            check(f"case {name} installed, IOS lifted at 1-4 sites, version {start} -> {new}", ok, str(r))
    m = re.search(r"^RESULT lift_restored (PASS|FAIL) sites_found_again=(-?\d+)", text, re.M)
    check("the sigcheck lift was put back (the scan finds its sites again)", m and m[1] == "PASS", str(m and m[0]))
    for what, want_end in (("OHBC", new), ("LULZ", lulz_version)):
        want_start = start if what == "OHBC" else lulz_version
        a = re.search(rf"^INFO {what} version at start (-?\d+)", text, re.M)
        b = re.search(rf"^INFO {what} version at end (-?\d+)", text, re.M)
        check(f"{what} version at start is {want_start}", a and int(a[1]) == want_start, str(a and a[0]))
        if what == "LULZ" and not b:
            continue  # on a Wii the app reads only OHBC at the end; LULZ is read again after the restore
        check(f"{what} version at end is {want_end}", b and int(b[1]) == want_end, str(b and b[0]))
    check("the app counted no failures", re.search(r"^fails: 0$", text, re.M))
    check("the report ends in done", text.rstrip().endswith("done"))
    return checks


def check_backup_report(name, text):
    """True when a nandget report copied everything it listed, with the NAND
    permission check lifted and put back. A folder that is absent is fine
    only for the optional ones."""
    if not text.rstrip().endswith("done"):
        return False
    if name in OPTIONAL_BACKUPS and re.search(r"readdir -\d+", text):
        return True
    if "MISMATCH" in text or "readdir" in text:
        return False
    if not re.search(r"permission check lifted at [1-9]", text):
        return False
    if re.search(r": (open|stats|read|cannot write) |name too long", text):
        return False
    sizes = re.findall(r": (\d+) of (\d+) bytes", text)
    return bool(sizes) and all(a == b for a, b in sizes)


def tool(*args, check=True):
    print("$ hbc.py " + " ".join(args), flush=True)
    return subprocess.run([PY, HBC, *args], check=check)


def answers():
    return subprocess.run([PY, HBC, "--timeout", "3", "version"], capture_output=True).returncode == 0


def find_dol(rel):
    if (root / rel).exists():
        return root / rel
    sys.exit(f"refusing: {rel} is not built (make -C {pathlib.Path(rel).parent})")


def launch(dol, *args, wait_s=300):
    tool("send", "--no-wait", str(dol), *args, check=False)
    deadline = time.monotonic() + 30
    while answers() and time.monotonic() < deadline:
        time.sleep(0.5)
    tool("wait", str(wait_s))


def install_test(restore):
    """The real install on the bench Wii, and the way back.

    WRITES THE NAND of 192.168.8.213: /title/00010001/4f484243 (OHBC: content
    and TMD) and /ticket/00010001/4f484243.tik by the test install, then the
    same again when the OHBC that was there is put back. LULZ is never
    written: other jobs install their own HBC there, so it is only checked to
    be unchanged. restore is the OHBC WAD of the installed version, a path on
    the PC or sd:/... on the Wii's SD card.

      1. refuse unless this is a queue job on 192.168.8.213 and the tools
         exist; fetch the restore WAD and read its version;
      2. back up the OHBC and LULZ title folders and /ticket/00010001 to the
         job's output, read-only (nandget --unlock); the installed OHBC must
         read the restore WAD's version, older than UP_VERSION, or nothing
         is written;
      3. put the blobs and cases.txt on the SD card, run the app on HBC's own
         IOS (so the real sigcheck lift runs): the refusals first, then the
         good install of UP_VERSION; check its report;
      4. ALWAYS, even after a failure: install the restore WAD again with
         wadinstall on IOS 249, then check OHBC reads its old version, LULZ
         reads what it did before, and HBC answers.
    Returns (checks, ok): the (name, passed, detail) list."""
    wii = os.environ.get("WII_BENCH_IP")
    if wii != BENCH_WII or not os.environ.get("WII_BENCH_JOB_START"):
        sys.exit(f"refusing: --install writes the NAND: run it as a wii-bench queue job on {BENCH_WII} "
                 f"(queue with --wii devwii); WII_BENCH_IP is {wii!r}")
    if not restore:
        sys.exit("refusing: --install needs --restore WAD, the OHBC WAD of the installed version")
    out = pathlib.Path(os.environ.get("WII_BENCH_OUT", "."))
    out.mkdir(parents=True, exist_ok=True)
    nandget = find_dol("tests/apps/nandget/nandget.dol")
    wadinstall = find_dol("tests/apps/wadinstall/wadinstall.dol")
    app = find_dol("tests/apps/wiiupdate_install_app/wiiupdate_install_app.dol")
    if not answers():
        sys.exit("refusing: HBC does not answer on the Wii")
    if restore.startswith("sd:/"):
        restore_sd = restore
        restore_pc = out / "restore" / restore.rsplit("/", 1)[-1]
        restore_pc.parent.mkdir(parents=True, exist_ok=True)
        tool("get", restore_sd, str(restore_pc))
    else:
        restore_pc = pathlib.Path(restore)
        restore_sd = f"sd:/wad/{restore_pc.name}"
    start = restore_wad_version(restore_pc)
    if start >= packed(UP_VERSION):
        sys.exit(f"refusing: the installed version {start} is not older than the test blob's {packed(UP_VERSION)}")
    blobs = out / "blobs"
    subprocess.run([PY, str(root / "tests" / "lib" / "make_update_blobs.py"), str(blobs), "--up", UP_VERSION,
                    "--have", unpacked(start)], check=True)
    (blobs / "cases.txt").write_text(cases_text(), newline="\n")

    checks = []

    def record(name, ok, detail=""):
        checks.append((name, bool(ok), "" if ok else detail))
        print(("PASS: " if ok else "FAIL: ") + name + ("" if ok else "  " + detail), flush=True)

    # 2. the backup; nothing is written to the NAND until all of it is copied
    have = {}
    tool("mkdir", BACKUP_SD, check=False)  # nandget makes only the last folder of its SD path
    for name, nand in {"titles": "/title/00010001", **BACKUPS}.items():
        if name.startswith("lulz") and not have["LULZ"]:
            continue
        sd = f"{BACKUP_SD}/{name}"
        launch(nandget, "--unlock", nand, sd)
        tool("get", "-r", sd, str(out / "backup" / name))
        text = (out / "backup" / name / "result.txt").read_text(errors="replace")
        if name == "titles":
            have = {t: bool(re.search(rf"/{tid}\b", text)) for t, tid in (("OHBC", "4f484243"), ("LULZ", "4c554c5a"))}
            print(f"titles installed: {have}")
            record("OHBC is installed on this Wii", have["OHBC"], "no /title/00010001/4f484243")
            if not have["OHBC"]:
                return checks, False
            continue
        ok = check_backup_report(name, text)
        record(f"backup of {nand} copied", ok, text[-300:])
        if not ok:
            return checks, False
    tmd = out / "backup" / "ohbc_content" / "title.tmd"
    fields = tmd_fields(tmd.read_bytes()) if tmd.exists() else None
    record(f"the backed-up OHBC TMD reads version {start}, as the restore WAD", fields == (OHBC_ID, start),
           str(fields))
    lulz = -1  # LULZ is only read: whatever version it holds must be there at the end
    if have["LULZ"]:
        tmd = out / "backup" / "lulz_content" / "title.tmd"
        fields = tmd_fields(tmd.read_bytes()) if tmd.exists() else None
        record("the backed-up LULZ TMD reads", fields is not None and fields[0] == LULZ_ID, str(fields))
        lulz = fields[1] if fields else -1
        print(f"LULZ holds version {lulz}; it is not written", flush=True)
    if not all(ok for _, ok, _ in checks):
        print("the installed OHBC is not the restore WAD's version: stopping before any write")
        return checks, False

    # 3 + 4. from here on, the restore always runs
    try:
        tool("rm", f"{TESTDIR}/install_result.txt", check=False)
        tool("put", "-r", str(blobs), TESTDIR)
        launch(app, wait_s=600)
        tool("get", f"{TESTDIR}/install_result.txt", str(out / "install_result.txt"))
        text = (out / "install_result.txt").read_text(errors="replace")
        print("-- install_result.txt --\n" + text, flush=True)
        for name, ok, detail in check_install_report(text, lulz, start):
            if not have["LULZ"] and name.startswith("LULZ"):
                continue
            record(name, ok, detail)
    except BaseException as e:  # noqa: BLE001 - the restore below must run after anything
        record("the install run completed", False, repr(e))
    finally:
        print(f"-- restore: OHBC version {start} back into the NAND --", flush=True)
        try:
            tool("wait", "120", check=False)
            if not restore.startswith("sd:/"):
                tool("put", str(restore_pc), restore_sd)
            launch(wadinstall, restore_sd, "249", wait_s=300)
            tool("get", "sd:/wadinstall/result.txt", str(out / "restore-OHBC.txt"))
            rtext = (out / "restore-OHBC.txt").read_text(errors="replace")
            record("restore OHBC: wadinstall reports done", rtext.rstrip().endswith("done"), rtext[-300:])
            # the app with no cases only reads the versions (mode dolphin: no lift check)
            (blobs / "cases.txt").write_text("# no cases: only the versions are read\nmode dolphin\n", newline="\n")
            tool("put", str(blobs / "cases.txt"), f"{TESTDIR}/cases.txt")
            launch(app, wait_s=300)
            tool("get", f"{TESTDIR}/install_result.txt", str(out / "restore_check.txt"))
            rtext = (out / "restore_check.txt").read_text(errors="replace")
            print("-- restore_check.txt --\n" + rtext, flush=True)
            for name, want in (("OHBC", start), ("LULZ", lulz)):
                if not have[name]:
                    continue
                m = re.search(rf"^INFO {name} version at start (-?\d+)", rtext, re.M)
                record(f"after the restore {name} reads {want}", m and int(m[1]) == want, str(m and m[0]))
            tool("wait", "120", check=False)
            record("HBC answers after the restore", answers())
        except BaseException as e:  # noqa: BLE001
            record("the restore completed", False, repr(e))
            print("THE RESTORE DID NOT FINISH: the Wii may hold the test version of OHBC. Put "
                  f"{restore_sd} back with tests/apps/wadinstall on IOS 249; "
                  f"the backup is in {out / 'backup'}.", flush=True)
    return checks, all(ok for _, ok, _ in checks)


def on_wii():
    wii = os.environ.get("WII_BENCH_IP")
    if wii != BENCH_WII or not os.environ.get("WII_BENCH_JOB_START"):
        sys.exit(f"refusing: run this as a wii-bench queue job on {BENCH_WII} (WII_BENCH_IP is {wii!r})")
    out = pathlib.Path(os.environ.get("WII_BENCH_OUT", "."))
    tool("send", "--no-wait", str(APP), check=False)
    deadline = time.monotonic() + 30
    while answers() and time.monotonic() < deadline:
        time.sleep(0.5)
    tool("wait", "300")
    path = out / "result.txt"
    tool("get", RESULT, str(path))
    return path.read_text(errors="replace")


def in_dolphin():
    sys.path.insert(0, str(root / "tests" / "lib"))
    import testenv  # noqa: F401
    import dolphin_smoke

    run = dolphin_smoke.Dolphin(APP, sd=True, net=False)
    result = run.profile / "Load" / "WiiSDSync" / "wiiupdate_test" / "result.txt"
    time.sleep(60)
    # A normal close, so Dolphin copies its SD card back to the folder.
    subprocess.run(["taskkill", "/PID", str(run.proc.pid)], capture_output=True)
    try:
        run.proc.wait(timeout=20)
    except subprocess.TimeoutExpired:
        run.stop()
    text = result.read_text(errors="replace") if result.exists() else ""
    for line in run.faults():
        print("fault: " + line[:160])
    run.close()
    return text


def main():
    if "--install" in sys.argv:
        restore = sys.argv[sys.argv.index("--restore") + 1] if "--restore" in sys.argv[:-1] else None
        checks, ok = install_test(restore)
        print("-- summary --")
        for name, passed, _ in checks:
            print(("PASS: " if passed else "FAIL: ") + name)
        print("PASS" if ok else "FAIL")
        return 0 if ok else 1
    if not APP.exists():
        sys.exit(f"{APP} is missing: make -C tests/apps/wiiupdate_app")
    text = in_dolphin() if "--dolphin" in sys.argv else on_wii()
    print("-- result.txt --\n" + (text or "(none)"), flush=True)
    ok = bool(text) and check_report(text)
    print("PASS" if ok else "FAIL")
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())
