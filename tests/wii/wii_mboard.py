#!/usr/bin/env python3
"""The Message Board library (sdk/mboard) on the bench Wii, as queue jobs.

  backup   copy the Wii Menu's data folder (cdb.vff), /shared2/wc24 and its
           mbox to the job's run folder, through tests/apps/nandget (read-only;
           --unlock lifts IOS's NAND permission check for the copy only)
  post     the receive box and cdb.vff before; tests/apps/mboard_app posts
           "Played Final Fantasy VII for 42 minutes." and logs 42 minutes of
           "Final Fantasy VII" to today's play history; the same files after.
           Checks the new message byte for byte and that every message and
           cdb.vff file already there is unchanged.
  play     only the play log (nothing posted): it succeeds, and MEM2_PROT is
           what it was before (the NAND patch must put it back).
  full     the full message (mboard_post_msg): the Wii's first Mii from its
           Mii database as the icon, a JPEG and board data (a chjump.bin that
           opens HBC) from the SD card, and a Reply button. Checks the new
           message carries the database's Mii byte for byte, the photo and
           the board data, and that nothing else changed. Reads
           /shared2/menu/FaceLib (the Mii database) too, read-only.
  send WII the full message (as `full`, with a Reply button) to another Wii:
           WII is a name in Documents/wii-backups/wii-numbers.txt (e.g.
           LRWii), read there so the number stays out of the repository and
           the queue. Checks the new message in the send box byte for byte
           (the SMTP envelope, the other Wii in To:), then watches the send
           box for up to --minutes (default 10) for KD to upload it: KD
           deletes a message from the box once it has posted it.
  friends  the address book (mboard_friends), Wii numbers shown as their last
           four digits; with --set SLOT NICK it also gives that contact the
           nickname NICK ("-" keeps it) and this Wii's first Mii
           (mboard_friend_set), and checks nwc24fl.bin changed only there.
  id       read-only: this Wii's whole Wii number and mail address (from
           nwc24msg.cfg). Written to the job's run folder as wii_id.txt, not
           to the repository: it is the console's address.
  board    for a person at the Wii: waits (up to --minutes) while they open
           the Wii Menu, look at the Message Board and start HBC again, with
           a picture from the capture card every 15 s; then checks that the
           Wii Menu filed the message in cdb.vff and kept every file it had.
           Run after `post` (or `full`, with --full); give it that job's run
           folder. With --full it also checks the board record: the Mii, the
           photo and the board data. With --already the person has done
           that before the job: it only reads the board and checks.
  measure  the cost of a ~140 KiB letter (mboard_post_msg with a Mii, a
           photo padded to size and board data; posted twice in one run) and
           of a play-history line: time and IOS calls (mboard_app's "ipc"
           lines, each KD time open and the NAND permission patch, in
           measure.txt). The receive box is backed up first and put back
           after (as `restore`).
  wiiid    read-only: the wireless MAC, the console ID in cdb.vff's messages
           and cdbwiiid.dat when there is one, checked against the Wii
           Menu's rule (SHA-1 of the MAC and "uyy"); they stay in the run
           folder (wiiid_pair.txt) for tests/host/test_mboard.py.
  restore  put a `backup` back: BACKUP_DIR's mbox/wc24recv.{ctl,mbx} and
           menu/cdb.vff go to the SD card, tests/apps/nandput writes them over the
           NAND files (same sizes only, read back and compared), and a new
           snapshot is compared with the backup.

usage: tests/wii/wii_mboard.py backup | id | wiiid | measure | friends [--set SLOT NICK] | post | full | send WII [--board ARC] [--body TEXT] [--no-photo] [--minutes N] | board POST_RUN_DIR [--minutes N] [--full] [--already] | restore BACKUP_DIR
queue: wiibench.py add --name mboard-STEP --cwd REPO --timeout 2400 -- python tests/wii/wii_mboard.py STEP
"""

import base64
import os
import pathlib
import re
import shutil
import struct
import subprocess
import sys
import time

root = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(root / "tests" / "lib"))
import testenv  # noqa: E402,F401  tools/ and every test layer on sys.path
import vffread  # noqa: E402
import wii_checks  # noqa: E402
import dolphin_mboard  # noqa: E402  (test_photo, chjump_arc)

PROTECTED = ("192.168.8.200", "192.168.8.243")  # real data: never written by this script
PY = sys.executable
HBC = str(root / "tools" / "hbc.py")
NANDGET = root / "tests" / "apps" / "nandget" / "nandget.dol"
APP = root / "tests" / "apps" / "mboard_app" / "mboard_app.dol"
def _wiicap():
    """The capture card's wiicap.py ($WIICAP or ~/.wii-tools.env), or None."""
    import wii_paths
    try:
        return str(wii_paths.wiicap())
    except wii_paths.NotFound:
        return None


CAPTURE = _wiicap()
SD_BAK = "sd:/mbbak_"  # + the folder name
WC24 = ("/shared2/wc24", "wc24", False)
MBOX = ("/shared2/wc24/mbox", "mbox", False)
MENU = ("/title/00000001/00000002/data", "menu", True)
FACELIB = ("/shared2/menu/FaceLib", "facelib", False)
FULL_BODY = "Played Final Fantasy IX\nfor 23 minutes, as your Mii."
TITLE = "WiiStation"
BODY = "Played Final Fantasy VII\nfor 42 minutes."
GAME, GAME_ID, GAME_SECONDS = "Final Fantasy VII", "WSFF7", 42 * 60


def bench_wii():
    wii = os.environ.get("WII_BENCH_IP")
    if not wii or not os.environ.get("WII_BENCH_JOB_START"):
        sys.exit("run this as a wii-bench queue job (it writes the Wii's NAND or SD card)")
    wii_checks.refuse_production(wii)  # by the queue's Wii name too, not only the address
    if wii.strip() in PROTECTED:
        sys.exit(f"refusing {wii}: a production Wii")
    return wii


def tool(*args, check=True):
    print("$ hbc.py " + " ".join(args), flush=True)
    return subprocess.run([PY, HBC, *args], check=check)


def answers():
    """HBC (or anything) answers HBCV on 4299 within a few seconds."""
    return subprocess.run([PY, HBC, "--timeout", "3", "version"], capture_output=True).returncode == 0


def still(out, label):
    """A picture of the TV, through the capture card (only meaningful while
    this job holds the Wii). Skipped on a workstation without the card."""
    if not CAPTURE:
        return
    subprocess.run([PY, CAPTURE, "still", "--preset", "wii", "--out", str(out / f"{label}.png")],
                   capture_output=True)


def launch(dol, *args, start_s=30, wait_s=300):
    """Send a DOL, see HBC go away while it runs, then wait for HBC to come
    back. Needs no net log: the app's own report goes to the SD card."""
    t0 = time.monotonic()
    # An app that is done within 10 s has HBC back before `send` can tell
    # it launched, and `send` then waited 60 s (docs/history/1.10.md, 1.10.9):
    # --no-wait returns at once, and the app's own report says what happened.
    tool("send", "--no-wait", str(dol), *args, check=False)
    deadline = time.monotonic() + start_s
    while answers() and time.monotonic() < deadline:
        time.sleep(0.5)
    print(f"[{time.monotonic() - t0:.1f} s] " + ("the app is running" if time.monotonic() < deadline
          else "HBC answered throughout: the app was quick, or did not start"), flush=True)
    tool("wait", str(wait_s))
    print(f"[{time.monotonic() - t0:.1f} s] HBC back", flush=True)


def snapshot(dest, folders):
    """Copy NAND folders to dest/<name>; True when every copy finished."""
    for nand, sub, unlock in folders:
        launch(NANDGET, *(["--unlock"] if unlock else []), nand, SD_BAK + sub)
    ok = True
    for _, sub, _ in folders:
        shutil.rmtree(dest / sub, ignore_errors=True)
        tool("get", "-r", SD_BAK + sub, str(dest / sub))
        report = (dest / sub / "result.txt").read_text(errors="replace")
        print(f"-- {sub}/result.txt --\n{report}", flush=True)
        ok &= report.rstrip().endswith("done") and " of " in report and "MISMATCH" not in report
    return ok


def backup(out):
    ok = snapshot(out / "mboard_bak", [WC24, MBOX, MENU])
    vff = out / "mboard_bak" / "menu" / "cdb.vff"
    if not vff.exists() or vff.stat().st_size != 0x1400000 or vff.read_bytes()[:4] != b"VFF ":
        print("cdb.vff missing or not a 20 MiB VFF", flush=True)
        ok = False
    return ok


def box(folder):
    ctl = (folder / "wc24recv.ctl").read_bytes()
    return vffread.box_header(ctl), vffread.Vff((folder / "wc24recv.mbx").read_bytes()), ctl


def check(ok, cond, what):
    print(("ok    " if cond else "FAIL  ") + what, flush=True)
    return ok and bool(cond)


def mem2_prot_kept(result):
    """mboard_app's "MEM2_PROT a -> b" line: the play log puts it back."""
    found = re.search(r"MEM2_PROT (\w+) -> (\w+)", result.read_text(errors="replace"))
    return bool(found) and found.group(1) == found.group(2)


def play(out):
    """The play log alone, nothing posted: it succeeds and puts MEM2_PROT back."""
    launch(APP, "play", GAME, GAME_ID, str(GAME_SECONDS))
    tool("get", "sd:/mboard_test/result.txt", str(out / "play_result.txt"))
    text = (out / "play_result.txt").read_text(errors="replace")
    print("-- play_result.txt --\n" + text, flush=True)
    ok = check(True, "mboard_log_play: " in text and "mboard_log_play: -" not in text,
               "mboard_log_play succeeded")
    return check(ok, mem2_prot_kept(out / "play_result.txt"), "MEM2_PROT put back after the play log")


def post(out):
    before, after = out / "before", out / "after"
    ok = snapshot(before, [MBOX, MENU])
    still(out, "0-before")
    launch(APP, "post", TITLE, BODY.replace("\n", "\\n"))
    still(out, "1-after-post")
    tool("get", "sd:/mboard_test/result.txt", str(out / "post_result.txt"))
    launch(APP, "play", GAME, GAME_ID, str(GAME_SECONDS))
    tool("get", "sd:/mboard_test/result.txt", str(out / "play_result.txt"))
    ok &= snapshot(after, [MBOX, MENU])
    for name in ("post_result.txt", "play_result.txt"):
        print(f"-- {name} --\n" + (out / name).read_text(errors="replace"), flush=True)
    ok = check(ok, "mboard_post: 0 (done)" in (out / "post_result.txt").read_text(errors="replace"),
               "mboard_post returned MBOARD_OK")
    ok = check(ok, "mboard_log_play: " in (out / "play_result.txt").read_text(errors="replace") and
               "mboard_log_play: -" not in (out / "play_result.txt").read_text(errors="replace"),
               "mboard_log_play succeeded")
    ok = check(ok, mem2_prot_kept(out / "play_result.txt"), "MEM2_PROT put back after the play log")

    h0, v0, ctl0 = box(before / "mbox")
    h1, v1, ctl1 = box(after / "mbox")
    f0, f1 = v0.files(), v1.files()
    new = {k: v for k, v in f1.items() if k not in f0}
    ok = check(ok, h1["num"] == h0["num"] + 1, f"receive box: {h0['num']} -> {h1['num']} messages")
    ok = check(ok, len(new) == 1, f"one new message file: {list(new)}")
    text = BODY.encode("utf-16-be")
    ok = check(ok, all(text in v for v in new.values()), "it holds the text, as UTF-16")
    ok = check(ok, all(len(v) % 32 == 0 for v in new.values()), "the file is padded to 32 bytes")
    ok = check(ok, all(f1.get(k) == v for k, v in f0.items()), "every message already there is unchanged")
    ok = check(ok, v1.fats_match(), "the two FATs match")
    entries_before = {struct.unpack_from(">I", ctl0, o)[0]: ctl0[o:o + 0x80] for o in range(0x80, 0x8000, 0x80)}
    ok = check(ok, all(ctl1[o:o + 0x80] == entries_before.get(struct.unpack_from(">I", ctl1, o)[0], b"")
                       for o in range(0x80, 0x8000, 0x80)
                       if struct.unpack_from(">I", ctl1, o)[0] in h0["ids"]),
               "every control entry already there is unchanged")
    ok = check(ok, h1["free_space"] == (v1.free() - 1) * 512, "free space recorded as the VF library counts it")

    c0 = vffread.Vff((before / "menu" / "cdb.vff").read_bytes()).files()
    c1 = vffread.Vff((after / "menu" / "cdb.vff").read_bytes()).files()
    ok = check(ok, all(k in c1 for k in c0), f"cdb.vff kept all {len(c0)} files")
    changed = [k for k, v in c0.items() if c1.get(k) != v]
    ok = check(ok, all("/HAEA_#1/log/" in k or k == "/cdb.conf" for k in changed),
               f"only play history (and cdb.conf) changed: {changed}")
    ok = check(ok, any(GAME.encode("utf-16-be") in v for v in c1.values()),
               f'today\'s play history lists "{GAME}"')
    return ok


def first_mii(rfl_db):
    """The first slot of RFL_DB.dat with a creation ID, as mboard_mii() picks."""
    if rfl_db[:4] != b"RNOD":
        return None, None
    for slot in range(100):
        mii = rfl_db[4 + 74 * slot:4 + 74 * (slot + 1)]
        if any(mii[0x18:0x20]):
            return slot, mii
    return None, None


def full(out):
    before, after = out / "before", out / "after"
    ok = snapshot(before, [MBOX, MENU, FACELIB])
    rfl = before / "facelib" / "RFL_DB.dat"
    slot, mii = first_mii(rfl.read_bytes()) if rfl.exists() else (None, None)
    ok = check(ok, mii is not None, f"the Wii's Mii database has a Mii: slot {slot}")
    if mii:
        print(f"  its name: {mii[2:22].decode('utf-16-be').rstrip(chr(0))!r}, creator "
              f"{mii[0x36:0x4a].decode('utf-16-be').rstrip(chr(0))!r}", flush=True)
    photo = dolphin_mboard.test_photo()
    arc = dolphin_mboard.chjump_arc(0x00010001, 0x4F484243)   # opens HBC (OHBC)
    for name, data in (("photo.jpg", photo), ("board.arc", arc)):
        (out / name).write_bytes(data)
        tool("put", str(out / name), f"sd:/mboard_test/{name}")
    tool("rm", "sd:/mboard_test/face.bin", check=False)        # take the Mii from the database
    still(out, "0-before")
    launch(APP, "full", TITLE, FULL_BODY.replace("\n", "\\n"))
    still(out, "1-after-post")
    tool("get", "sd:/mboard_test/result.txt", str(out / "full_result.txt"))
    report = (out / "full_result.txt").read_text(errors="replace")
    print(f"-- full_result.txt --\n{report}", flush=True)
    ok = check(ok, "mboard_post_msg: 0 (done)" in report, "mboard_post_msg returned MBOARD_OK")
    ok = check(ok, "a Mii from the Wii's database" in report, "the app took the Mii from the database")
    ok &= snapshot(after, [MBOX, MENU])

    h0, v0, ctl0 = box(before / "mbox")
    h1, v1, ctl1 = box(after / "mbox")
    f0, f1 = v0.files(), v1.files()
    new = {k: v for k, v in f1.items() if k not in f0}
    ok = check(ok, h1["num"] == h0["num"] + 1 and len(new) == 1, f"one new message: {list(new)}")
    msg = next(iter(new.values()), b"")
    ok = check(ok, FULL_BODY.encode("utf-16-be") in msg, "it holds the text, as UTF-16")
    face = b""
    if b"X-WiiFace:" in msg:
        i = msg.index(b"X-WiiFace:") + len(b"X-WiiFace:")
        lines = [msg[i:msg.index(b"\r\n", i)]]
        j = msg.index(b"\r\n", i) + 2
        while msg[j:j + 1] == b" ":
            lines.append(msg[j:msg.index(b"\r\n", j)])
            j = msg.index(b"\r\n", j) + 2
        face = base64.b64decode(b"".join(l.strip() for l in lines))
    ok = check(ok, mii is not None and face == mii, "X-WiiFace is the database's Mii, byte for byte")
    for what, data in ((b"image/jpeg", photo), (b"application/x-wii-msgboard", arc)):
        ok = check(ok, what in msg and base64.b64encode(data[:57]) in msg, f"it carries the {what.decode()} part")
    ok = check(ok, b"X-Wii-MB-NoReply" not in msg, "a Reply button")
    ok = check(ok, all(len(v) % 32 == 0 for v in new.values()), "the file is padded to 32 bytes")
    ok = check(ok, all(f1.get(k) == v for k, v in f0.items()), "every message already there is unchanged")
    ok = check(ok, v1.fats_match(), "the two FATs match")
    entries_before = {struct.unpack_from(">I", ctl0, o)[0]: ctl0[o:o + 0x80] for o in range(0x80, 0x8000, 0x80)}
    ok = check(ok, all(ctl1[o:o + 0x80] == entries_before.get(struct.unpack_from(">I", ctl1, o)[0], b"")
                       for o in range(0x80, 0x8000, 0x80)
                       if struct.unpack_from(">I", ctl1, o)[0] in h0["ids"]),
               "every control entry already there is unchanged")
    ok = check(ok, h1["free_space"] == (v1.free() - 1) * 512, "free space recorded as the VF library counts it")
    c0 = vffread.Vff((before / "menu" / "cdb.vff").read_bytes()).files()
    c1 = vffread.Vff((after / "menu" / "cdb.vff").read_bytes()).files()
    ok = check(ok, all(k in c1 for k in c0), f"cdb.vff kept all {len(c0)} files")
    # HBC logs the app it ran to today's play history (1.8.9 on); the
    # message itself is filed only when the Wii Menu next starts.
    changed = [k for k, v in c0.items() if c1.get(k) != v] + [k for k in c1 if k not in c0]
    ok = check(ok, all("/HAEA_#1/log/" in k or k == "/cdb.conf" for k in changed),
               f"only play history (and cdb.conf) changed: {changed}")
    return ok


NUMBERS = pathlib.Path(os.path.expanduser("~")) / "Documents" / "wii-backups" / "wii-numbers.txt"
SEND_BODY = "Hello from the bench Wii.\nSent by sdk/mboard over WiiLink."


def wii_number(name):
    """The 16-digit number a line "NAME ... wii number: N" gives."""
    for line in NUMBERS.read_text().splitlines():
        words = line.split()
        if words and words[0] == name and "wii number:" in line:
            # 16 digits, however grouped ("1234 5678 ...", "1234:5678:...").
            digits = "".join(ch for ch in line.split("wii number:")[1] if ch.isdigit())[:16]
            if len(digits) == 16:
                return int(digits)
    sys.exit(f"no Wii called {name} in {NUMBERS}")


def send_box(folder):
    """The send box's control header and its FAT12 volume's files."""
    import test_mboard
    ctl = (folder / "wc24send.ctl").read_bytes()
    fat = test_mboard.Fat12((folder / "wc24send.mbx").read_bytes())
    mb = next((e for e in fat.entries(0) if e["short"] == b"MB         "), None)
    files = {e["long"]: fat.read(e) for e in fat.entries(mb["cluster"]) if e["attr"] == 0x20} if mb else {}
    return struct.unpack_from(">I", ctl, 8)[0], files, fat


def send(out, name, minutes, board_file=None, body=None, photo_too=True):
    """board_file: a board-data archive (tools/msgboard/stationery.py) in
    place of the HBC button; body: the text; photo_too: attach the photo."""
    to = wii_number(name)
    body = body or SEND_BODY
    own = None
    before, after = out / "before", out / "after"
    ok = snapshot(before, [MBOX, WC24, FACELIB])
    cfg = (before / "wc24" / "nwc24msg.cfg").read_bytes()
    own = struct.unpack_from(">Q", cfg, 8)[0]
    domain = cfg[0x18:0x58].split(b"\0")[0].decode()
    ok = check(ok, to != own, f"sending to {name}, not to this Wii itself")
    rfl = before / "facelib" / "RFL_DB.dat"
    _, mii = first_mii(rfl.read_bytes()) if rfl.exists() else (None, None)
    photo = dolphin_mboard.test_photo()
    arc = (pathlib.Path(board_file).read_bytes() if board_file else
           dolphin_mboard.chjump_arc(0x00010001, 0x4F484243))
    parts = [("board.arc", arc)] + ([("photo.jpg", photo)] if photo_too else [])
    for fname, data in parts:
        (out / fname).write_bytes(data)
        tool("put", str(out / fname), f"sd:/mboard_test/{fname}")
    if not photo_too:
        tool("rm", "sd:/mboard_test/photo.jpg", check=False)
    tool("rm", "sd:/mboard_test/face.bin", check=False)
    launch(APP, "send", str(to), TITLE, body.replace("\n", "\\n"))
    tool("get", "sd:/mboard_test/result.txt", str(out / "send_result.txt"))
    report = (out / "send_result.txt").read_text(errors="replace")
    print("-- send_result.txt --\n" + report.replace(str(to), f"<{name}>"), flush=True)
    ok = check(ok, "mboard_send_msg: 0 " in report or "mboard_send_msg: 3 " in report,
               "mboard_send_msg put it in the send box")
    n0, f0, _ = send_box(before / "mbox")
    ok &= snapshot(after, [MBOX])
    n1, f1, fat = send_box(after / "mbox")
    new = {k: v for k, v in f1.items() if k not in f0}
    print(f"send box: {n0} -> {n1} messages; new files {list(new)}", flush=True)
    if new:
        msg = next(iter(new.values()))
        env = f"MAIL FROM: w{own:016d}{domain}\r\nRCPT TO: w{to:016d}{domain}\r\nDATA\r\n".encode()
        ok = check(ok, msg.startswith(env), "the SMTP envelope: this Wii to the other")
        ok = check(ok, f"\r\nTo: w{to:016d}{domain}\r\n".encode() in msg, "To: the other Wii")
        ok = check(ok, b"Content-Transfer-Encoding: base64" in msg and
                   base64.b64encode(body.encode("utf-16-be")[:57]) in msg,
                   "the text, as UTF-16 in base64 (a mail server keeps it intact)")
        ok = check(ok, mii is None or base64.b64encode(mii[:42]) in msg, "the Mii as its icon")
        ok = check(ok, b"application/x-wii-msgboard" in msg and (b"image/jpeg" in msg) == photo_too,
                   "the board data" + (" and the photo" if photo_too else ", no photo"))
    else:
        # KD may have uploaded it already, between the post and the snapshot.
        print("no new message in the send box: KD may have uploaded it already", flush=True)
    ok = check(ok, all(f1.get(k) == v for k, v in f0.items() if k in f1), "nothing else in the send box changed")
    # KD removes a message from the send box once it has posted it.
    deadline = time.monotonic() + minutes * 60
    gone = not new
    while not gone and time.monotonic() < deadline:
        time.sleep(60)
        snapshot(out / "later", [MBOX])
        n2, f2, _ = send_box(out / "later" / "mbox")
        gone = not any(k in f2 for k in new)
        print(f"[{(minutes * 60 - (deadline - time.monotonic())) / 60:.0f} min] send box: {n2} messages"
              + ("; ours is gone: KD uploaded it" if gone else ""), flush=True)
    ok = check(ok, gone, "KD took the message from the send box (uploaded)")
    return ok


def masked(text):
    """Wii numbers in a report as their last four digits."""
    import re
    return re.sub(r"\b\d{12}(\d{4})\b", r"............\1", text)


def friends(out, set_slot=None, nick=None):
    ok = snapshot(out / "before", [WC24, FACELIB])
    if set_slot is None:
        launch(APP, "friends")
    else:
        launch(APP, "friend-set", str(set_slot), nick or "-")
    tool("get", "sd:/mboard_test/result.txt", str(out / "friends_result.txt"))
    report = (out / "friends_result.txt").read_text(errors="replace")
    print("-- friends_result.txt --\n" + masked(report), flush=True)
    ok = check(ok, "friends: " in report and "friends: -" not in report, "read the address book")
    if set_slot is None:
        return ok
    ok = check(ok, "mboard_friend_set: " + str(set_slot) + " " in report, "mboard_friend_set changed it")
    ok &= snapshot(out / "after", [WC24])
    a = (out / "before" / "wc24" / "nwc24fl.bin").read_bytes()
    b = (out / "after" / "wc24" / "nwc24fl.bin").read_bytes()
    e = 0x360 + 0x140 * set_slot
    changed = [i for i in range(len(a)) if a[i] != b[i]]
    ok = check(ok, all(e + 8 <= i < e + 0x28 for i in changed),
               f"only the slot's nickname and Mii changed ({len(changed)} bytes)")
    rfl = out / "before" / "facelib" / "RFL_DB.dat"
    _, mii = first_mii(rfl.read_bytes()) if rfl.exists() else (None, None)
    ok = check(ok, mii is not None and b[e + 0x20:e + 0x28] == mii[0x18:0x20],
               "its Mii is this Wii's first Mii (by creation ID)")
    return ok


def wii_id(out):
    launch(APP, "id")
    tool("get", "sd:/mboard_test/result.txt", str(out / "wii_id.txt"))
    report = (out / "wii_id.txt").read_text(errors="replace")
    print(f"-- wii_id.txt --\n{report}", flush=True)
    return check(True, "wii number: " in report, "read the Wii number")


def board(out, post_dir, minutes, full_msg=False, already=False):
    """The person at the Wii does the Wii Menu part; this job only waits,
    takes pictures, and reads the result once HBC is back."""
    if already:
        return board_check(out, post_dir, full_msg)
    print(f"Waiting up to {minutes} min: go to the Wii Menu, open the Message Board, then start HBC.",
          flush=True)
    deadline = time.monotonic() + minutes * 60
    gone = False
    n = 0
    while time.monotonic() < deadline:
        up = answers()
        gone = gone or not up
        if gone and up:
            break
        still(out, f"board-{n:03d}")
        n += 1
        time.sleep(15)
    if not (gone and answers()):
        print("HBC did not leave and come back in time", flush=True)
        return False
    time.sleep(10)
    return board_check(out, post_dir, full_msg)


def board_check(out, post_dir, full_msg):
    ok = snapshot(out / "after_board", [MBOX, MENU])
    c0 = vffread.Vff((post_dir / "after" / "menu" / "cdb.vff").read_bytes()).files()
    c1 = vffread.Vff((out / "after_board" / "menu" / "cdb.vff").read_bytes()).files()
    body = FULL_BODY if full_msg else BODY
    filed = {k: v for k, v in c1.items() if k not in c0 and body.split("\n")[0].encode("utf-16-be") in v}
    ok = check(ok, filed, f"the Wii Menu filed the message: {list(filed)}")
    if full_msg:
        # The board record after CDB's 0x400-byte header (docs/mboard/storage.md).
        rfl = post_dir / "before" / "facelib" / "RFL_DB.dat"
        _, mii = first_mii(rfl.read_bytes()) if rfl.exists() else (None, None)
        for k, v in filed.items():
            rec = v[0x400:]
            face_at = struct.unpack_from(">I", rec, 0x124)[0]
            atts = [struct.unpack_from(">III", rec, 0x128 + 12 * j) for j in range(2)]
            print(f"  {k}: magic {rec[:4]!r}, face at 0x{face_at:x}, attachments "
                  f"(type, offset, size) {atts}, no-reply {struct.unpack_from('>H', rec, 0x11A)[0]}", flush=True)
            ok = check(ok, rec[:4] == b"RI_5" and k.split("/")[-2] == "odh", "an odh board record")
            ok = check(ok, mii is not None and face_at and rec[face_at:face_at + 74] == mii,
                       "the record holds the Mii")
            ok = check(ok, any(a[0] == 1 and a[2] for a in atts), "the record holds the photo")
            ok = check(ok, dolphin_mboard.chjump_arc(0x00010001, 0x4F484243) in rec,
                       "the record holds the board data")
            ok = check(ok, struct.unpack_from(">H", rec, 0x11A)[0] == 0, "Reply available")
    ok = check(ok, all(k in c1 for k in c0), f"cdb.vff kept all {len(c0)} files it had")
    h, v, _ = box(out / "after_board" / "mbox")
    print(f"receive box now: {h['num']} messages, ids {h['ids']}; new cdb.vff files: "
          f"{[k for k in c1 if k not in c0]}", flush=True)
    return ok


MEASURE_ATTACH = 140 * 1024     # the photo and the board data together, bytes
MEASURE_GAME, MEASURE_ID, MEASURE_SECONDS = "mboard measure", "MBMEAS", 60


def ipc_lines(text):
    """mboard_app's "ipc CALL: ..." and "CALL: R (...) in N ms" lines, its
    KD time opens and the NAND permission patch's time."""
    return [l for l in text.splitlines() if l.startswith(("ipc ", "KD time: open", "fs_permissions: "))
            or re.search(r": -?\d+ \(.*\) in \d+ ms", l)]


def measure(out):
    """Issue #43: how long a ~140 KiB letter and a play-history line take on
    the Wii, and how many IOS calls they make. The letter goes to this Wii's
    receive box, which is put back from the backup taken first (the library
    has no delete); the play-history line stays, as HBC's own lines do."""
    ok = snapshot(out / "mboard_bak", [MBOX])
    arc = dolphin_mboard.chjump_arc(0x00010001, 0x4F484243)   # opens HBC (OHBC)
    photo = dolphin_mboard.test_photo()
    # Zeros after the JPEG's end: the size of a big photo, read as the same picture.
    photo += bytes(MEASURE_ATTACH - len(arc) - len(photo))
    for name, data in (("photo.jpg", photo), ("board.arc", arc)):
        (out / name).write_bytes(data)
        tool("put", str(out / name), f"sd:/mboard_test/{name}")
    tool("rm", "sd:/mboard_test/face.bin", check=False)        # the Mii from the database
    # Twice in one run: the second shows whether KD's slow first open (#54) repeats.
    launch(APP, "full2", TITLE, "A 140 KiB letter, timed.\\nThe receive box is put back after.")
    tool("get", "sd:/mboard_test/result.txt", str(out / "full_result.txt"))
    launch(APP, "play", MEASURE_GAME, MEASURE_ID, str(MEASURE_SECONDS))
    tool("get", "sd:/mboard_test/result.txt", str(out / "play_result.txt"))
    tool("rm", "sd:/mboard_test/photo.jpg", check=False)
    full_text = (out / "full_result.txt").read_text(errors="replace")
    play_text = (out / "play_result.txt").read_text(errors="replace")
    lines = ipc_lines(full_text) + ipc_lines(play_text)
    (out / "measure.txt").write_text(f"photo {len(photo)} bytes, board data {len(arc)} bytes\n" +
                                     "\n".join(lines) + "\n")
    print("-- measure.txt --\n" + (out / "measure.txt").read_text(), flush=True)
    ok = check(ok, "mboard_post_msg: 0 (done)" in full_text, "mboard_post_msg returned MBOARD_OK")
    ok = check(ok, "mboard_log_play: " in play_text and "mboard_log_play: -" not in play_text,
               "mboard_log_play succeeded")
    ok = check(ok, mem2_prot_kept(out / "play_result.txt"), "MEM2_PROT put back after the play log")
    return restore(out, out / "mboard_bak", ("mbox",)) and ok


def wiiid(out):
    """Issue #41, read-only: this Wii's wireless MAC, the console ID its
    cdb.vff messages carry (the CDBFILE header's 8 bytes at +8) and
    cdbwiiid.dat when there is one, checked against the Wii Menu's rule
    (CDBInitHashedMacAddr: SHA-1 of the MAC and "uyy"; the file is that
    digest and 20 zero bytes). They stay in the job's run folder, never
    printed: they identify the console. tests/host/test_mboard.py checks
    the pair when MBOARD_WIIID_PAIR names that folder's wiiid_pair.txt."""
    import hashlib
    import json
    nocopy = (MENU[0] + "/nocopy", "nocopy", True)
    ok = snapshot(out / "wiiid", [nocopy, MENU])
    hw = subprocess.run([PY, HBC, "hw", "--json", "Network"], capture_output=True, text=True)
    mac = None
    try:
        mac = bytes.fromhex(json.loads(hw.stdout)["Network"]["MAC"].replace(":", ""))
    except (ValueError, KeyError, TypeError):
        print(f"hbc.py hw: {hw.returncode} {hw.stderr.strip()}", flush=True)
    ok = check(ok, mac is not None and len(mac) == 6, "the wireless MAC (hbc.py hw)")
    vff = out / "wiiid" / "menu" / "cdb.vff"
    img = vff.read_bytes() if vff.exists() else b""
    ids = {}
    for off in range(0x29020, len(img) - 16, 0x200):   # every cluster that starts a message
        if img[off:off + 8] == b"CDBFILE\x02":
            ids[img[off + 8:off + 16]] = ids.get(img[off + 8:off + 16], 0) + 1
    print(f"cdb.vff: {sum(ids.values())} message(s), {len(ids)} console ID(s)", flush=True)
    ok = check(ok, len(ids) == 1, "cdb.vff's messages carry one console ID")
    if not ok:
        return False
    digest = hashlib.sha1(mac + b"uyy").digest()
    (wiiid_hex,) = (i.hex() for i in ids)
    pair = f"mac {mac.hex()}\nwiiid {wiiid_hex}\n"
    dat = out / "wiiid" / "nocopy" / "cdbwiiid.dat"
    if dat.exists():
        pair += f"cdbwiiid {dat.read_bytes().hex()}\n"
        ok = check(ok, dat.read_bytes() == digest + bytes(20),
                   "cdbwiiid.dat is SHA-1(MAC + \"uyy\") and 20 zero bytes")
    else:
        print("no cdbwiiid.dat (the Wii Menu writes it at its next start)", flush=True)
    (out / "wiiid_pair.txt").write_text(pair)
    return check(ok, bytes.fromhex(wiiid_hex) == digest[:8],
                 "cdb.vff's console ID is the first 8 bytes of SHA-1(MAC + \"uyy\")")


def restore(out, backup_dir, subs=("mbox", "menu")):
    files = {k: v for k, v in {"mbox": ["wc24recv.ctl", "wc24recv.mbx"], "menu": ["cdb.vff"]}.items()
             if k in subs}
    for sub, names in files.items():
        for name in names:
            if not (backup_dir / sub / name).exists():
                print(f"{backup_dir / sub / name} missing: nothing restored", flush=True)
                return False
    for sub, names in files.items():
        for name in names:
            tool("put", str(backup_dir / sub / name), f"sd:/mbrestore_{sub}/{name}")
    nandput = root / "tests" / "apps" / "nandput" / "nandput.dol"
    if "mbox" in files:
        launch(nandput, "sd:/mbrestore_mbox", MBOX[0], *files["mbox"])
    if "menu" in files:
        launch(nandput, "--unlock", "sd:/mbrestore_menu", MENU[0], *files["menu"])
    ok = True
    for sub in files:
        tool("get", f"sd:/mbrestore_{sub}/put_result.txt", str(out / f"put_{sub}.txt"))
        report = (out / f"put_{sub}.txt").read_text(errors="replace")
        print(report, flush=True)
        ok = check(ok, report.rstrip().endswith("done") and "DIFFER" not in report and
                   report.count("restored, verified") == len(files[sub]), f"nandput {sub}")
    ok &= snapshot(out / "after_restore", [f for f in (MBOX, MENU) if f[1] in files])
    for sub, names in files.items():
        for name in names:
            ok = check(ok, (out / "after_restore" / sub / name).read_bytes() ==
                       (backup_dir / sub / name).read_bytes(), f"{name} matches the backup")
    return ok


def main():
    step = sys.argv[1] if len(sys.argv) > 1 else ""
    bench_wii()
    out = pathlib.Path(os.environ.get("WII_BENCH_OUT", "."))
    if step == "backup":
        ok = backup(out)
    elif step == "post":
        ok = post(out)
    elif step == "play":
        ok = play(out)
    elif step == "full":
        ok = full(out)
    elif step == "id":
        ok = wii_id(out)
    elif step == "friends":
        if "--set" in sys.argv:
            i = sys.argv.index("--set")
            ok = friends(out, int(sys.argv[i + 1]), sys.argv[i + 2])
        else:
            ok = friends(out)
    elif step == "send" and len(sys.argv) > 2:
        def opt(flag):
            return sys.argv[sys.argv.index(flag) + 1] if flag in sys.argv else None
        ok = send(out, sys.argv[2], int(opt("--minutes") or 10), opt("--board"), opt("--body"),
                  "--no-photo" not in sys.argv)
    elif step == "board" and len(sys.argv) > 2:
        minutes = int(sys.argv[sys.argv.index("--minutes") + 1]) if "--minutes" in sys.argv else 20
        ok = board(out, pathlib.Path(sys.argv[2]), minutes, "--full" in sys.argv, "--already" in sys.argv)
    elif step == "measure":
        ok = measure(out)
    elif step == "wiiid":
        ok = wiiid(out)
    elif step == "restore" and len(sys.argv) > 2:
        ok = restore(out, pathlib.Path(sys.argv[2]))
    else:
        sys.exit(__doc__)
    print("PASS" if ok else "FAIL", flush=True)
    sys.exit(0 if ok else 1)


if __name__ == "__main__":
    main()
