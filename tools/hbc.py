#!/usr/bin/env python3
"""Develop for the Wii from a PC, through the Homebrew Channel's network tools.

Run `python3 tools/hbc.py` for an overview and `hbc.py help COMMAND` for the
details of one command. docs/devnet.md describes the protocol underneath.
"""

import argparse
import datetime
import errno
import hashlib
import json
import os
import select
import re
import shutil
import socket
import struct
import subprocess
import sys
import threading
import time
import zlib

PORT = int(os.environ.get("HBC_PORT", "4299"))   # another port only for tests (wiibench's fake Wii)
# In a wii-bench job, the port the bench gave its Wii (4300, 4301, ...): two jobs on one PC,
# each on its own Wii, never listen on the same port.
LOG_PORT = int(os.environ.get("WII_BENCH_LOG_PORT") or 4405)
TIMEOUT = 15
DEVICES = ("sd", "usb", "carda", "cardb", "usb2")
PROGRESS_MIN = 256 * 1024
# Waits poll with short connects: while the Wii reboots, a connection attempt
# can go unanswered, and one full TIMEOUT per attempt made each wait 15 s.
# Not shorter than HBC's own slowest answer: while a popup is up and the PC
# polls fast, each request takes a second, and a poll that gives up mid-reply
# only adds a dead connection for HBC to serve.
POLL_TIMEOUT = 5
# The Wii reads and CRCs a whole file before it answers a checksum request
# (op C): allow for this rate on top of TIMEOUT, below a slow SD card's.
CHECKSUM_BYTES_PER_S = 1 << 20
# put and sync upload a file that reads back wrong again, up to this many times in all.
PUT_ATTEMPTS = 3

# newlib errno values the client acts on
ENOENT, EACCES, EEXIST, EXDEV, ENODEV, EISDIR, ENOSYS, ELOOP, ENOTSUP = 2, 13, 17, 18, 19, 21, 88, 92, 134


class HBCError(Exception):
    def __init__(self, message, code=None):
        super().__init__(message)
        self.code = code  # the Wii's errno, when the Wii reported one


# The Wii reports newlib errno values, which differ from the host's.
WII_ERRNO = {1: "EPERM", 2: "ENOENT", 5: "EIO", 6: "ENXIO", 9: "EBADF", 11: "EAGAIN",
             12: "ENOMEM", 13: "EACCES", 16: "EBUSY", 17: "EEXIST", 18: "EXDEV", 19: "ENODEV",
             20: "ENOTDIR",
             21: "EISDIR", 22: "EINVAL", 23: "ENFILE", 24: "EMFILE", 27: "EFBIG",
             28: "ENOSPC", 30: "EROFS", 71: "EPROTO", 77: "EBADMSG", 88: "ENOSYS",
             90: "ENOTEMPTY", 91: "ENAMETOOLONG", 92: "ELOOP", 104: "ECONNRESET", 116: "ETIMEDOUT",
             134: "ENOTSUP"}


def wii_error(code):
    name = WII_ERRNO.get(code, f"errno {code}")
    host = getattr(errno, name, None)
    return f"{name} ({os.strerror(host)})" if host else name


FIND_TIMEOUT = 2.0
FIND_QUERY = b"HBCU" + bytes(12)


def broadcast_targets():
    """Where a find query goes: 255.255.255.255, and the /24 and /16
    broadcast addresses of each IPv4 address this PC has (a Wii answers
    only its own /16, so a wider net is no use)."""
    addrs = set()
    try:
        for info in socket.getaddrinfo(socket.gethostname(), None, socket.AF_INET):
            addrs.add(info[4][0])
    except OSError:
        pass
    try:   # the address of the default route: no packet is sent
        with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as s:
            s.connect(("192.0.2.1", PORT))
            addrs.add(s.getsockname()[0])
    except OSError:
        pass
    targets = ["255.255.255.255"]
    for addr in sorted(addrs):
        if addr.startswith("127.") or addr == "0.0.0.0":
            continue
        a, b, c, _ = addr.split(".")
        for bcast in (f"{a}.{b}.{c}.255", f"{a}.{b}.255.255"):
            if bcast not in targets:
                targets.append(bcast)
    return targets


def parse_find_reply(data):
    """An HBCU reply: (ip, agent, name), or None for anything else."""
    if len(data) < 12 or data[:4] != b"HBCU" or data[4] < 1:
        return None
    flags, n = data[5], data[6]
    if len(data) < 12 + n:
        return None
    ip = ".".join(str(b) for b in data[8:12])
    return ip, bool(flags & 1), data[12:12 + n].decode("ascii", "replace")


def find_wiis(timeout=FIND_TIMEOUT, targets=None):
    """Ask with an HBCU query and collect the answers until timeout passes:
    a list of {"address", "agent", "name"}, one per Wii, in answer order.
    A console the query reaches on two of the PC's networks answers on each;
    its own address in the reply makes those one Wii."""
    found = {}
    with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as s:
        s.setsockopt(socket.SOL_SOCKET, socket.SO_BROADCAST, 1)
        s.bind(("", 0))
        for target in targets or broadcast_targets():
            try:
                s.sendto(FIND_QUERY, (target, PORT))
            except OSError:
                pass   # an interface that cannot broadcast; the others still can
        deadline = time.monotonic() + timeout
        while (left := deadline - time.monotonic()) > 0:
            ready, _, _ = select.select([s], [], [], left)
            if not ready:
                break
            try:
                data, (src, _) = s.recvfrom(256)
            except OSError:
                continue
            reply = parse_find_reply(data)
            if not reply:
                continue
            ip, agent, name = reply
            # Connect to where an answer came from, the console's own address if one did.
            if ip not in found:
                found[ip] = {"address": src, "agent": agent, "name": name}
            elif src == ip:
                found[ip]["address"] = src
    return list(found.values())


def find_line(wii):
    return f"{wii['address']:<15}  {'app' if wii['agent'] else 'HBC':<3}  {wii['name']}"


# Commands that only read from the Wii: with no address set, these may use
# the one Wii that answers a find. A command that writes, deletes, sends or
# launches never guesses: it could land on a Dolphin or on someone else's Wii.
# log is not one: it points the Wii's log at this PC.
READ_ONLY = ("status", "version", "hw", "ls", "stat", "df", "get", "find", "wait")


def wii_address(arg, auto_find=False):
    # --wii= (an unset shell variable, say) is a mistake, not "find one".
    if arg is not None and not arg.strip():
        raise SystemExit("hbc.py: --wii is empty; give the Wii's address")
    for value in (arg, os.environ.get("HBC_WII"), os.environ.get("WII_BENCH_IP"),
                  os.environ.get("WIILOAD", "").removeprefix("tcp:")):
        if value:
            return value
    found = find_wiis()
    if auto_find and len(found) == 1:
        print(f"hbc.py: using the Wii at {found[0]['address']} (hbc.py find)", file=sys.stderr)
        return found[0]["address"]
    lines = ["hbc.py: which Wii? Set HBC_WII to its address, or pass --wii ADDRESS."]
    if len(found) == 1:
        lines.append(f"A Wii answered at {found[0]['address']}: pass --wii {found[0]['address']}"
                     " if that is the one you mean.")
    elif found:
        lines.append("More than one Wii answered; pass --wii ADDRESS with one of them:")
        lines += ["    " + find_line(w) for w in found]
    lines.append("HBC shows the address on its HOME menu, under HBC > Network.")
    msg = "\n".join(lines)
    raise SystemExit(msg)


def connect(wii, timeout=TIMEOUT):
    conn = socket.create_connection((wii, PORT), timeout=timeout)
    conn.settimeout(timeout)
    return conn


def recv_exact(conn, n):
    data = bytearray()
    while len(data) < n:
        chunk = conn.recv(min(n - len(data), 65536))
        if not chunk:
            raise HBCError("connection closed early")
        data += chunk
    return bytes(data)


def check_status(status, what="Wii returned"):
    if status < 0:
        raise HBCError(f"{what} {wii_error(-status)}", -status)


def recv_reply(conn, what="Wii returned"):
    status, length = struct.unpack(">iI", recv_exact(conn, 8))
    check_status(status, what)
    return recv_exact(conn, length)


def mii_faces(wii):
    """HOME > HBC > Save Wii Menu art: (ok, HBC's message). The copy takes a
    second or two; HBC says what happened, failure too."""
    with connect(wii, 60) as conn:
        conn.sendall(b"HBCM".ljust(16, b"\0"))
        status, length = struct.unpack(">iI", recv_exact(conn, 8))
        text = recv_exact(conn, length).decode("utf-8", "replace")
    return status >= 0, text or wii_error(-status)


def request(wii, header, payload=b"", timeout=TIMEOUT):
    """Send one 16-byte request (plus payload) and return the reply body."""
    with connect(wii, timeout) as conn:
        conn.sendall(header.ljust(16, b"\0") + payload)
        return recv_reply(conn)


def version(wii, timeout=TIMEOUT):
    with connect(wii, timeout) as conn:
        conn.sendall(b"HBCV" + bytes(12))
        reply = bytearray()
        while b"\0" not in reply:
            chunk = conn.recv(64)
            if not chunk:
                break
            reply += chunk
    text = bytes(reply).split(b"\0", 1)[0].decode("ascii", "replace")
    if not text:
        raise HBCError("no version reply (older HBC?)")
    return text


AGENT_SUFFIX = " agent"


def is_agent(text):
    """True when a version reply comes from an app's agent, not HBC."""
    return text.endswith(AGENT_SUFFIX)


def hbc_wait(wii, seconds=90):
    """Wait until HBC itself (not an agent app) answers; return its version."""
    deadline, last = time.monotonic() + seconds, None
    while time.monotonic() < deadline:
        try:
            last = version(wii, POLL_TIMEOUT)
            if not is_agent(last):
                return last
        except (OSError, HBCError) as exc:
            last = exc
        time.sleep(0.5)
    raise HBCError(f"HBC did not answer within {seconds} s: {last}")


def foreign_app_check(wii):
    """In a bench-queue job (the wii-bench queue sets WII_BENCH_JOB_START), refuse to exit an
    agent app that was already running when the job started: it is someone else's test,
    maybe from another workstation. An app this job started is younger than the job."""
    start = os.environ.get("WII_BENCH_JOB_START")
    if not start:
        return
    st = status(wii)
    job_s = time.time() - float(start)
    if st.get("uptime_ms", 0) / 1000 > job_s + 2:
        raise HBCError(f"Wii busy: {st.get('app') or 'an app'} is running, started before this "
                       f"bench job; not exiting it")


def exit_app(wii, seconds=90):
    """Ask a running agent app to exit, then wait for HBC. Returns whether an
    app was running."""
    try:
        running = is_agent(version(wii))
    except (OSError, HBCError):
        return False
    if not running:
        return False
    foreign_app_check(wii)
    request(wii, b"HBCX")
    hbc_wait(wii, seconds)
    return True


def devkit_tool(name):
    """A devkitPPC binutils program: on PATH, else in the usual install places."""
    found = shutil.which(name)
    if found:
        return found
    dirs = [os.path.join(os.environ[var], sub) for var, sub in
            (("DEVKITPPC", "bin"), ("DEVKITPRO", "devkitPPC/bin")) if os.environ.get(var)]
    dirs += ["/opt/devkitpro/devkitPPC/bin", "C:/devkitPro/devkitPPC/bin"]
    for d in dirs:
        found = shutil.which(name, path=d)
        if found:
            return found
    return None


def lastlog(wii):
    """The last app's kept output from HBC, or a running agent app's output so
    far ("live"): {"app", "why", "uptime_ms", "text"}; None when there is none."""
    try:
        body = request(wii, b"HBCL")
    except HBCError as exc:
        code = exc.code
        if code == 2:   # newlib's ENOENT: nothing kept
            return None
        if code == 88:  # newlib's ENOSYS: an HBC or agent older than protocol 4
            raise HBCError("this HBC or app agent has no kept log (protocol 4, HBC 1.9.0)") from exc
        raise
    head, _, text = body.partition(b"\n")
    word = head.decode("ascii", "replace").split(" ", 4)
    if len(word) < 4 or word[0] != "HBCL":
        raise HBCError(f"unexpected lastlog reply {head[:40]!r}")
    return {"why": word[2], "uptime_ms": int(word[3]), "app": word[4] if len(word) > 4 else "",
            "text": text.decode("utf-8", "replace")}


# The crash block's way_out (docs/devnet.md, "The way out"): how the agent
# got the Wii back. not_checked prints nothing (the stub, as always before).
WAYS_OUT = {
    "not_checked": None,
    "stub": "through the reload stub (IOS well, ES launched no HBC title)",
    "es_launch": "HBC launched through ES (IOS acked every close)",
    "stm_reset": "system reset through STM (no launch went ahead; IOS still answered)",
    "reset": "system reset through HW_RESETS (no launch, or IOS did not answer)",
    "stub_anyway": "through the reload stub anyway (no launch or reset worked, or one came "
                   "in the last 10 minutes)",
}


def crash_report(crash, elf=None):
    """Format a crash reply's fields, with source lines when elf is given."""
    addrs = [crash["pc"], crash["lr"]] + crash.get("frames", [])
    where = {}
    tool = devkit_tool("powerpc-eabi-addr2line")
    if elf and tool:
        out = subprocess.run([tool, "-f", "-C", "-p", "-e", elf] + [f"0x{a}" for a in addrs],
                             capture_output=True, text=True).stdout.splitlines()
        where = dict(zip(addrs, out))
    after = f"after {crash['uptime_ms'] / 1000:.1f} s"
    kind = crash.get("kind", "exception")
    if kind == "fatal":
        # The code is the app's own: shown, never interpreted.
        lines = [f"{crash['app']} stopped {after}: {crash.get('reason') or 'fatal'} "
                 f"(fatal, app code {crash.get('code', 0)} = {crash.get('code', 0):#x})"]
    elif kind == "hang":
        lines = [f"{crash['app']} hung {after}: {crash.get('reason') or 'hang'}"]
    elif kind == "assert":
        lines = [f"{crash['app']} stopped {after}: assertion failed: {crash.get('reason')}"]
    elif kind == "abort":
        lines = [f"{crash['app']} stopped {after}: {crash.get('reason') or 'abort() called'}"]
    elif kind == "stack":
        lines = [f"{crash['app']} stopped {after}: the main thread overran its stack "
                 f"({crash.get('reason')})"]
    else:
        lines = [f"{crash['app']} crashed {after}: {crash['name']} exception ({crash['exception']})"]
        # An agent whose crash hook faulted too says where (HBC 1.10.2 on).
        if crash.get("reason"):
            lines[0] += f"; {crash['reason']}"
    # How the agent got the Wii back (HBC 1.10.18 on; docs/devnet.md).
    name = crash.get("way_out", "not_checked")
    way = WAYS_OUT.get(name, f"{name} (a way out this hbc.py does not know)")
    if way:
        lines.append(f"  left  {way}")
    for label, key in (("pc", "pc"), ("lr", "lr")):
        lines.append(f"  {label:5} {crash[key]}  {where.get(crash[key], '')}".rstrip())
    if kind == "exception" or (kind == "stack" and crash.get("exception")):
        lines.append(f"  dar   {crash['dar']}  dsisr {crash['dsisr']}  sp {crash['sp']}  "
                     f"msr {crash['msr']}  cr {crash['cr']}  ctr {crash['ctr']}")
    else:
        lines.append(f"  sp    {crash['sp']}")
    for i, frame in enumerate(crash.get("frames", [])):
        lines.append(f"  #{i:<3} {frame}  {where.get(frame, '')}".rstrip())
    if elf and not tool:
        lines.append("  (install devkitPPC or put powerpc-eabi-addr2line on PATH for source lines)")
    return "\n".join(lines)


def yuyv_png(width, height, data):
    """A PNG (8-bit RGB) of a Wii YUYV framebuffer, with only the standard library."""
    rows = bytearray()
    clamp = lambda v: 0 if v < 0 else 255 if v > 255 else v
    for y in range(height):
        rows.append(0)
        line = data[y * width * 2:(y + 1) * width * 2]
        for x in range(0, width * 2, 4):
            y0, cb, y1, cr = line[x], line[x + 1], line[x + 2], line[x + 3]
            d, e = cb - 128, cr - 128
            for yy in (y0, y1):
                c = 298 * (yy - 16)
                rows += bytes((clamp((c + 409 * e + 128) >> 8),
                               clamp((c - 100 * d - 208 * e + 128) >> 8),
                               clamp((c + 516 * d + 128) >> 8)))

    def chunk(kind, body):
        return (struct.pack(">I", len(body)) + kind + body +
                struct.pack(">I", zlib.crc32(kind + body) & 0xffffffff))
    return (b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", width, height, 8, 2, 0, 0, 0)) +
            chunk(b"IDAT", zlib.compress(bytes(rows), 6)) + chunk(b"IEND", b""))


def screen(wii):
    """(width, height, YUYV bytes) of what an agent app shows."""
    body = request(wii, b"HBCP", timeout=30)
    width, height = struct.unpack(">II", body[:8])
    if len(body) != 8 + width * height * 2:
        raise HBCError(f"short picture: {len(body)} bytes for {width}x{height}")
    return width, height, body[8:]


def send_keys(wii, keys):
    keys = keys.encode("ascii")
    if len(keys) > 64 or any(k not in b"udlrabh12w" for k in keys):
        raise HBCError("keys are up to 64 of u d l r a b h 1 2 w")
    with connect(wii) as conn:
        conn.sendall((b"HBCK" + struct.pack(">H", len(keys))).ljust(16, b"\0") + keys)
        recv_reply(conn)


def send_buttons(wii, keys):
    """Presses on HBC's own menu (not an app's), one a frame."""
    keys = keys.encode("ascii")
    if not keys or len(keys) > 64 or any(k not in b"udlrab12+-mpkscy" for k in keys):
        raise HBCError("buttons are up to 64 of u d l r a b 1 2 + - m p k s c y")
    request(wii, b"HBCB" + struct.pack(">H", len(keys)), keys)


def play_anim(wii, name):
    """The avatar plays this animation of the Mii Channel body once."""
    name = name.encode("ascii")
    if not name or len(name) > 23:
        raise HBCError("an animation name is 1 to 23 characters")
    request(wii, b"HBCD" + struct.pack(">H", len(name)), name)


AVATAR_LIGHTS = {"icon": b"i", "mid": b"m", "soft": b"s"}


def set_avatar(wii, words):
    """The avatar's light, pin, face size and edges, for comparing (HBCG)."""
    light, pin, mask, edges = b"\0", b"\0", 0, b"\0"
    for w in words:
        if w in AVATAR_LIGHTS:
            light = AVATAR_LIGHTS[w]
        elif w in ("pin", "run"):
            pin = w[0].encode()
        elif w.startswith("mask=") and (w[5:].isdigit() or w[5:] == "auto"):
            mask = 1 if w[5:] == "auto" else int(w[5:])
        elif w in ("smooth", "jagged"):
            edges = w[0].encode()
        else:
            raise HBCError(f"avatar: {w!r} is not icon, mid, soft, pin, run, smooth, jagged or mask=N|auto")
    request(wii, b"HBCG" + light + pin + struct.pack(">H", mask) + edges)


def relaunch_wait(wii, expected, seconds=90):
    """After a send, wait for the old program to stop answering, then for
    HBC `expected` to answer; a same-version rebuild cannot pass early."""
    deadline = time.monotonic() + 15
    while time.monotonic() < deadline:
        try:
            version(wii, POLL_TIMEOUT)
        except (OSError, HBCError):
            break
        time.sleep(0.2)
    deadline, last = time.monotonic() + seconds, None
    while time.monotonic() < deadline:
        try:
            last = version(wii, POLL_TIMEOUT)
            if last == expected:
                return
        except (OSError, HBCError) as exc:
            last = exc
        time.sleep(0.5)
    raise HBCError(f"HBC {expected} did not answer within {seconds} s: {last}")


def status(wii):
    return json.loads(request(wii, b"HBCS"))


INFO_PAGES = ["System", "Video", "Storage", "USB", "Network"]


def set_net_hang(wii, mode):
    """What a network that does not start does on the Wii: wait or reload (HBCR)."""
    if mode not in ("wait", "reload"):
        raise SystemExit("hbc.py: net-hang is wait or reload")
    request(wii, b"HBCR" + mode[:1].encode() + bytes(11))


def set_transfer_style(wii, style):
    """Force HBC's long-name style: scroll, bounce or truncate (HBCT)."""
    name = style.encode()
    if style not in ("scroll", "bounce", "truncate"):
        raise HBCError(f"transfer styles are scroll, bounce and truncate, not {style!r}")
    request(wii, b"HBCT" + name + bytes(12 - len(name)))


def hardware(wii, pages=None):
    """DEV > Info's pages (HBCH): {"System": {"Console": "...", ...}, ...};
    pages, a list of their names, for only those."""
    mask = sum(1 << INFO_PAGES.index(p) for p in pages or [])
    try:
        return json.loads(request(wii, struct.pack(">4sH", b"HBCH", mask)))
    except HBCError as exc:
        if exc.code == 88:  # newlib's ENOSYS
            raise HBCError("this HBC or agent is too old for hw (1.9.6 on)") from None
        raise


def wait(wii, seconds):
    deadline, last = time.monotonic() + seconds, None
    while time.monotonic() < deadline:
        try:
            return version(wii, POLL_TIMEOUT)
        except (OSError, HBCError) as exc:
            last = exc
            time.sleep(1)
    raise HBCError(f"HBC did not answer within {seconds} s: {last}")


def file_header(op, remote, size=0, flags=0):
    path = remote.encode("utf-8")
    return (b"HBCF" + op.encode() + bytes((flags,)) + struct.pack(">HI", len(path), size)
            ).ljust(16, b"\0") + path


def file_request(wii, op, remote, size=0, payload=b"", timeout=TIMEOUT):
    """A protocol 1 file request: raw payload in, raw reply body out."""
    with connect(wii, timeout) as conn:
        conn.sendall(file_header(op, remote, size) + payload)
        return recv_reply(conn, f"{remote}: Wii returned")


FRAME = 64 * 1024
FLAG_COMPRESS = 0x01
FLAG_REPLACE = 0x02   # op R: replace a file at the destination
PUT_MAX = 512 << 20    # the largest upload the Wii takes (devfile.c DEVFILE_PUT_MAX)
MOVE_SINCE = (1, 10, 14)   # the first HBC with op R
ATTR_SINCE = (1, 10, 15)   # the first with op A, and every attribute in a listing
MII_FACES_SINCE = (1, 10, 20)   # the first with HBCM (Save Wii Menu art)
# FAT's attributes, as op A's bits and the listing's letters (in this order).
ATTR_BITS = {"r": 0x01, "h": 0x02, "s": 0x04, "a": 0x20}
ATTR_NAMES = {"r": "read-only", "h": "hidden", "s": "system", "a": "archive"}
_proto = {}


def proto(wii):
    if wii not in _proto:
        try:
            _proto[wii] = status(wii).get("proto", 1)
        except (OSError, HBCError, ValueError):
            _proto[wii] = 1
    return _proto[wii]


def frames(data, level=6):
    """Yield protocol 2 frames: raw length, wire length, CRC-32, wire bytes."""
    for i in range(0, len(data), FRAME):
        raw = data[i:i + FRAME]
        wire = zlib.compress(raw, level) if level else raw
        if len(wire) >= len(raw):
            wire = raw
        yield struct.pack(">III", len(raw), len(wire), zlib.crc32(raw)) + wire


def put_file(wii, remote, data, level=6, progress=None):
    """Upload data; protocol 2 checks every frame's CRC on the Wii.
    `progress(done, total)` is called as frames are sent."""
    if proto(wii) < 2:
        reply = file_request(wii, "P", remote, len(data), data)
        if progress:
            progress(len(data), len(data))
        return reply
    with connect(wii) as conn:
        try:
            conn.sendall(file_header("p", remote, len(data)))
            sent = 0
            for frame in frames(data, level):
                # An answer before the end is a refusal (no room, a bad
                # path): read it now, before the Wii closes and the reset
                # drops it.
                if select.select([conn], [], [], 0)[0]:
                    break
                conn.sendall(frame)
                sent += struct.unpack(">I", frame[:4])[0]
                if progress:
                    progress(sent, len(data))
        except OSError:
            # The Wii may refuse early and close; prefer its status to the reset.
            try:
                recv_reply(conn, f"{remote}: Wii returned")
            except HBCError as exc:
                if exc.code:
                    raise exc from None
            except OSError:
                pass
            raise
        return recv_reply(conn, f"{remote}: Wii returned")


def get_file(wii, remote, compress=True, progress=None):
    """Download a file, verifying every frame's CRC (protocol 2).
    `progress(done, total)` is called as frames arrive."""
    if proto(wii) < 2:
        data = file_request(wii, "G", remote)
        if progress:
            progress(len(data), len(data))
        return data
    with connect(wii) as conn:
        conn.sendall(file_header("g", remote, flags=FLAG_COMPRESS if compress else 0))
        status, size = struct.unpack(">iI", recv_exact(conn, 8))
        check_status(status, f"{remote}: Wii returned")
        out = bytearray()
        while True:
            raw_len, wire_len, crc = struct.unpack(">III", recv_exact(conn, 12))
            if not raw_len:
                if crc:
                    check_status(struct.unpack(">i", struct.pack(">I", crc))[0],
                                 "Wii read failed:")
                break
            if raw_len > FRAME or wire_len > raw_len or len(out) + raw_len > size:
                raise HBCError("malformed frame from the Wii")
            wire = recv_exact(conn, wire_len)
            raw = zlib.decompress(wire) if wire_len < raw_len else wire
            if len(raw) != raw_len or zlib.crc32(raw) != crc:
                raise HBCError(f"CRC mismatch at offset {len(out)}")
            out += raw
            if progress:
                progress(len(out), size)
        if len(out) != size:
            raise HBCError(f"short download: {len(out)} of {size} bytes")
        return bytes(out)


def checksum(wii, remote, size=0):
    """Return (size, CRC-32) of a remote file (op C). size, when known,
    gives the Wii time to read all of it before it answers."""
    reply = file_request(wii, "C", remote,
                         timeout=TIMEOUT + size / CHECKSUM_BYTES_PER_S)
    if len(reply) != 8:
        raise HBCError(f"malformed checksum reply for {remote}")
    return struct.unpack(">II", reply)


class Progress:
    """An in-place progress line on stderr, shown only for large transfers
    and only when stderr is a terminal."""

    def __init__(self, label, stream=None):
        self.stream = stream or sys.stderr
        self.label = label
        isatty = getattr(self.stream, "isatty", None)
        self.tty = bool(isatty and isatty())
        self.start = time.monotonic()
        self.shown = 0

    def __call__(self, done, total):
        if not self.tty or total < PROGRESS_MIN:
            return
        now = time.monotonic()
        if done < total and now - self.shown < 0.1:
            return
        self.shown = now
        rate = done / 1e6 / max(now - self.start, 1e-6)
        self.stream.write(f"\r{self.label}: {100 * done // total:3d}% {rate:6.2f} MB/s")
        if done >= total:
            self.stream.write("\n")
        self.stream.flush()


# Remote paths and trees


def remote_norm(remote):
    """Drop trailing slashes, except a device root's."""
    remote = remote.rstrip("/")
    return remote + "/" if remote.endswith(":") else remote


def remote_join(top, rel):
    return f"{top.rstrip('/')}/{rel}" if rel else top


def remote_base(remote):
    """The last name of a remote path; a device root gives the device name."""
    return remote.rstrip("/").rsplit("/", 1)[-1].replace(":", "")


def protected(remote):
    """True for a device root or <device>:/apps, which must never be emptied."""
    dev, sep, rest = remote.lower().partition(":")
    parts = [p for p in rest.split("/") if p not in ("", ".")]
    return bool(sep) and dev in DEVICES and parts in ([], ["apps"])


def refuse_protected(remote, what):
    if protected(remote):
        raise HBCError(f"refusing to {what} {remote}: a device root or its apps directory")


LIST_VERSION = "#list 2"


def parse_entry(line):
    """One "<d|f> <size> <mtime> <attrs> <name>" line (op L, S) as a dict:
    type, size, mtime (seconds by the Wii's clock, see wii_clock_offset),
    attrs (FAT's attributes as letters, "rhsa" order; "" for none; before
    HBC 1.10.15 only "r" was sent), readonly, hidden, system, archive,
    name."""
    kind, size, mtime, flags, name = line.split(" ", 4)
    # A name is one path component: "get -r" joins it onto a local folder, so a
    # hostile or broken Wii must not be able to say "..", "C:\x" or "/etc".
    if name in ("", ".", "..") or any(c in name for c in "/\\:\0"):
        raise HBCError(f"the Wii listed an unsafe name {name!r}; refusing to use it")
    attrs = "" if flags == "-" else flags
    return {"type": kind, "size": int(size), "mtime": int(mtime), "attrs": attrs,
            "readonly": "r" in attrs, "hidden": "h" in attrs, "system": "s" in attrs,
            "archive": "a" in attrs, "name": name}


def list_entries(wii, remote):
    """Return ([entry dict, see parse_entry], truncated) for a remote folder."""
    lines = file_request(wii, "L", remote).decode("utf-8", "replace").splitlines()
    if not lines or lines[0] != LIST_VERSION:
        raise HBCError(f"{remote}: this HBC or app agent lists folders the old way "
                       "(no file times); update it to HBC 1.10.6 or later")
    entries, truncated = [], False
    for line in lines[1:]:
        if line == "! truncated":
            truncated = True
        elif line:
            entries.append(parse_entry(line))
    return entries, truncated


def list_dir(wii, remote):
    """Return ([(type, size, name)], truncated) for one remote directory
    (list_entries without the times and flags)."""
    entries, truncated = list_entries(wii, remote)
    return [(e["type"], e["size"], e["name"]) for e in entries], truncated


def stat_remote(wii, remote):
    """One remote path's entry dict (op S). A device root has no name of its
    own: the Wii's line ends after the attributes, and the root names it."""
    line = file_request(wii, "S", remote).decode("utf-8", "replace").rstrip("\r\n")
    if remote.endswith(":/") and line.endswith(" "):
        return dict(parse_entry(line + "root"), name=remote)
    return parse_entry(line)


SPACE_TIMEOUT = 300    # a count reads the whole FAT: a minute or more on a big slow drive
SPACE_DEVICES = ("sd", "usb", "usb2")   # the SD Gecko slots are opened only from HBC's Options


def device_of(remote):
    """"sd" of "sd:/apps/x" or "sd"."""
    return remote.partition(":")[0].lower()


def device_space(wii, device, count=False):
    """A mounted device's {total, free, cluster, counted, ms} in bytes (op F,
    HBC 1.16.15). count has the Wii count the free clusters, slowly, where
    it otherwise trusts the number the drive keeps of them."""
    space = json.loads(file_request(wii, "F", f"{device}:/", int(count), timeout=SPACE_TIMEOUT))
    if count and not space["counted"]:
        raise HBCError(f"{device}: the free space cannot be counted here, only read")
    return space


def no_space_reason(wii, device, exc):
    """What to say of a device whose size could not be read, and whether
    there is a drive at all."""
    if exc.code == ENOSYS:
        return "this HBC or app agent cannot say it; update it to HBC 1.16.15 or later", True
    if exc.code != ENODEV:
        return str(exc), True
    st = status(wii)
    why = st.get("unmountable", {}).get(device)
    if why is not None:
        return f"a drive is in, but it has no FAT volume to read ({why or 'unknown contents'})", True
    if st.get("agent"):
        return "not mounted by the running app", False
    return "no drive", False


def size_text(n):
    """1234567890 as "1.23 GB": decimal, as drives are sold and HBC shows."""
    for unit, div in (("GB", 10**9), ("MB", 10**6), ("KB", 10**3)):
        if n >= div:
            return f"{n / div:.2f} {unit}"
    return f"{n} bytes"


def df(wii, devices, count=False):
    """([(device, space dict or None, reason)], failed): the named devices,
    or every one there is. A named device that cannot say its size, or none
    that can, is a failure."""
    rows, failed = [], False
    for device in devices or SPACE_DEVICES:
        try:
            rows.append((device, device_space(wii, device, count), None))
        except HBCError as exc:
            if exc.code is None:
                raise
            reason, present = no_space_reason(wii, device, exc)
            if devices or present:
                rows.append((device, None, reason))
            failed |= bool(devices)
    return rows, failed or not any(space for _, space, _ in rows)


def check_room(wii, remote, changes, freed=(), dirs=0):
    """Raise before an upload that cannot fit. changes: (new, old) sizes of
    the files to write, in order (old 0 for a new file): each is written
    beside the one it replaces, which goes only afterwards. freed: sizes of
    files deleted first; dirs: folders made. Says nothing when the device
    does not report its free space (an older HBC): each upload is then
    refused or not by itself. Too little is counted before it is believed,
    as the number a drive keeps of its free space can be wrong."""
    device = device_of(remote)

    def missing(space):
        cluster = space["cluster"]

        def clusters(n):
            return -(-n // cluster) * cluster

        free = space["free"] + sum(map(clusters, freed)) - dirs * cluster
        low = free
        for new, old in changes:
            free -= clusters(new)
            low = min(low, free)
            free += clusters(old)
        return cluster - low if low < cluster else 0   # the Wii keeps one cluster over

    if not changes:
        return
    try:
        space = device_space(wii, device)
        if missing(space):
            try:
                space = device_space(wii, device, count=True)
            except HBCError:
                pass
    except (HBCError, ValueError, OSError):   # OSError: no answer in time
        return
    short = missing(space)
    if short:
        total = sum(new for new, _ in changes)
        raise HBCError(f"{device}: not enough room: {len(changes)} file(s), {size_text(total)}, to write "
                       f"and {size_text(space['free'])} free ({size_text(short)} short); "
                       "nothing was written")


def wii_clock_offset(wii):
    """Seconds to add to the Wii's file times for PC time, or None when the
    Wii does not say its clock (HBCS "time"). FAT keeps local time with no
    zone, and the Wii's clock is read the same way, so this lines them up
    whatever the zone, give or take a daylight saving change since."""
    st = status(wii)
    return time.time() - st["time"] if "time" in st else None


def wii_time_text(mtime):
    """A Wii file time as the Wii shows it (it keeps local time)."""
    return datetime.datetime.fromtimestamp(mtime, datetime.timezone.utc).strftime("%Y-%m-%d %H:%M")


# ---- App order (meta.xml <sort_id>) ------------------------------------------

SORT_ID_STEP = 10
SORT_ID_RE = re.compile(rb"<sort_id>\s*(-?\d+)\s*</sort_id>")


def meta_sort_id(meta):
    """The <sort_id> in a meta.xml's bytes, or None."""
    m = SORT_ID_RE.search(meta or b"")
    return int(m.group(1)) if m else None


def meta_name(meta):
    m = re.search(rb"<name>\s*(.*?)\s*</name>", meta or b"", re.S)
    return m.group(1).decode("utf-8", "replace") if m else None


def meta_with_sort_id(meta, folder, sort_id):
    """meta.xml's bytes with <sort_id> set (None removes it); a folder with no
    meta.xml gets a minimal one, named after the folder."""
    if meta is None:
        if sort_id is None:
            return None
        name = folder.replace("&", "&amp;").replace("<", "&lt;").encode()
        return (b'<?xml version="1.0" encoding="UTF-8" standalone="yes"?>\n'
                b'<app version="1">\n  <name>' + name + b'</name>\n  <sort_id>' +
                str(sort_id).encode() + b'</sort_id>\n</app>\n')
    if sort_id is None:
        return re.sub(rb"[ \t]*<sort_id>[^<]*</sort_id>[ \t]*\r?\n?", b"", meta)
    tag = b"<sort_id>" + str(sort_id).encode() + b"</sort_id>"
    if re.search(rb"<sort_id>[^<]*</sort_id>", meta):
        return re.sub(rb"<sort_id>[^<]*</sort_id>", tag, meta, count=1)
    m = re.search(rb"(\r?\n?)([ \t]*)</app>", meta)
    if not m:
        raise HBCError("meta.xml has no </app>")
    nl = m.group(1) or b"\n"
    indent = re.search(rb"\n([ \t]+)<", meta)
    indent = indent.group(1) if indent else b"  "
    return meta[:m.start()] + m.group(1) + indent + tag + nl + m.group(2) + meta[m.start(2):]


def app_order(wii, apps_dir):
    """[(sort_id or None, folder, name, meta bytes or None)] for each app
    folder, in HBC's Custom order (ids first, lowest first; then by name)."""
    entries, _ = list_dir(wii, apps_dir)
    rows = []
    for kind, _, folder in entries:
        if kind != "d":
            continue
        try:
            meta = get_file(wii, remote_join(apps_dir, folder + "/meta.xml"))
        except HBCError:
            meta = None
        rows.append((meta_sort_id(meta), folder, meta_name(meta), meta))
    rows.sort(key=lambda r: (r[0] is None, r[0] or 0, (r[2] or r[1]).lower()))
    return rows


def set_order(wii, apps_dir, folders, out=print):
    """Give the folders <sort_id> 10, 20, 30... in the order given."""
    rows = {r[1].lower(): r for r in app_order(wii, apps_dir)}
    for i, folder in enumerate(folders):
        row = rows.get(folder.lower())
        if not row:
            raise HBCError(f"no app folder {folder!r} in {apps_dir}")
        sort_id = (i + 1) * SORT_ID_STEP
        if row[0] == sort_id:
            continue
        put_file(wii, remote_join(apps_dir, row[1] + "/meta.xml"),
                 meta_with_sort_id(row[3], row[1], sort_id))
        out(f"{sort_id:5} {row[1]}")


def clear_order(wii, apps_dir, out=print):
    for sort_id, folder, _, meta in app_order(wii, apps_dir):
        if sort_id is not None:
            put_file(wii, remote_join(apps_dir, folder + "/meta.xml"),
                     meta_with_sort_id(meta, folder, None))
            out(f"cleared {folder}")


def remote_tree_entries(wii, top):
    """List a whole remote tree before anything acts on it. Returns
    ({dir: entry dict}, parents first; {file: entry dict}), paths relative
    to top joined by "/" (entry dicts as parse_entry gives them)."""
    dirs, files, pending = {}, {}, [""]
    while pending:
        rel = pending.pop()
        path = remote_join(top, rel)
        entries, truncated = list_entries(wii, path)
        if truncated:
            raise HBCError(f"the Wii truncated the listing of {path} (256 KiB limit); "
                           "refusing to act on a partial listing")
        for e in entries:
            sub = f"{rel}/{e['name']}" if rel else e["name"]
            if e["type"] == "d":
                dirs[sub] = e
                pending.append(sub)
            else:
                files[sub] = e
    return dirs, files


def remote_tree(wii, top):
    """remote_tree_entries as (dirs, parents first; {file: (size, mtime)})."""
    dirs, files = remote_tree_entries(wii, top)
    return list(dirs), {rel: (e["size"], e["mtime"]) for rel, e in files.items()}


def bottom_up(dirs):
    return sorted(dirs, key=lambda d: d.count("/"), reverse=True)


def remote_is_dir(wii, remote):
    """True for a directory, False for a file; raises if it is missing. Op S
    (HBC 1.10.6) answers at once; an older HBC is asked with op C, which
    reads a file whole (a big one can take longer than the timeout)."""
    try:
        return stat_remote(wii, remote)["type"] == "d"
    except HBCError as exc:
        if exc.code != ENOSYS:
            raise HBCError(f"{remote}: {exc}", exc.code) from None
    try:
        checksum(wii, remote)
        return False
    except HBCError as exc:
        if exc.code == EISDIR:
            return True
        raise HBCError(f"{remote}: {exc}", exc.code) from None


def local_tree(local):
    """Return (dirs, parents first; {file: local path}) relative to local."""
    dirs, files = [], {}
    for dirpath, dirnames, filenames in os.walk(local):
        dirnames.sort()
        rel = os.path.relpath(dirpath, local).replace(os.sep, "/")
        rel = "" if rel == "." else rel
        if rel:
            dirs.append(rel)
        for name in sorted(filenames):
            files[f"{rel}/{name}" if rel else name] = os.path.join(dirpath, name)
    return dirs, files


def file_crc(path):
    """CRC-32 of a local file, read 1 MiB at a time."""
    crc = 0
    with open(path, "rb") as f:
        while chunk := f.read(1 << 20):
            crc = zlib.crc32(chunk, crc)
    return crc


def read_file(path):
    with open(path, "rb") as f:
        return f.read()


def upload(wii, local, remote, out=print, verify=True):
    data = read_file(local)
    put_checked(wii, remote, data, out, verify)
    out(f"{local} -> {remote} ({len(data)} bytes{', read back' if verify else ''})")
    return len(data)


def put_checked(wii, remote, data, out=print, verify=True):
    """Upload data, then (verify) have the Wii read the file back (op C):
    a size or CRC-32 that differs uploads it again, PUT_ATTEMPTS times in
    all. Protocol 2 already checks each frame as it arrives; this checks
    what the card gives back (through the Wii's cache: no remount)."""
    want = (len(data), zlib.crc32(data))
    for attempt in range(1, PUT_ATTEMPTS + 1):
        put_file(wii, remote, data, progress=Progress(remote))
        if not verify:
            return
        got = checksum(wii, remote, len(data))
        if got == want:
            return
        if attempt < PUT_ATTEMPTS:
            out(f"{remote}: read back {got[0]} bytes, CRC-32 {got[1]:08x}; uploading again")
    raise HBCError(f"{remote}: read back wrong after {PUT_ATTEMPTS} uploads: {got[0]} bytes, "
                   f"CRC-32 {got[1]:08x}, not {want[0]} bytes, {want[1]:08x}")


def download(wii, remote, local, out=print):
    data = get_file(wii, remote, progress=Progress(remote))
    os.makedirs(os.path.dirname(local) or ".", exist_ok=True)
    with open(local, "wb") as f:
        f.write(data)
    out(f"{remote} -> {local} ({len(data)} bytes)")
    return len(data)


def put_tree(wii, local, remote, out=print, verify=True):
    """Upload a directory tree. Files bring their parents, so only empty
    directories need a mkdir."""
    remote = remote_norm(remote)
    dirs, files = local_tree(local)
    sizes = {rel: os.path.getsize(path) for rel, path in files.items()}
    try:
        check_room(wii, remote, [(n, 0) for n in sizes.values()], dirs=len(dirs))
    except HBCError:
        # Too little for a new tree; the files it replaces may make up for it.
        try:
            rdirs, rfiles = remote_tree(wii, remote)
        except HBCError as exc:
            if exc.code != ENOENT:
                raise
            rdirs, rfiles = [], {}
        check_room(wii, remote, [(n, rfiles.get(rel, (0, 0))[0]) for rel, n in sizes.items()],
                   dirs=len(set(dirs) - set(rdirs)))
    inner = list(files) + dirs
    for rel in dirs if inner else [""]:
        if not any(p.startswith(rel + "/") for p in inner):
            file_request(wii, "M", remote_join(remote, rel))
    total = sum(upload(wii, path, remote_join(remote, rel), out, verify) for rel, path in files.items())
    out(f"put: {len(files)} files ({total} bytes)")


def get_tree(wii, remote, local, out=print):
    remote = remote_norm(remote)
    dirs, files = remote_tree(wii, remote)
    os.makedirs(local, exist_ok=True)
    for rel in dirs:
        os.makedirs(os.path.join(local, *rel.split("/")), exist_ok=True)
    total = 0
    for rel in sorted(files):
        total += download(wii, remote_join(remote, rel), os.path.join(local, *rel.split("/")),
                          out)
    out(f"get: {len(files)} files ({total} bytes)")


# Op E (protocol 9): the Wii deletes a tree, or every match of a pattern,
# itself, and shows "Deleting" with a progress circle. Flags in header byte 5.
FLAG_GLOB, FLAG_RECURSIVE = 0x02, 0x04
RM_TIMEOUT = 600   # a big tree takes a while; the Wii answers when it is done
_no_tree_delete = set()


def remote_delete(wii, remote, recursive, glob=False, force=False):
    """Op E: delete remote, a whole tree with recursive, or with glob the
    entries of its folder that match its last component. Returns the number
    of entries deleted, or None when the caller should delete one entry at a
    time: this HBC or agent is older than protocol 9 (ENOSYS), the tree is
    nested deeper than it walks (ELOOP), or force and something read-only
    is in the way (EACCES; nothing was deleted, as the Wii counts first)."""
    if wii in _no_tree_delete:
        return None
    flags = (FLAG_GLOB if glob else 0) | (FLAG_RECURSIVE if recursive else 0)
    try:
        with connect(wii, RM_TIMEOUT) as conn:
            conn.sendall(file_header("E", remote, 0, flags))
            status, length = struct.unpack(">iI", recv_exact(conn, 8))
            body = recv_exact(conn, length)
            if status < 0 and length == 8:
                # A failure after deleting began (HBC 1.15.9): done and total.
                done, total = struct.unpack(">II", body)
                partial = HBCError(f"{remote}: removed {done} of {total} before: "
                                   f"{wii_error(-status)}", -status)
                partial.partial = True
                raise partial
            check_status(status, f"{remote}: Wii returned")
            reply = body
    except HBCError as exc:
        if getattr(exc, "partial", False):
            raise   # some entries are gone: no fallback, say how far it got
        if exc.code == ENOSYS:
            _no_tree_delete.add(wii)
            return None
        if exc.code == ELOOP or (exc.code == EACCES and force):
            return None
        if exc.code == EACCES:
            raise HBCError(f"{exc}: something in it is read-only, so nothing was deleted "
                           f"(hbc.py attrib --recursive -r {remote}, or rm --force)",
                           exc.code) from None
        raise
    return struct.unpack(">I", reply)[0] if len(reply) == 4 else 0


def remove_tree(wii, remote, out=print, force=False):
    """Delete a remote tree: in one request when the Wii can walk it itself,
    else files first, then directories bottom-up. force clears read-only on
    each entry first."""
    refuse_protected(remote, "recursively delete")
    remote = remote_norm(remote)
    count = remote_delete(wii, remote, True, force=force)
    if count is None:
        count = remove_tree_entries(wii, remote, force)
    out(f"rm: {count} entries deleted")
    return count


def remove_tree_entries(wii, remote, force=False):
    """remove_tree one request per entry, for an HBC without op E."""
    if not remote_is_dir(wii, remote):
        remove_one(wii, remote, force)
        return 1
    dirs, files = remote_tree(wii, remote)
    for rel in sorted(files):
        remove_one(wii, remote_join(remote, rel), force)
    for rel in bottom_up(dirs) + [""]:
        remove_one(wii, remote_join(remote, rel), force)
    return len(files) + len(dirs) + 1


def is_glob(remote):
    """True when the path has a * or ? wildcard (a FAT name cannot)."""
    return any(c in remote for c in "*?")


def glob_regex(pattern):
    """* is any run, ? one character; FAT ignores case, so does this."""
    return re.compile("".join(".*" if c == "*" else "." if c == "?" else re.escape(c)
                              for c in pattern), re.I | re.S)


def remove_glob(wii, remote, recursive=False, out=print, force=False):
    """rm with a wildcard in the last component: sd:/logs/*.log. Matches
    are files, and with recursive folders too."""
    head, _, pattern = remote.rpartition("/")
    if is_glob(head) or not head:
        raise HBCError(f"{remote}: wildcards work only in the last name")
    folder = head + "/" if head.endswith(":") else head
    # sd:/b* -r would take bootmii/ with it, usb:/* a whole drive, and
    # sd:/apps/* -r every app: at a device's top and in its apps folder
    # (however spelled: sd://, SD:/./Apps), folders are deleted by name only.
    if recursive and protected(head):
        raise HBCError(f"{remote}: rm -r takes no wildcard in {folder}; "
                       "name the folders")
    count = remote_delete(wii, remote, recursive, glob=True, force=force)
    if count is None:
        # An older HBC: expand the pattern here and delete match by match.
        rx = glob_regex(pattern)
        entries, truncated = list_entries(wii, folder)
        if truncated:
            raise HBCError(f"the Wii truncated the listing of {folder}; "
                           "refusing to act on a partial listing")
        matches = [e for e in entries if rx.fullmatch(e["name"])]
        if not matches:
            raise HBCError(f"{remote}: Wii returned ENOENT", ENOENT)
        for e in matches:
            refuse_protected(remote_join(folder, e["name"]), "delete")
            if e["type"] == "d" and not recursive:
                raise HBCError(f"{remote_join(folder, e['name'])} is a directory; use rm -r")
        count = 0
        for e in matches:
            target = remote_join(folder, e["name"])
            if e["type"] == "d":
                count += remove_tree_entries(wii, target, force)
            else:
                remove_one(wii, target, force)
                count += 1
    out(f"rm: {count} entries deleted")
    return count


def remote_exists(wii, remote):
    try:
        stat_remote(wii, remote)
        return True
    except HBCError as exc:
        if exc.code == ENOENT:
            return False
        raise


def needs_version(wii, since, what):
    """Refuse, before sending anything, an HBC or agent older than since."""
    found = re.match(r"(\d+)\.(\d+)\.(\d+)", version(wii))
    if found and tuple(map(int, found.groups())) < since:
        raise HBCError(f"this HBC or app agent ({found.group(0)}) cannot {what}: it needs HBC "
                       f"{'.'.join(map(str, since))}, or an agent app built with it", ENOSYS)


def set_attrs(wii, remote, add="", remove=""):
    """Set (add) and clear (remove) FAT attributes, letters from "rhsa", on
    one remote path (op A); returns its attributes after, as letters."""
    value = sum(ATTR_BITS[c] for c in add)
    mask = value | sum(ATTR_BITS[c] for c in remove)
    letters = file_request(wii, "A", remote, value | mask << 8).decode("ascii", "replace")
    return "" if letters == "-" else letters


def attrib(wii, paths, add="", remove="", recursive=False, out=print):
    """hbc.py attrib: print, or change and print, each path's attributes."""
    needs_version(wii, ATTR_SINCE, "show or change attributes")
    for top in paths:
        targets = [remote_norm(top)]
        if recursive and remote_is_dir(wii, top):
            dirs, files = remote_tree(wii, top)
            targets += [remote_join(remote_norm(top), rel) for rel in sorted(dirs) + sorted(files)]
        for path in targets:
            letters = set_attrs(wii, path, add, remove)
            if out is None:
                print(json.dumps({"path": path, "attrs": letters}))
            else:
                out(f"{''.join(c if c in letters else '-' for c in 'rhsa')}  {path}")


def remove_one(wii, remote, force=False):
    """Delete one file or empty folder. A read-only one gives EACCES, with a
    hint; force then clears read-only and deletes it, as del /f does (only
    when the delete was refused for that: a folder that is not empty keeps
    its read-only)."""
    try:
        file_request(wii, "D", remote)
    except HBCError as exc:
        if exc.code != EACCES:
            raise
        if not force:
            raise HBCError(f"{exc}: it is read-only (hbc.py attrib -r {remote}, or rm --force)",
                           exc.code) from None
        set_attrs(wii, remote, remove="r")
        file_request(wii, "D", remote)


def move(wii, src, dst, replace=False, out=print):
    """Rename or move src to dst on the Wii (op R, HBC 1.10.14). A dst ending
    in "/", or a folder that is there, means "into that folder", keeping the
    name; missing folders above dst are made. An existing dst is refused
    unless replace (a file only). Between devices (sd: to usb:) it copies
    each file, checks its CRC-32, and only then deletes the source. Returns
    the destination as it ended up."""
    refuse_protected(src, "move")
    # Ask first: an older HBC or agent answers op R with ENOSYS without reading
    # the destination that follows the request, and closing on unread data
    # can reset the connection before its answer arrives.
    needs_version(wii, MOVE_SINCE, "rename or move")
    payload = dst.encode("utf-8")
    if len(payload) >= 256:
        raise HBCError(f"{dst}: a path on the Wii is under 256 bytes")
    try:
        with connect(wii) as conn:
            conn.sendall(file_header("R", src, len(payload), FLAG_REPLACE if replace else 0) + payload)
            final = recv_reply(conn, f"{src}: Wii returned").decode("utf-8", "replace")
    except HBCError as exc:
        if exc.code == ENOSYS:
            raise HBCError("this HBC or app agent cannot rename or move (it needs HBC 1.10.14, "
                           "or an agent app built with it)", exc.code) from None
        if exc.code != EXDEV:
            raise
        final = move_across(wii, src, dst, replace)
    out(f"{src} -> {final}")
    return final


def move_across(wii, src, dst, replace):
    """A move between devices: copy every file, check its CRC-32, and only
    then delete the source. Everything is checked first: a read-only entry
    in the source (it could not be deleted after the copy) or a file over
    the Wii's upload limit refuses the move before anything is written. If a
    copy fails, what was copied is removed again and the source is kept."""
    src = remote_norm(src)
    if dst.endswith("/") or (remote_exists(wii, dst) and remote_is_dir(wii, dst)):
        dst = remote_join(remote_norm(dst), remote_base(src))
    top = stat_remote(wii, src)
    is_dir = top["type"] == "d"
    if remote_exists(wii, dst) and (not replace or is_dir or remote_is_dir(wii, dst)):
        raise HBCError(f"{dst}: Wii returned {wii_error(EEXIST)}", EEXIST)
    entries = {src: top}
    if is_dir:
        dirs, rels = remote_tree(wii, src)
        files = {rel: remote_join(src, rel) for rel in rels}
        for rel in sorted(dirs) + sorted(rels):
            entries[remote_join(src, rel)] = stat_remote(wii, remote_join(src, rel))
    else:
        dirs, files = [], {"": src}
    for path, e in entries.items():
        if e["readonly"]:
            raise HBCError(f"{path} is read-only, so the move could not delete it after "
                           f"copying; nothing was copied (hbc.py attrib --recursive -r {src})", EACCES)
        if e["type"] == "f" and e["size"] > PUT_MAX:
            raise HBCError(f"{path}: {e['size']} bytes, over the {PUT_MAX >> 20} MiB a move "
                           "between devices can copy; nothing was copied", 27)
    made = []
    try:
        if is_dir:
            for rel in [""] + sorted(dirs):
                file_request(wii, "M", remote_join(dst, rel) if rel else dst)
            made.append(dst)
        for rel, path in sorted(files.items()):
            target = remote_join(dst, rel) if rel else dst
            data = get_file(wii, path, progress=Progress(path))
            put_file(wii, target, data, progress=Progress(target))
            if not is_dir:
                made.append(target)
            if checksum(wii, target) != (len(data), zlib.crc32(data)):
                raise HBCError(f"{target}: the copy does not match {path}")
    except (OSError, HBCError) as exc:
        for path in made:
            try:
                remove_tree(wii, path, out=lambda *a: None)
            except (OSError, HBCError):
                pass
        raise HBCError(f"{exc}; the copy was removed again and {src} is kept",
                       getattr(exc, "code", None)) from None
    if is_dir:
        remove_tree(wii, src, out=lambda *a: None)
    else:
        file_request(wii, "D", src)
    return dst


# ---- move: off the Wii, verified, then deleted ---------------------------

HASH_VERSION = "#hash 1"
CARD_HASH_SINCE = 10   # the HBCS proto with op H


class MoveDeleteError(HBCError):
    """move copied and verified everything, but the delete on the Wii failed."""


def safe_rel(rel):
    """A relative path from the Wii, checked as parse_entry checks a name."""
    for part in rel.split("/"):
        if part in ("", ".", "..") or any(c in part for c in "\\:\0"):
            raise HBCError(f"the Wii named an unsafe path {rel!r}; refusing to use it")
    return rel


def card_hash(wii, remote, total=0):
    """Op H (protocol 10): the size and CRC-32 of a file, or of every file
    under a folder, as the card holds them (HBC reads them through a second
    volume with no cache). Returns ({rel: (size, crc)}, {folder rel},
    truncated); a file is listed by its own name. total, the bytes to read,
    gives the Wii time to read them all before it answers. An HBC without
    op H, or an agent app, raises with code ENOSYS."""
    reply = file_request(wii, "H", remote, timeout=TIMEOUT + total / CHECKSUM_BYTES_PER_S)
    lines = reply.decode("utf-8", "replace").split("\n")
    if not lines or lines[0] != HASH_VERSION:
        raise HBCError(f"{remote}: malformed card hash reply")
    files, dirs, truncated = {}, set(), False
    for line in lines[1:]:
        if line == "! truncated":
            truncated = True
        elif line.startswith("f "):
            parts = line.split(" ", 3)
            if len(parts) != 4:
                raise HBCError(f"{remote}: malformed card hash line {line!r}")
            files[safe_rel(parts[3])] = (int(parts[1]), int(parts[2], 16))
        elif line.startswith("d "):
            dirs.add(safe_rel(line[2:]))
        elif line:
            raise HBCError(f"{remote}: malformed card hash line {line!r}")
    return files, dirs, truncated


def local_hashes(path):
    """(size, CRC-32, SHA-256 hex) of a local file, read back from disk."""
    sha, crc, size = hashlib.sha256(), 0, 0
    with open(path, "rb") as f:
        while chunk := f.read(1 << 20):
            sha.update(chunk)
            crc = zlib.crc32(chunk, crc)
            size += len(chunk)
    return size, crc, sha.hexdigest()


def move_off(wii, src, localdir, dry_run=False, out=print):
    """hbc.py move: copy a file or folder off the Wii into localdir, check
    every file against the card, write <name>.SHA256SUMS beside the copy,
    and only then delete it on the Wii.

    The copy goes to <name>.part and is renamed when checked. Each file
    crosses the network once (protocol 2 checks every 64 KiB frame's CRC);
    the PC copy is read back from disk for its size, CRC-32 and SHA-256.
    The check is op H: HBC reads every file again through a volume without
    a cache, so from the card, and its sizes and CRC-32s, and the tree's
    files and folders, must match the PC copy exactly. An HBC without op H,
    an agent app (ENOSYS) or a device op H refuses (ENOTSUP: the SD Gecko
    slots) gets each file downloaded a second time instead, its
    SHA-256 compared. Anything that differs, or any error, deletes nothing
    on the Wii and raises HBCError, the partial copy left for a look.
    A failed delete after the check raises MoveDeleteError: the copy is
    complete either way. Returns a summary dict."""
    src = remote_norm(src)
    refuse_protected(src, "move")
    top = stat_remote(wii, src)
    name = remote_base(src)
    dest = os.path.join(localdir, name)
    part, sums = dest + ".part", dest + ".SHA256SUMS"
    for path in (dest, part, sums):
        if os.path.lexists(path):
            raise HBCError(f"{path} is already there; nothing was copied or deleted")
    is_dir = top["type"] == "d"
    if is_dir:
        dirs, files = remote_tree_entries(wii, src)
    else:
        dirs, files = {}, {name: top}
    for rel, e in [("", top)] + list(dirs.items()) + list(files.items()):
        if e["readonly"]:
            path = remote_join(src, rel) if is_dir else src
            raise HBCError(f"{path} is read-only, so the move could not delete it after "
                           f"copying; nothing was copied (hbc.py attrib --recursive -r {src})",
                           EACCES)
    total = sum(e["size"] for e in files.values())
    method = "card" if proto(wii) >= CARD_HASH_SINCE else "download"
    summary = {"from": src, "to": dest, "files": len(files), "folders": len(dirs),
               "bytes": total, "check": method}
    check_text = ("HBC reads every file again from the card (op H) and its size and "
                  "CRC-32 must match" if method == "card" else
                  "this HBC has no card hash (op H): every file is downloaded a second "
                  "time and its SHA-256 must match")
    if dry_run:
        out(f"move: would copy {len(files)} files ({total} bytes) in {len(dirs)} folders "
            f"from {src} to {dest}")
        out(f"move: then {check_text}, write {sums}, and only then delete {src} on the Wii")
        return summary

    def remote_of(rel):
        return remote_join(src, rel) if is_dir else src

    def local_of(rel):
        return os.path.join(part, *rel.split("/")) if is_dir else part

    t0 = time.monotonic()
    pc = {}
    try:
        os.makedirs(localdir, exist_ok=True)
        if is_dir:
            os.makedirs(part)
            for rel in dirs:
                os.makedirs(local_of(rel), exist_ok=True)
        for rel in sorted(files):
            data = get_file(wii, remote_of(rel), progress=Progress(remote_of(rel)))
            if len(data) != files[rel]["size"]:
                raise HBCError(f"{remote_of(rel)}: listed as {files[rel]['size']} bytes, "
                               f"downloaded {len(data)}")
            with open(local_of(rel), "xb") as f:
                f.write(data)
            del data
            pc[rel] = local_hashes(local_of(rel))
            if pc[rel][0] != files[rel]["size"]:
                raise HBCError(f"{local_of(rel)}: {pc[rel][0]} bytes on this PC, "
                               f"not {files[rel]['size']}")
        t1 = time.monotonic()
        if method == "card":
            try:
                got, got_dirs, truncated = card_hash(wii, src, total)
            except HBCError as exc:
                # An agent app (ENOSYS) or a device op H refuses (ENOTSUP:
                # the SD Gecko slots): check by a second download instead.
                if exc.code not in (ENOSYS, ENOTSUP):
                    raise
                method = summary["check"] = "download"
                out(f"move: no card hash for {src} ({wii_error(exc.code)}): every file is "
                    f"downloaded a second time and its SHA-256 must match")
        if method == "card":
            if truncated:
                # The reply reached its limit: ask for the rest file by file.
                for rel in sorted(set(files) - set(got)):
                    one, _, _ = card_hash(wii, remote_of(rel), files[rel]["size"])
                    if len(one) != 1:
                        raise HBCError(f"{remote_of(rel)}: the card hash listed {len(one)} files")
                    got[rel] = next(iter(one.values()))
                got_dirs = set(remote_tree_entries(wii, src)[0]) if is_dir else set()
            want = {rel: (size, crc) for rel, (size, crc, _) in pc.items()}
            if set(got) != set(want) or got_dirs != set(dirs):
                extra = sorted(set(got) - set(want)) + sorted(got_dirs - set(dirs))
                gone = sorted(set(want) - set(got)) + sorted(set(dirs) - got_dirs)
                raise HBCError(f"{src} changed on the Wii during the copy"
                               + (f": new {', '.join(extra[:5])}" if extra else "")
                               + (f": gone {', '.join(gone[:5])}" if gone else ""))
            for rel in sorted(want):
                if got[rel] != want[rel]:
                    raise HBCError(f"{remote_of(rel)}: the card holds {got[rel][0]} bytes, "
                                   f"CRC-32 {got[rel][1]:08x}; the copy has {want[rel][0]} "
                                   f"bytes, {want[rel][1]:08x}")
        else:
            for rel in sorted(files):
                again = get_file(wii, remote_of(rel), progress=Progress(remote_of(rel)))
                if (len(again), hashlib.sha256(again).hexdigest()) != (pc[rel][0], pc[rel][2]):
                    raise HBCError(f"{remote_of(rel)}: a second download differs from the copy")
            if is_dir:
                now_dirs, now_files = remote_tree_entries(wii, src)
                if set(now_dirs) != set(dirs) or set(now_files) != set(files):
                    raise HBCError(f"{src} changed on the Wii during the copy")
        t2 = time.monotonic()
        with open(sums, "xb") as f:
            f.write("".join(f"{pc[rel][2]}  {rel}\n" for rel in sorted(pc)).encode("utf-8"))
        os.rename(part, dest)
    except (OSError, HBCError) as exc:
        left = f"; the partial copy is in {part}" if os.path.lexists(part) else ""
        raise HBCError(f"{exc}; nothing was deleted on the Wii{left}",
                       getattr(exc, "code", None)) from None
    try:
        if is_dir:
            if remote_delete(wii, src, True) is None:
                remove_tree_entries(wii, src)
        else:
            remove_one(wii, src)
    except (OSError, HBCError) as exc:
        raise MoveDeleteError(f"{dest} is a complete, checked copy, but deleting {src} on the "
                              f"Wii failed: {exc}", getattr(exc, "code", None)) from None
    t3 = time.monotonic()
    summary.update(copy_s=round(t1 - t0, 2), check_s=round(t2 - t1, 2),
                   delete_s=round(t3 - t2, 2))
    out(f"move: {len(files)} files ({total} bytes) {src} -> {dest} in {t3 - t0:.1f} s "
        f"(copy {t1 - t0:.1f} s, check {t2 - t1:.1f} s, delete {t3 - t2:.1f} s)")
    out(f"move: checked against the card by "
        + ("op H (size and CRC-32 of every file, read from the card)" if method == "card"
           else "a second download (SHA-256)") + f"; SHA-256 of each file in {sums}")
    out(f"undo: hbc.py put{' -r' if is_dir else ''} {quote_arg(dest)} {src}")
    return summary


def quote_arg(arg):
    """A local path as a shell argument, quoted only when it needs it."""
    return arg if re.fullmatch(r"[\w./:\\-][\w./:\\~-]*", arg) else '"' + arg.replace('"', '\\"') + '"'


# FAT keeps file times in 2 s steps.
FAT_TIME_STEP = 2


def sync(wii, local, remote, delete=False, out=print, checksum_all=False, verify=True):
    """Make remote mirror local: upload new or changed files, create missing
    directories and, with delete, remove the rest. A file of the same size
    that the Wii wrote after the local one last changed is taken as the
    same without reading it; otherwise (or with checksum_all) the CRC-32s
    decide. verify reads each upload back, as put does."""
    if not os.path.isdir(local):
        raise HBCError(f"{local} is not a directory")
    if delete:
        refuse_protected(remote, "sync --delete into")
    remote = remote_norm(remote)
    try:
        rdirs, rfiles = remote_tree(wii, remote)
        exists = True
    except HBCError as exc:
        if exc.code != ENOENT:
            raise
        rdirs, rfiles, exists = [], {}, False
    ldirs, lfiles = local_tree(local)
    rdirset, ldirset = set(rdirs), set(ldirs)
    clash = [f for f in lfiles if f in rdirset] + [d for d in ldirs if d in rfiles]
    if clash and not delete:
        raise HBCError(f"{remote_join(remote, clash[0])} is a file on one side and a "
                       "directory on the other; use --delete to replace it")
    uploaded = skipped = deleted = nbytes = 0
    failed = []
    offset = None if checksum_all else wii_clock_offset(wii)
    # Files of the same size are not counted: most are unchanged.
    changes = [(size, rfiles.get(rel, (0, 0))[0]) for rel, size in
               ((rel, os.path.getsize(path)) for rel, path in lfiles.items())
               if size != rfiles.get(rel, (None, 0))[0]]
    check_room(wii, remote, changes,
               [rfiles[rel][0] for rel in rfiles if rel not in lfiles] if delete else (),
               len(ldirset - rdirset) + (not exists))
    if delete:
        # A folder that is gone from local goes whole, in one request, with
        # what it holds; the rest one entry at a time.
        gone = {d for d in rdirs if d not in ldirset}
        tops = sorted(d for d in gone if not any(
            "/".join(d.split("/")[:i]) in gone for i in range(1, d.count("/") + 1)))
        for rel in tops:
            count = remote_delete(wii, remote_join(remote, rel), True)
            if count is None:
                break
            deleted += count
            gone -= {d for d in gone if d == rel or d.startswith(rel + "/")}
            for f in [f for f in rfiles if f.startswith(rel + "/")]:
                del rfiles[f]
            rdirset -= {d for d in rdirset if d == rel or d.startswith(rel + "/")}
        for rel in sorted(f for f in rfiles if f not in lfiles):
            file_request(wii, "D", remote_join(remote, rel))
            del rfiles[rel]
            deleted += 1
        for rel in bottom_up(d for d in rdirs if d in gone):
            file_request(wii, "D", remote_join(remote, rel))
            rdirset.discard(rel)
            deleted += 1
    if not exists:
        file_request(wii, "M", remote)
    for rel in ldirs:
        if rel not in rdirset:
            file_request(wii, "M", remote_join(remote, rel))
    for rel, path in lfiles.items():
        target = remote_join(remote, rel)
        # One file that fails (a timeout, a full card) does not stop the rest.
        try:
            size = os.path.getsize(path)
            rsize, rtime = rfiles.get(rel, (None, 0))
            if rsize == size and offset is not None and \
                    rtime + offset >= os.path.getmtime(path) + FAT_TIME_STEP:
                skipped += 1   # the Wii's copy is newer: no need to read it
                continue
            if rsize == size and checksum(wii, target, size) == (size, file_crc(path)):
                skipped += 1
                continue
            data = read_file(path)
            put_checked(wii, target, data, out, verify)
        except (OSError, HBCError) as exc:
            out(f"{target}: failed: {exc}")
            failed.append(target)
            continue
        out(f"{path} -> {target} ({len(data)} bytes{', read back' if verify else ''})")
        uploaded += 1
        nbytes += len(data)
    out(f"sync: {uploaded} uploaded ({nbytes} bytes), {skipped} unchanged, {deleted} deleted"
        + (f", {len(failed)} failed" if failed else ""))
    if failed:
        raise HBCError(f"sync: {len(failed)} file(s) failed: {', '.join(failed)}")
    return uploaded, skipped, deleted, nbytes


def upload_name(path):
    """What the Message Board's play log calls an upload: the app's folder for
    an apps/<name>/boot.dol (or .elf), else the file's name without .dol/.elf."""
    base = os.path.basename(path)
    stem, ext = os.path.splitext(base)
    if ext.lower() in (".dol", ".elf"):
        if stem.lower() == "boot":
            parent = os.path.basename(os.path.dirname(os.path.abspath(path)))
            if parent:
                return parent
        return stem
    return base


def upload_file(path):
    """What HBC's receive dialog shows for an upload: an apps/<name>/boot.dol
    (or .elf) with its folder, as "<name>/boot.dol", else the file's name."""
    base = os.path.basename(path)
    stem, ext = os.path.splitext(base)
    parent = os.path.basename(os.path.dirname(os.path.abspath(path)))
    if stem.lower() == "boot" and ext.lower() in (".dol", ".elf") and parent:
        return f"{parent}/{base}"
    return base


UPLOAD_YES = 1  # HBCA flag: install a ZIP without asking


def send(wii, path, args, name=None, yes=False, progress=None):
    """Wiiload path to HBC. `name` (default upload_name(path)) is what HBC's
    play log calls it, unless the app's own agent names it. `yes` installs a
    ZIP without the question on the Wii (HBC 1.9.5 on). `progress`, a dict,
    gets "total", "connected" and "sent" (bytes) for an error message."""
    data = read_file(path)
    # The PC has CPU to spare, and the Wii's inflate cost does not depend on the level.
    packed = zlib.compress(data, 9)
    if path.lower().endswith(".zip") or len(packed) >= len(data):
        packed, unpacked_len = data, 0
    else:
        unpacked_len = len(data)
    argv = b"".join(a.encode("utf-8") + b"\0" for a in [os.path.basename(path)] + args)
    if len(argv) + 1 > 1024:
        raise HBCError("arguments are longer than 1023 bytes")
    argv += b"\0"
    header = b"HAXX" + bytes((0, 5)) + struct.pack(">HII", len(argv), len(packed), unpacked_len)
    label = (name or upload_name(path)).encode("utf-8")[:63]
    # The file follows a NUL, for the receive dialog, when both fit in 63
    # bytes; an HBC before it reads the name alone.
    shown = upload_file(path).encode("utf-8")
    if label and len(label) + 1 + len(shown) <= 63:
        label += b"\0" + shown
    flags = UPLOAD_YES if yes else 0
    if label or flags:
        try:
            request(wii, struct.pack(">4sHH", b"HBCA", len(label), flags), label)
        except HBCError:
            pass  # an HBC before 1.9.1 (or an agent app): no name, nothing else changes
    body = memoryview(header + packed + argv)
    if progress is not None:
        progress["total"], progress["sent"] = len(body), 0
    with connect(wii) as conn:
        if progress is None:
            conn.sendall(body)
            return
        progress["connected"] = True
        for at in range(0, len(body), 65536):
            conn.sendall(body[at:at + 65536])
            progress["sent"] = min(at + 65536, len(body))


def upload_seq(wii):
    """The count of uploads HBC has a result for (HBCS "upload"), or None
    when HBC is too old to say (protocol 5 and before)."""
    try:
        st = status(wii)
    except (OSError, HBCError):
        return None
    if st.get("agent") or st.get("proto", 0) < 6:
        return None
    return (st.get("upload") or {}).get("seq", 0)


UPLOAD_POLL_S = 0.5    # upload_outcome: the least time between two HBCS polls
NO_WAIT_SECONDS = 8   # send --no-wait: the longest it looks for HBC's verdict


def upload_outcome(wii, before, seconds=60, quick=False):
    """What became of the upload after `before` (upload_seq): HBC's result,
    {"result": "launched"} once an app answers or HBC stops answering.
    HBC's own popups close after 10 s, so an error comes back in time.
    `quick` (send --no-wait) calls it launched at the first poll HBC does not
    answer, and gives up quietly, with {"result": "unknown"}, after `seconds`.

    Where the 60 s goes: HBC sets "launched" and then hands the Wii to the
    app, so a poll rarely sees it. Without an agent the app is silent and
    this waits 10 s for HBC to stay gone. An app that finishes inside those
    10 s (nandget), or an upload of HBC itself, brings HBC back with its
    counter at 0, never above `before`: an HBC that says `uptime_ms` (1.16.1)
    shows it started since, and that is "launched"; an older one runs out
    the whole `seconds`."""
    start = time.monotonic()
    deadline, silent = start + seconds, None
    while time.monotonic() < deadline:
        try:
            st = json.loads(request(wii, b"HBCS", timeout=POLL_TIMEOUT))
            silent = None
        except (OSError, HBCError):
            # HBC answers throughout, popups included; a launched app
            # without an agent does not answer at all.
            silent = silent or time.monotonic()
            if quick or time.monotonic() - silent >= 10:
                return {"result": "launched"}
            time.sleep(0.5)
            continue
        if st.get("agent"):
            return {"result": "launched"}
        # An HBC that started after this began (1.16.1 says uptime_ms): the
        # app ran and came back, or the upload was HBC itself. Its counter
        # starts again at 0, so it would never pass `before`.
        if "uptime_ms" in st and st["uptime_ms"] < (time.monotonic() - start) * 1000 - 500:
            return {"result": "launched"}
        up = st.get("upload")
        if up and up.get("seq", 0) > before:
            return up
        # HBC serves one request at a time and each costs it about a second
        # of its network thread while a popup is up: polling faster only
        # queues requests behind each other (and fills its listen backlog).
        time.sleep(UPLOAD_POLL_S)
    if quick:
        return {"result": "unknown"}
    raise HBCError(f"HBC gave no result for the upload within {seconds} s")


def check_outcome(up):
    """Raise for an upload HBC could not use; return its result."""
    if up["result"] == "error":
        raise HBCError(f"the Wii could not load it ({up.get('error')}): {up.get('text')}")
    if up["result"] == "declined":
        raise HBCError("the ZIP was not installed: it was declined on the Wii, "
                       "or nobody answered (send --yes installs without asking)")
    return up["result"]


class LogServer:
    """Accept app log connections and copy them to stdout."""

    def __init__(self, port, wii=None):
        self.wii = wii
        self.agent = False  # the app that connected answers as an agent
        self.sock = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
        # On Windows SO_REUSEADDR would let a second `log` share the port.
        if hasattr(socket, "SO_EXCLUSIVEADDRUSE"):
            self.sock.setsockopt(socket.SOL_SOCKET, socket.SO_EXCLUSIVEADDRUSE, 1)
        else:
            self.sock.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
        self.sock.bind(("0.0.0.0", port))
        self.sock.listen(4)
        self.sock.settimeout(0.5)  # short waits keep ^C working on Windows
        self.port = self.sock.getsockname()[1]
        self.done = threading.Event()
        self.lock = threading.Lock()  # one connection writes at a time
        self.midline = None  # the connection whose text stopped mid-line

    @staticmethod
    def write(chunk):
        out = getattr(sys.stdout, "buffer", None)
        if out:
            out.write(chunk)
        else:
            sys.stdout.write(chunk.decode("utf-8", "replace"))
        sys.stdout.flush()

    def serve(self, once=False):
        """Print every app's log, each connection on its own thread: a crashed
        or hung app's connection never closes (IOS reboots without a FIN or
        RST), and later apps must not wait behind it (#65). `once` reads only
        the first connection and returns when it closes."""
        while True:
            try:
                conn, (addr, _) = self.sock.accept()
            except socket.timeout:
                continue
            except OSError:
                return  # the socket was closed
            print(f"[hbc log] {addr} connected", file=sys.stderr, flush=True)
            if not once:
                threading.Thread(target=self.read, args=(conn, addr), daemon=True).start()
                continue
            if self.wii:
                threading.Thread(target=self.probe_agent, daemon=True).start()
            self.read(conn, addr)
            self.done.set()
            return

    def read(self, conn, addr):
        """Copy one connection to stdout in whole lines, so two apps' lines do
        not mix. An unfinished line goes out after 0.5 s of quiet or at the
        close (a crashed app's last words)."""
        rest = b""
        with conn:
            conn.settimeout(0.5)
            while True:
                try:
                    chunk = conn.recv(4096)
                except socket.timeout:
                    self.emit(conn, rest)
                    rest = b""
                    continue
                except OSError:
                    break  # IOS closes sockets with a reset
                if not chunk:
                    break
                rest += chunk
                cut = rest.rfind(b"\n") + 1
                self.emit(conn, rest[:cut])
                rest = rest[cut:]
            self.emit(conn, rest)
        print(f"[hbc log] {addr} closed", file=sys.stderr, flush=True)

    def emit(self, who, data):
        """Write `data` for connection `who`, starting a new line first when
        another connection's text stopped mid-line."""
        if not data:
            return
        with self.lock:
            if self.midline not in (None, who):
                data = b"\n" + data
            self.write(data)
            self.midline = None if data.endswith(b"\n") else who

    def probe_agent(self, seconds=5):
        """Note whether the app that connected runs an agent, so `run` can
        wait for its crash report."""
        deadline = time.monotonic() + seconds
        while time.monotonic() < deadline and not self.done.is_set():
            try:
                if is_agent(version(self.wii, POLL_TIMEOUT)):
                    self.agent = True
                    return
            except (OSError, HBCError):
                pass
            time.sleep(0.5)

    def register(self, wii):
        request(wii, b"HBCN" + struct.pack(">H", self.port))

    @staticmethod
    def unregister(wii):
        """Clear the Wii's log target (port 0), ignoring errors."""
        try:
            request(wii, b"HBCN" + struct.pack(">H", 0), timeout=3)
        except (OSError, HBCError):
            pass

    def close(self):
        self.sock.close()


def run_outcome(wii, seconds=30):
    """After an agent app closed its log: None if it still runs or exited
    cleanly, else the crash HBC reported."""
    deadline = time.monotonic() + seconds
    while time.monotonic() < deadline:
        try:
            if is_agent(version(wii, POLL_TIMEOUT)):
                return None  # still running; it closed its log itself
            return status(wii).get("crash")
        except (OSError, HBCError):
            time.sleep(0.5)  # on its way back to HBC
    return None


# ---- Help ---------------------------------------------------------------

OVERVIEW = """\
hbc.py - work on a Wii from your PC through the Homebrew Channel (HBC).

With one Wii on your network, hbc.py finds it by itself (hbc.py find).
Otherwise tell it which, once per terminal (the address is on HBC's HOME
menu, under HBC > Network, and hbc.py find lists every Wii that answers):

    export HBC_WII=192.168.1.50          (Windows: set HBC_WII=192.168.1.50)

or add --wii 192.168.1.50 to each command.

Common tasks
    Run an app and watch its output     hbc.py run myapp.dol [ARGS...]
    Copy an app to the SD card          hbc.py put -r dist/myapp sd:/apps/myapp
    Update it, changed files only       hbc.py sync dist/myapp sd:/apps/myapp
    Fetch a file the app wrote          hbc.py get sd:/apps/myapp/save.dat
    See what the Wii is running         hbc.py status

Commands
  The Wii
    find [ADDRESS...]   list the Wiis on the network: address, HBC or app, name
    status              what is running: version, IOS, memory, SD card, network
    hw                  the Wii's hardware and settings, as DEV > Info shows them
    transfer-style [S]  how HBC shows a long name it is moving (for testing)
    net-hang [MODE]     wait, or reload HBC, when the network hangs (developers)
    mii-faces           copy the Wii Menu's art (Mii faces, pointers, keyboard, globe) to sd:/wiimenu
    version             just the version (ends in " agent" for an app, below)
    wait [SECONDS]      wait until HBC answers, after a reboot (default 90)
  Running apps
    run FILE [ARGS...]  send a .dol, .elf or .zip and print what it prints
    send FILE [ARGS...] send it without waiting for output
    log                 print what apps started on the Wii print, until Ctrl+C
  Files (sd:/..., usb:/...)
    ls PATH             list a folder (sizes, dates)
    stat PATH           one file or folder: size, date, attributes
    df [DEVICE...]      total and free bytes of sd, usb, usb2 (--count: exact)
    attrib [+r|-r..] P  show or change attributes (read-only, hidden, ...)
    get PATH [LOCAL]    download (-r for a folder)
    put LOCAL PATH      upload (-r for a folder; missing folders are made)
    sync LOCAL PATH     upload only what changed (--delete removes extras)
    rm PATH             delete a file or empty folder (-r a whole folder,
                        --force read-only ones too; * ? match)
    mkdir PATH          make a folder
    mv FROM TO          rename or move a file or folder (also between devices)
    move PATH LOCALDIR  move a file or folder to this PC: copy, check against
                        the card, then delete it on the Wii (--dry-run)
    order DIR [APP...]  HBC's Custom app order: show it, or set it (meta.xml)
  Apps built with the in-app agent (sdk/hbc_agent/hbc_agent.h)
    exit                ask the running app to go back to HBC
    key KEYS            press buttons on it: h (HOME), u d l r, a, b, 1, 2, w
    screen FILE.png     save a picture of what the TV shows
    crash [--elf ELF]   show the last crash: where, and why
    lastlog             the last app's final output (or a running app's so far)

Options (before or after the command)
    --wii ADDR          the Wii's address, if $HBC_WII is not set
    --json              machine-readable output (status, version, ls, crash)
    --log-port PORT     the PC port apps send output to (default 4405; in a
                        wii-bench job, $WII_BENCH_LOG_PORT)
    --timeout SECONDS   how long run waits for the app to finish (default 300)

More: hbc.py help COMMAND    (for example: hbc.py help sync)
"""

COMMAND_HELP = {
    "status": """\
hbc.py status

Prints what the Wii is running as JSON: the HBC (or agent app) version, the
IOS and its revision, whether AHBPROT is open, free memory, the mounted
device and the devices seen (a drive nobody asked for yet is not listed;
df looks at each), the Wii's IP, the log target, the last file
transfer's timing, and any crash an agent app reported. With --json the
output is one compact line, for scripts.""",
    "find": """\
hbc.py find [--timeout SECONDS] [ADDRESS...]

Lists the Wiis on your network that run HBC, or an app built with the in-app
agent: one line each with the address, "HBC" or "app", and the name (HBC's,
or the app's). It asks with one UDP broadcast on port 4299 (HBCU, see
docs/devnet.md) and listens for 2 s, or --timeout seconds. A Wii answers
only a PC on its own network (the same /16 as for everything else). Give
addresses to ask those Wiis directly, for a network a broadcast does not
reach. --json prints a list. Exits with status 1 when no Wii answers.

When neither --wii nor HBC_WII names a Wii, the read-only commands (status,
version, hw, ls, stat, get, wait) use the one Wii that answers, and say
so. Commands that write or launch (send, put, rm, sync, mv, run, log ...) never
guess: they fail and show the address that answered, to pass with --wii.
HBC from before HBCU does not answer: name it with --wii or HBC_WII.

    hbc.py find
    hbc.py find 192.168.1.50""",
    "version": """\
hbc.py version

Prints the running version, such as "1.7.0". An app built with the in-app
agent answers "1.7.0 agent" instead, so scripts can tell the two apart.""",
    "wait": """\
hbc.py wait [SECONDS]

Waits until HBC answers (default 90 s) and prints its version. Use it after
rebooting the Wii or after an app returns to HBC.""",
    "run": """\
hbc.py run [--name NAME] [--yes] FILE [ARGS...]

Sends FILE (a .dol, .elf or .zip) to the Wii, starts it, and prints what it
prints until it exits (or --timeout seconds pass). Arguments after FILE go
to the app as argv; put -- before any that start with "-". If the Wii
cannot load it, run says why and exits with status 1; a .zip is installed
and run returns (--yes, as for send).

The Wii Message Board's play log lists the app by the name its agent gives
itself (sdk/hbc_agent/hbc_agent.h), else by --name, else by its folder for an
apps/NAME/boot.dol, else by the file's name.

The app's output reaches the PC if it uses sdk/hbc_netlog/hbc_netlog.h. The PC must
accept incoming connections on --log-port (4405 by default): allow it once
in your firewall.

If an agent app is already running, run asks it to exit to HBC first, so
each run replaces the last. If an agent app crashes, run prints the crash
report and exits with status 3.

    hbc.py run build/myapp.dol level2
    hbc.py run build/myapp.dol -- --verbose""",
    "send": """\
hbc.py send [--name NAME] [--yes] [--no-wait] FILE [ARGS...]

Sends FILE to the Wii and starts it, without waiting for output: Wiiload,
like the devkitPro wiiload tool. A .zip is installed to the SD card after
you confirm on the Wii, or at once with --yes. --name is the play log's
name for it (see run).

send waits for HBC's verdict: if the Wii cannot load it (not a Wii app, a
broken transfer, a ZIP declined or not answered within HBC's 10 s), send
says why and exits with status 1. HBC 1.9.5 on; older ones are not asked.

--no-wait does not wait for that verdict beyond a few seconds: send returns
as soon as HBC shows one, or stops answering (the app took over), and never
takes longer than 8 s. Use it when the app replaces HBC and the next step is
`hbc.py wait` (a bench test). Without it, an app that ends within 10 s of
starting leaves send waiting the full 60 s for a verdict HBC lost on its
restart. An error HBC reports within that time is still reported.""",
    "log": """\
hbc.py log

Tells HBC to send the output of the apps it starts to this PC, then prints
it until you press Ctrl+C. Use it when you start apps from the Wii itself.
HBC remembers the PC for later apps too, until log exits.""",
    "ls": """\
hbc.py ls PATH

Lists a folder: "d DATE TIME NAME" for folders, "f SIZE DATE TIME NAME" for
files, the modification time as the Wii's clock had it, and after it the
FAT attributes set, if any: r (read-only), h (hidden), s (system), a
(archive). --json gives each entry's type, size, mtime (seconds, by the
Wii's clock), attrs, readonly, hidden, system, archive and name. Paths look like sd:/apps or
usb:/data (devices: sd, usb, usb2, carda, cardb).""",
    "stat": """\
hbc.py stat PATH

One file or folder on the Wii: its size, when it was last changed (by the
Wii's clock) and its attributes (read-only, hidden, system, archive).
--json for scripts.""",
    "df": """\
hbc.py df [--count] [--json] [DEVICE...]

The size and free space of the Wii's drives, in bytes: sd, usb and usb2, or
only the ones named ("usb" or "usb:/"). HBC mounts a drive to answer; an app
answers for the drives it mounted. With no name it lists every drive found.
A named drive that is not there or cannot be read, or finding none at all,
exits with status 1 and says why (an NTFS or exFAT drive, for one).

The free space is the number the drive keeps of it, which an app that did
not unmount the drive, or miscounted, leaves wrong. --count has the Wii count
it instead, which takes from under a second to minutes, and mends the number.
put and sync look at this first, count when it seems too little, and refuse
an upload that cannot fit before they write anything. HBC 1.16.15 on.

    hbc.py df
    hbc.py df usb --count""",
    "attrib": """\
hbc.py attrib [--recursive] [+r|-r] [+h|-h] [+s|-s] [+a|-a] PATH...

Shows a file's or folder's FAT attributes, as Windows' attrib does: r
read-only, h hidden, s system, a archive. With + or - it sets or clears
them first; letters combine (+rh). --recursive also changes everything
inside a folder.

    hbc.py attrib sd:/apps/myapp            show them
    hbc.py attrib -r sd:/apps/myapp         make it writable
    hbc.py attrib --recursive -r sd:/apps   every app, inside too

A read-only file cannot be written over or deleted, and a read-only folder
cannot be deleted, until -r. HBC 1.10.15 on, and agent apps built with it.""",
    "get": """\
hbc.py get [-r] PATH [LOCAL]

Downloads a file, or with -r a whole folder. LOCAL defaults to the file's
name in the current folder; an existing local folder gets the file inside
it. Every 64 KiB is checked with a CRC-32 and compressed when that helps.

    hbc.py get sd:/apps/myapp/save.dat
    hbc.py get -r sd:/apps/myapp backup/myapp""",
    "put": """\
hbc.py put [-r] [--no-verify] LOCAL PATH

Uploads a file, or with -r a whole folder. Missing folders on the Wii are
made. A PATH ending in "/" means "into this folder": put app.dol
sd:/apps/myapp/ writes sd:/apps/myapp/app.dol. A broken transfer leaves no
half-written file. Each file is then read back on the Wii and its size and
CRC-32 checked; one that differs is uploaded again, twice at most.
--no-verify skips the read, which takes a while on a large file. An app
put under sd:/apps shows in HBC's list at once.""",
    "sync": """\
hbc.py sync [--delete] [--checksum] [--no-verify] LOCAL PATH

Makes the folder PATH on the Wii match LOCAL: uploads files that differ and
makes missing folders. A file of the same size that the Wii wrote after the
local copy last changed is taken as the same without reading it (a disc
image is not read again); otherwise the CRC-32s decide. --checksum compares
every same-size file by CRC-32, for when the Wii's copy may have been
changed on the Wii since. With --delete it also removes what LOCAL does not
have. It refuses to delete from a device root or from <device>:/apps
itself. Uploads are read back and checked as put does (--no-verify skips
it). A file that fails is reported and the rest still sync.

    hbc.py sync dist/myapp sd:/apps/myapp""",
    "rm": """\
hbc.py rm [-r] [--force] PATH

Deletes a file or an empty folder, or with -r a whole folder. A * or ? in
the last name deletes everything in that folder that matches (case does not
matter), such as 'sd:/logs/*.log'; quote it so your shell leaves it alone,
and add -r to take matching folders too. An HBC with protocol 9 walks the
tree or pattern itself in one request and shows "Deleting" with a progress
circle on its screen; an older HBC or app agent is sent one request per
entry. Device roots (sd:/) and <device>:/apps itself are refused, by hbc.py
and by HBC, and so is -r with a wildcard at a device's top (sd:/b* would
take bootmii/): name those folders. A read-only entry is refused too, and then nothing is deleted,
unless --force, which clears read-only first (as del /f does).

    hbc.py rm -r sd:/apps/oldapp
    hbc.py rm 'sd:/logs/*.log'""",
    "mkdir": """\
hbc.py mkdir PATH

Makes a folder, and any missing folders above it.""",
    "mv": """\
hbc.py mv [--replace] FROM TO

Renames or moves a file or folder. A TO ending in "/", or a folder that is
there, means "into that folder", keeping the name:

    hbc.py mv sd:/apps/old sd:/apps/new             rename a folder
    hbc.py mv sd:/boot.dol sd:/apps/myapp/          move a file into a folder
    hbc.py mv sd:/saves usb:/backup/                move to another device

Missing folders above TO are made. If TO is already there, it is refused,
unless --replace (which replaces a file, never a folder). A folder cannot go
into itself. On one device the Wii renames in place, at once, whatever the
size. Between devices hbc.py copies each file, checks its CRC-32, and
deletes the source only after that; a file there may be up to 512 MiB, a
read-only one is refused before anything is copied, a failed copy is
removed again, and the copies get new times and only the archive
attribute. Device roots and <device>:/apps itself
are refused. An app renamed under sd:/apps shows in HBC's list at once.
Also "rename". HBC 1.10.14 on, and agent apps built with it.""",
    "move": """\
hbc.py move [--dry-run] PATH LOCALDIR

Moves a file or folder off the Wii into LOCALDIR on this PC, and deletes it
on the Wii only once the copy is proven the same as the card:

  1. Lists PATH. A read-only entry in it is refused before anything is
     copied (it could not be deleted after).
  2. Downloads each file once into LOCALDIR/NAME.part (every 64 KiB checked
     with a CRC-32 on the way) and reads the copy back from this PC's disk:
     its size must match the listing.
  3. Checks the copy against the card. HBC (protocol 10) reads every file
     again through a volume with no cache, so from the card itself, and
     answers its size and CRC-32 in one request; the files, the folders and
     every size and CRC-32 must match the copy. An older HBC, an agent
     app, or a path on an SD Gecko (carda:, cardb:) has each file
     downloaded a second time instead and its SHA-256 compared (as slow as
     the copy).
  4. Writes LOCALDIR/NAME.SHA256SUMS (one "SHA-256  path" line per file, the
     paths inside NAME) and renames NAME.part to NAME.
  5. Deletes PATH on the Wii (a folder in one request), and prints the
     command that puts it back.

Any difference or error before step 5 deletes nothing on the Wii and leaves
NAME.part for a look. NAME, NAME.part or NAME.SHA256SUMS already in LOCALDIR
is refused. Device roots and <device>:/apps itself are refused. The check
and the delete are separate requests: something written into PATH between
them (by another PC) would go with it. --dry-run lists PATH and says what
would happen, changing nothing.

    hbc.py move --dry-run sd:/myapp-logs backup
    hbc.py move sd:/myapp-logs backup
    hbc.py put -r backup/myapp-logs sd:/myapp-logs       (undo)

Check a copy later: cd backup/myapp-logs && sha256sum -c ../myapp-logs.SHA256SUMS

Exit codes: 0 moved (or the dry run's plan printed); 1 failed, a bad
argument included, and nothing was deleted on the Wii; 4 the copy is
complete and checked but the delete on the Wii failed part way (what is
left on the card is also in the copy).""",
    "order": """\
hbc.py order [--clear] APPS [FOLDER ...]

HBC's Custom sort (Options > Sort applications by: Custom) puts apps in the
order of the <sort_id> number in their meta.xml, lowest first; apps without
one follow, by name. With only APPS (such as sd:/apps), order prints the
apps in that order with their ids. With folders, it gives them 10, 20, 30...
in the order named, editing (or making) each meta.xml; the others keep
theirs. --clear removes every <sort_id> under APPS. The list on the Wii
updates once the writes stop.

    hbc.py order sd:/apps
    hbc.py order sd:/apps wiixplorer usbloader_gx nintendont""",
    "exit": """\
hbc.py exit

Asks the running agent app to exit to HBC, and waits until HBC answers.""",
    "key": """\
hbc.py key KEYS

Presses buttons on the running agent app, one after another: h (HOME, which
opens and closes the agent's overlay), u d l r (the D-pad), a, b, 1 and 2, and w
(plays speaker.wav on the Test page). Use it
to drive the overlay from a script, or from the PC. HBC's own HOME menu is
the same overlay, so this works on HBC too.

    hbc.py key h          open the HOME overlay
    hbc.py key rra        move right twice and press A""",
    "buttons": """\
hbc.py buttons KEYS

Presses buttons on HBC's own menu (the app list and its dialogs, not an
app's), one a frame: u d l r (the D-pad), a, b, 1, 2, + and -; m, which
is A on the avatar: it opens the Mii picker; and p, which opens the Mii
playground (HOME > HBC > Mii playground). Send m or p on its own, then the
picker's or playground's keys.

    hbc.py buttons m      open the Mii picker
    hbc.py buttons p      open the Mii playground
    hbc.py buttons k      open the keyboard test (only from the PC);
                          while it is open, its next field
    hbc.py buttons s      suspend (hidden) or resume the open test keyboard
    hbc.py buttons c      the open test keyboard's field again, with its
                          text, under the other controls (kbdui's or the
                          Wii Menu's)
    hbc.py buttons y      open the keyboard playground (HOME > HBC >
                          Keyboard playground)
    hbc.py buttons +ra    the next page, right one Mii, choose it""",
    "anim": """hbc.py anim NAME

The avatar plays the Mii Channel body's animation NAME once, then goes back
to its own (for looking at them). `hbc.py status` lists the body's
animations ("anims") and the one shown ("anim"); nothing plays without the
Mii Channel body (Save Wii Menu art copies it).

    hbc.py anim bodyCatnap_00""",
    "avatar": """hbc.py avatar SETTING...

For comparing the avatar's looks and timing: icon, mid or soft lights it
with sdk/mii's MII_LIGHT_ICON, _MID or _SOFT (HBC's); pin holds the Mii as
it is (its pose, face and look), run lets it go on; mask=N builds it again
with an N x N face (32 to 256), mask=auto with the size sdk/mii picks for
it on screen (HBC's); smooth draws it with smoothed edges (sdk/mii's
mii_smooth: twice the size, between frames; HBC's), jagged in place. `hbc.py
status` shows them under "avatar" ("light", "pinned", "mask", "smooth"),
with "gpu_us", the GPU's time for the Mii, beside "draw_us", the CPU's.
Until HBC restarts.

    hbc.py avatar pin icon""",
    "screen": """\
hbc.py screen FILE.png

Saves a picture of what the TV shows right now, from an agent app or from
HBC, as a PNG.""",
    "crash": """\
hbc.py crash [--elf ELF] [--clear]

After an agent app crashes, the Wii returns to HBC with a report of what
happened: the exception, the registers, and the chain of calls. This prints
it; with --elf the app's .elf adds function names and source lines (it
needs devkitPPC's powerpc-eabi-addr2line). --clear forgets the report.
Besides exceptions, an app can stop itself with hbc_agent_fatal() (its own
code and a reason), and the agent's watchdog reports a hang. The last lines
of the app's output follow the report.""",
    "mii-faces": """\
hbc.py mii-faces

The same as HOME > HBC > Save Wii Menu art: HBC copies the Mii face resource
(RFL_Res.dat, the models and textures every Mii is drawn with) out of the
Wii Menu, and the Mii Channel's bodies (maleBody.brres, femaleBody.brres:
skeleton, meshes, animations; HBC 1.10.26 on), to sd:/wiimenu/mii, for apps that
draw Miis. HBC 1.16.2 on also copies the Wii Menu's pointer hands
(layout/common/cursor.ash), its software keyboard
(layout/common/sofkeybd.ash, for sdk/kbd) and the system font its labels
use (wbf1.brfna), each as it is, to sd:/wiimenu/pointer, keyboard and font,
and from the titles' shared contents the keyboard's dictionaries (both
regions', to keyboard/dict), the HOME Menu library's art (home/HomeButton.arc)
and the News and Forecast Channels' globe (globe/earth.brres.LZ).
Before 1.16.2 everything went to sd:/mii; a save removes those old copies.
The files are Nintendo's and come from your own Wii: keep them
on your SD card, and never ship them with an app. An app cannot read
them itself; HBC lifts IOS's NAND permission check for the reads (it
needs HBC's own IOS, with AHBPROT) and puts it back. HBC 1.10.20 on.""",
    "transfer-style": """\
hbc.py transfer-style [scroll|bounce|truncate]

While hbc.py moves a file, HBC shows it at the bottom of the screen. A name
too long for that line scrolls round, bounces from end to end, or is cut
short with "...": HBC picks one at random each time it starts. This sets
the one to use until HBC restarts, for testing; with no name it prints the
current one (HBCS transfer_style). HBC 1.10.4 on.""",
    "net-hang": """\
hbc.py net-hang [wait|reload]

What HBC does when its network fails to start twice in a row, or hangs inside
IOS. "reload", the default since 1.16.15: HBC reloads the installed channel
once, when nobody has pressed a button for 10 s. It does not do so again until
the network has worked. "wait": the menu and app launches go on, HBC keeps
trying, and after a hang the network is back the next time HBC starts. Kept in
HBC's settings when HBC next exits or launches an app. With no mode it prints
the current one (HBCS net_hang).""",
    "hw": """\
hbc.py hw [--json] [PAGE ...]

The Wii's hardware and settings, as the HOME overlay's DEV > Info pages
show them: console, region, serial and console ID, Wii Menu and IOS
versions, CPU; video mode, cable and TV settings; SD, USB, NAND and memory
cards; USB devices; IP, gateway, DNS, MAC and the connection in use. Name
pages (System, Video, Storage, USB, Network) for only those. HBC 1.9.6 and
agent apps built with it answer (HBCH).""",
    "lastlog": """\
hbc.py lastlog

An agent app's output (stdout and stderr) is kept as it stops, whether by
exit(), a crash, hbc_agent_fatal() or a hang, and HBC shows the last 4 KiB
of it here. While an agent app runs, this prints its output so far.""",
}


COMMAND_HELP["rename"] = COMMAND_HELP["mv"]


def print_help(topic=None):
    if topic in COMMAND_HELP:
        print(COMMAND_HELP[topic])
    else:
        if topic:
            print(f"hbc.py: no command {topic!r}\n")
        print(OVERVIEW, end="")


# Options accepted after the command: flag -> (destination, takes a value)
GLOBAL_FLAGS = {"--wii": ("wii", True), "--log-port": ("log_port", True),
                "--timeout": ("timeout", True), "--json": ("json", False)}
COMMAND_FLAGS = {"-r": ("recursive", ("get", "put", "rm")),
                 "--recursive": ("recursive", ("get", "put", "rm", "attrib")),
                 "--delete": ("delete", ("sync",)),
                 "--checksum": ("checksum", ("sync",)),
                 "--no-verify": ("no_verify", ("put", "sync")),
                 "--count": ("count", ("df",)),
                 "--clear": ("clear", ("crash", "order")),
                 "--replace": ("replace", ("mv", "rename")),
                 "--force": ("force", ("rm",)),
                 "--yes": ("yes", ("send", "run")),
                 "--no-wait": ("no_wait", ("send",)),
                 "--dry-run": ("dry_run", ("move",)),
                 "-n": ("dry_run", ("move",))}
VALUE_FLAGS = {"--elf": ("elf", ("crash",)),
               "--name": ("name", ("send", "run"))}


def split_flags(cmd, args):
    """Pull options out of a command's arguments. For send and run, options
    stop at FILE so the app gets the rest untouched."""
    known = dict(GLOBAL_FLAGS)
    known.update({flag: (dest, False) for flag, (dest, cmds) in COMMAND_FLAGS.items()
                  if cmd in cmds})
    known.update({flag: (dest, True) for flag, (dest, cmds) in VALUE_FLAGS.items()
                  if cmd in cmds})
    flags, rest, i = {}, [], 0
    while i < len(args):
        arg = args[i]
        if arg == "--":
            rest += args[i + 1:]
            break
        flag, eq, inline = arg.partition("=")
        if eq and flag in known and known[flag][1] and flag.startswith("--"):
            flags[known[flag][0]] = inline   # --timeout=0.5
            i += 1
            continue
        if arg in known:
            dest, takes_value = known[arg]
            if takes_value:
                if i + 1 >= len(args):
                    raise SystemExit(f"hbc.py: {arg} needs a value")
                flags[dest] = args[i + 1]
            else:
                flags[dest] = True
            i += 2 if takes_value else 1
            continue
        if cmd in ("send", "run"):
            rest += args[i:]
            break
        if cmd == "attrib" and re.fullmatch(r"[+-][a-zA-Z]*", arg):   # attrib checks the letters
            rest.append(arg)   # +r, -h ...: attributes, not options
            i += 1
            continue
        if arg.startswith("-") and len(arg) > 1:
            raise SystemExit(f"hbc.py: unknown option {arg!r} for {cmd}")
        rest.append(arg)
        i += 1
    return flags, rest


def run_stage(stage, progress):
    """`run`'s stage for an error line; an upload says how far it got."""
    if stage.startswith("uploading") and progress.get("total"):
        if not progress.get("connected"):
            return "uploading (could not connect or send HBC's name)"
        return f"uploading (stopped at {progress['sent']} of {progress['total']} bytes)"
    return stage


def main(argv=None):
    argv = sys.argv[1:] if argv is None else argv
    if not argv or argv[0] in ("-h", "--help", "help"):
        print_help(argv[1] if len(argv) > 1 and argv[0] == "help" else None)
        return
    if len(argv) > 1 and argv[1] in ("-h", "--help"):
        print_help(argv[0])
        return
    parser = argparse.ArgumentParser(prog="hbc.py", add_help=False,
                                     usage="hbc.py [OPTIONS] COMMAND ... (hbc.py help)")
    parser.error = lambda msg: (_ for _ in ()).throw(SystemExit(f"hbc.py: {msg} (see: hbc.py help)"))
    parser.add_argument("--wii", help="Wii IPv4 address")
    parser.add_argument("--json", action="store_true",
                        help="JSON output for version, status and ls")
    parser.add_argument("--log-port", type=int, default=LOG_PORT)
    parser.add_argument("--timeout", type=float, default=None,
                        help="seconds `run` waits for the app to finish (default 300)")
    parser.add_argument("command")
    parser.add_argument("args", nargs=argparse.REMAINDER)
    opts = parser.parse_args(argv)
    cmd = opts.command
    flags, args = split_flags(cmd, opts.args)
    try:
        for dest, conv in (("log_port", int), ("timeout", float)):
            if dest in flags:
                flags[dest] = conv(flags[dest])
    except ValueError as exc:
        raise SystemExit(f"hbc.py: {exc}")
    vars(opts).update(flags)
    timeout_given = opts.timeout is not None   # either position, --timeout N or --timeout=N
    if opts.timeout is None:
        opts.timeout = 300
    recursive = flags.get("recursive", False)
    if cmd not in COMMAND_HELP:
        print_help(cmd)
        raise SystemExit(2)
    if cmd == "find":
        # run's 300 s default is not find's.
        found = find_wiis(opts.timeout if timeout_given else FIND_TIMEOUT, args or None)
        if opts.json:
            print(json.dumps(found))
        else:
            for w in found:
                print(find_line(w))
        if not found:
            if not opts.json:
                print("hbc.py: no Wii answered", file=sys.stderr)
            raise SystemExit(1)
        return
    wii = wii_address(opts.wii, auto_find=cmd in READ_ONLY)

    def need(n, usage):
        if len(args) < n:
            raise SystemExit(f"usage: hbc.py {cmd} {usage}")

    stage, progress = None, {}   # `run`: where it was, for the message of a failure
    try:
        if cmd == "version":
            text = version(wii)
            print(json.dumps({"version": text}) if opts.json else text)
        elif cmd == "status":
            st = status(wii)
            print(json.dumps(st, separators=(",", ":")) if opts.json else json.dumps(st, indent=2))
        elif cmd == "wait":
            print(wait(wii, float(args[0]) if args else 90))
        elif cmd == "send":
            need(1, "FILE [ARG ...]")
            if exit_app(wii):
                print("hbc.py: the running app exited to HBC", file=sys.stderr)
            before = upload_seq(wii)
            send(wii, args[0], args[1:], flags.get("name"), flags.get("yes", False))
            if before is not None:
                quick = flags.get("no_wait", False)
                result = check_outcome(upload_outcome(wii, before, NO_WAIT_SECONDS if quick else 60, quick))
                if result not in ("launched", "unknown"):
                    print(f"hbc.py: {result}", file=sys.stderr)
        elif cmd == "exit":
            if not exit_app(wii):
                raise HBCError("no agent app is running (HBC answers itself)")
            print(hbc_wait(wii, 5))
        elif cmd == "key":
            need(1, "KEYS")
            send_keys(wii, "".join(args))
        elif cmd == "buttons":
            need(1, "KEYS")
            send_buttons(wii, "".join(args))
        elif cmd == "anim":
            need(1, "NAME")
            play_anim(wii, args[0])
        elif cmd == "avatar":
            need(1, "SETTING...")
            set_avatar(wii, args)
        elif cmd == "screen":
            need(1, "FILE.png")
            width, height, data = screen(wii)
            with open(args[0], "wb") as f:
                f.write(yuyv_png(width, height, data))
            print(f"{args[0]}: {width}x{height}")
        elif cmd == "crash":
            if flags.get("clear"):
                request(wii, b"HBCC")
                return
            st = status(wii)
            if st.get("agent"):
                raise HBCError("an agent app is running; crash reports come from HBC")
            crash = st.get("crash")
            if opts.json:
                print(json.dumps(crash))
            elif crash:
                print(crash_report(crash, flags.get("elf")))
                kept = lastlog(wii) if st.get("lastlog") else None
                if kept and kept["text"].strip():
                    tail = kept["text"].rstrip("\n").splitlines()[-12:]
                    print("  last output:")
                    for line in tail:
                        print(f"    {line}")
            else:
                print("no crash reported")
        elif cmd == "mii-faces":
            needs_version(wii, MII_FACES_SINCE, "save the Mii faces")
            ok, text = mii_faces(wii)
            print(text)
            if not ok:
                raise SystemExit(1)
        elif cmd == "net-hang":
            if args:
                set_net_hang(wii, args[0])
            print(status(wii).get("net_hang", "unknown"))
        elif cmd == "transfer-style":
            if args:
                set_transfer_style(wii, args[0])
            print(status(wii).get("transfer_style", "unknown"))
        elif cmd == "hw":
            want = [p for p in INFO_PAGES for a in args if a.lower() == p.lower()]
            if len(want) != len(args):
                raise SystemExit(f"hbc.py: hw pages are {', '.join(INFO_PAGES)}")
            pages = hardware(wii, want)
            if opts.json:
                print(json.dumps(pages, indent=1))
            else:
                for page, rows in pages.items():
                    print(page)
                    for label, value in rows.items():
                        print(f"  {label:16} {value}")
        elif cmd == "lastlog":
            kept = lastlog(wii)
            if opts.json:
                print(json.dumps(kept))
            elif not kept:
                print("no kept log (the last app had no agent, or HBC restarted since)")
            else:
                state = "running, so far" if kept["why"] == "live" else f"ended by {kept['why']}"
                print(f"-- {kept['app']} ({state}, {kept['uptime_ms'] / 1000:.1f} s) --")
                print(kept["text"], end="" if kept["text"].endswith("\n") else "\n")
        elif cmd in ("run", "log"):
            if cmd == "run":
                need(1, "FILE [ARG ...]")
                stage = "connecting to HBC"
                if exit_app(wii):
                    print("[hbc log] the running app exited to HBC", file=sys.stderr, flush=True)
                if proto(wii) >= 3:
                    request(wii, b"HBCC")  # so a crash after this is this app's
            stage = "starting the log server"
            server = LogServer(opts.log_port, wii if cmd == "run" else None)
            crashed = None
            try:
                stage = "registering the log port with HBC"
                server.register(wii)
                print(f"[hbc log] listening on port {server.port}", file=sys.stderr, flush=True)
                if cmd == "log":
                    stage = "log"
                    server.serve()
                    return
                threading.Thread(target=server.serve, args=(True,), daemon=True).start()
                stage = "reading HBC's status before the upload"
                before = upload_seq(wii)
                stage = "uploading (connecting)"
                send(wii, args[0], args[1:], flags.get("name"), flags.get("yes", False), progress)
                if before is not None:
                    stage = "waiting for HBC's launch verdict"
                    result = check_outcome(upload_outcome(wii, before))
                    if result != "launched":
                        print(f"[hbc log] {result}", file=sys.stderr, flush=True)
                        return
                stage = "waiting for the app's log"
                deadline = time.monotonic() + opts.timeout
                while not server.done.wait(0.5):  # short waits keep ^C working
                    if time.monotonic() >= deadline:
                        raise HBCError(f"the app did not close its log within {opts.timeout} s")
                if server.agent:
                    crashed = run_outcome(wii)
            finally:
                server.unregister(wii)
                server.close()
            if crashed:
                print(crash_report(crashed), file=sys.stderr)
                raise SystemExit(3)
        elif cmd == "ls":
            need(1, "REMOTE")
            entries, truncated = list_entries(wii, args[0])
            if opts.json:
                print(json.dumps(entries))
            else:
                for e in entries:
                    when = wii_time_text(e["mtime"]) + (f" {e['attrs']}" if e["attrs"] else "")
                    print(f"d {when} {e['name']}" if e["type"] == "d" else
                          f"f {e['size']} {when} {e['name']}")
            if truncated:
                print("hbc.py: warning: the Wii truncated this listing (256 KiB limit)",
                      file=sys.stderr)
        elif cmd == "stat":
            need(1, "REMOTE")
            e = stat_remote(wii, args[0])
            if opts.json:
                print(json.dumps(e))
            else:
                print(f"{'folder' if e['type'] == 'd' else 'file'} {args[0]}: "
                      + (f"{e['size']} bytes, " if e["type"] == "f" else "")
                      + f"modified {wii_time_text(e['mtime'])} (the Wii's clock)"
                      + "".join(f", {ATTR_NAMES[c]}" for c in e["attrs"]))
        elif cmd == "df":
            names = [device_of(a) for a in args]
            for a, name in zip(args, names):
                if name not in DEVICES or a.partition(":")[2].strip("/"):
                    raise SystemExit(f"hbc.py: df takes a device ({', '.join(DEVICES)}), not {a!r}")
            rows, bad = df(wii, names, bool(flags.get("count")))
            if opts.json:
                print(json.dumps({d: space or {"error": why} for d, space, why in rows}))
            else:
                for device, space, why in rows:
                    print(f"{device + ':':<6} " + (why if not space else
                          f"{space['total']} bytes total, {space['free']} free "
                          f"({size_text(space['total'])}, {size_text(space['free'])} free"
                          f"{', counted' if space['counted'] else ''})"))
                if not rows:
                    print("no drive")
            if bad:
                raise SystemExit(1)
        elif cmd == "get":
            need(1, "[-r] REMOTE [LOCAL]")
            base = remote_base(args[0]) or "root"
            local = args[1] if len(args) > 1 else base
            if local.endswith(("/", "\\")) or (not recursive and os.path.isdir(local)):
                local = os.path.join(local, base)
            if recursive:
                get_tree(wii, args[0], local)
                return
            try:
                download(wii, args[0], local)
            except HBCError:
                try:
                    is_dir = remote_is_dir(wii, args[0])
                except (OSError, HBCError):
                    is_dir = False
                if is_dir:
                    raise HBCError(f"{args[0]} is a directory; use get -r") from None
                raise
        elif cmd == "put":
            need(2, "[-r] [--no-verify] LOCAL REMOTE")
            local, remote = args[0], args[1]
            if remote.endswith("/"):
                remote += os.path.basename(os.path.normpath(local))
            if os.path.isdir(local):
                if not recursive:
                    raise HBCError(f"{local} is a directory; use put -r")
                put_tree(wii, local, remote, verify=not flags.get("no_verify"))
            else:
                check_room(wii, remote, [(os.path.getsize(local), 0)])
                upload(wii, local, remote, verify=not flags.get("no_verify"))
        elif cmd == "rm":
            need(1, "[-r] [--force] REMOTE")
            force = bool(flags.get("force"))
            if force:
                needs_version(wii, ATTR_SINCE, "clear read-only (rm --force)")
            if is_glob(args[0]):
                remove_glob(wii, remote_norm(args[0]), recursive, force=force)
            elif recursive:
                remove_tree(wii, args[0], force=force)
            else:
                remove_one(wii, args[0], force)
        elif cmd == "attrib":
            bad = [a for a in args if a[0] in "+-" and not re.fullmatch(r"[+-][rhsa]+", a)]
            if bad:
                raise SystemExit(f"hbc.py: attrib: {bad[0]!r}: the attributes are +/- with r, h, s, a")
            ops = [a for a in args if a[0] in "+-"]
            paths = [a for a in args if a[0] not in "+-"]
            if not paths:
                need(len(args) + 1, "[--recursive] [+r|-r] [+h|-h] [+s|-s] [+a|-a] PATH...")
            add = "".join(a[1:] for a in ops if a[0] == "+")
            remove = "".join(a[1:] for a in ops if a[0] == "-")
            attrib(wii, paths, add, remove, recursive, out=None if opts.json else print)
        elif cmd == "mkdir":
            need(1, "REMOTE")
            file_request(wii, "M", args[0])
        elif cmd in ("mv", "rename"):
            need(2, "[--replace] FROM TO")
            final = move(wii, args[0], args[1], bool(flags.get("replace")),
                         out=(lambda *a: None) if opts.json else print)
            if opts.json:
                print(json.dumps({"from": args[0], "to": final}))
        elif cmd == "move":
            if len(args) != 2:
                raise SystemExit("usage: hbc.py move [--dry-run] PATH LOCALDIR")
            try:
                summary = move_off(wii, args[0], args[1], bool(flags.get("dry_run")),
                                   out=(lambda *a: None) if opts.json else print)
            except MoveDeleteError as exc:
                print(f"hbc.py: {exc}", file=sys.stderr)
                raise SystemExit(4)
            except KeyboardInterrupt:
                raise SystemExit("hbc.py: move interrupted; if it was not yet deleting, "
                                 "nothing was deleted on the Wii (check with hbc.py ls)")
            if opts.json:
                print(json.dumps(summary))
        elif cmd == "order":
            need(1, "[--clear] APPS [FOLDER ...]")
            if flags.get("clear"):
                clear_order(wii, args[0])
            elif len(args) > 1:
                set_order(wii, args[0], args[1:])
            else:
                rows = app_order(wii, args[0])
                if opts.json:
                    print(json.dumps([{"sort_id": r[0], "folder": r[1], "name": r[2]}
                                      for r in rows]))
                for sort_id, folder, name, _ in [] if opts.json else rows:
                    shown = "" if sort_id is None else sort_id
                    print(f"{shown:>5} {folder}" + (f"  ({name})" if name else ""))
        elif cmd == "sync":
            need(2, "[--delete] [--checksum] [--no-verify] LOCALDIR REMOTEDIR")
            sync(wii, args[0], args[1], delete=flags.get("delete", False),
                 checksum_all=flags.get("checksum", False), verify=not flags.get("no_verify"))
        else:
            print_help(cmd)
            raise SystemExit(2)
    except FileNotFoundError as exc:
        if exc.filename:   # a local path; the Wii's errors are HBCError
            raise SystemExit(f"hbc.py: {exc.filename}: no such file or folder on this PC")
        raise SystemExit(f"hbc.py: {exc}")
    except (OSError, HBCError) as exc:
        if cmd == "run" and stage:
            raise SystemExit(f"hbc.py: run failed while {run_stage(stage, progress)}: "
                             f"{type(exc).__name__}: {exc}")
        raise SystemExit(f"hbc.py: {exc}")
    except KeyboardInterrupt:
        pass


if __name__ == "__main__":
    main()
