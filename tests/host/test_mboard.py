"""The Message Board library (sdk/mboard) on PC images.

Play history: HBC's play log writer (mboard_play_vff(), built into HBC's
playtime.c) must give, session by session on an empty cdb.vff, the same
bytes as the reference the Wii Menu accepted (tools/msgboard/cdb_log.py),
and the day's text the Wii Menu shows; without AHBPROT mboard_log_play has
its own result, MBOARD_E_NO_AHBPROT.

Receive box: a post must leave what the SDK's NWC24CommitMsg() leaves for a
game's message to its own Wii (docs/mboard/README.md), checked here with a FAT
reader of its own; a post it refuses must leave both files as they were.
With MBOARD_REAL_BOX naming a folder holding a Wii's wc24recv.ctl and .mbx
(test data: tests/lib/testenv.py, as are MBOARD_WIIID_PAIR and
MBOARD_WII_NUMBERS), it also posts into a copy of those.

The full message (mboard_msg: a Mii face, a JPEG, board data, Reply, delay,
filing date) is checked against a rebuild from the SDK's own format strings
(NWC24MsgCommit.c), and parsed back with Python's email package.

The Wii half (mboard.c with libogc) runs too, against a stub whose IOS files
are a temporary folder's (tests/host/mboard_host/wii.c): a post and the play
log write what the PC's cores write, one seek per mboard_io call; the play
log's console ID; a sent Mii's isolation from RFL_DB.dat."""

import base64
import datetime
import email
import email.policy
import hashlib
import random
import pathlib
import re
import shutil
import struct
import subprocess
import sys
import tempfile
import time
import unittest

root = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(root / "tests" / "lib"))
import testenv  # noqa: E402,F401  tools/ and every test layer on sys.path
import hostcc  # noqa: E402
from msgboard import cdb_log as ref  # noqa: E402  the play log the Wii Menu accepted in Dolphin

WIIID = bytes.fromhex("0123456789abcdef")


def empty_vff():
    """cdb.vff as the Wii Menu leaves it empty (docs/mboard/play-log.md): only cdb.conf."""
    img = bytearray(0x01400000)
    img[0:16] = bytes.fromhex("564646 20 feff 0100 01400000 00200000".replace(" ", ""))
    for fat in (ref.FAT1, ref.FAT2):
        img[fat:fat + 6] = bytes.fromhex("f0ffffffffff")  # media, reserved, cluster 2: cdb.conf
    lfn = bytearray(32)
    name = "cdb.conf".encode("utf-16-le") + b"\0\0" + b"\xff" * 8
    lfn[0], lfn[11], lfn[13] = 0x41, 0x0f, 0x83
    lfn[1:11], lfn[14:26], lfn[28:32] = name[0:10], name[10:22], name[22:26]
    img[ref.ROOT:ref.ROOT + 32] = lfn
    conf = bytearray(32)
    conf[0:11] = b"CDB~1   CON"
    conf[13] = 1
    struct.pack_into("<HI", conf, 26, 2, 4)
    img[ref.ROOT + 32:ref.ROOT + 64] = conf
    return img


SESSIONS = [  # name, id, start, end, now
    ("Homebrew Channel", "OHBC", "2026-10-01T09:00:00", "2026-10-01T09:12:30", "2026-10-01T09:12:31"),
    ("Wii64", "HBWII6", "2026-10-01T09:12:40", "2026-10-01T10:05:00", "2026-10-01T10:05:02"),
    ("Homebrew Channel", "OHBC", "2026-10-01T10:05:02", "2026-10-01T10:06:10", "2026-10-01T10:06:11"),
] + [(f"App number {i:02d} with a long name", f"HBA{i:03d}", "2026-10-01T11:00:00",
      f"2026-10-01T11:{i:02d}:00", f"2026-10-01T11:{i:02d}:01") for i in range(1, 12)] + [
    ("Homebrew Channel", "OHBC", "2026-10-02T08:00:00", "2026-10-02T08:30:00", "2026-10-02T08:30:01"),
]


def tm(t):
    return time.strptime(t, "%Y-%m-%dT%H:%M:%S")


BOX_SIZE = 0x700000
CTL_SIZE = 0x8000
FAT1, FAT_LEN = 0x20, 0x7000
FAT2 = FAT1 + FAT_LEN
ROOT = FAT2 + FAT_LEN
DATA = ROOT + 0x1000
CL = 0x200
NCLUSTERS = (BOX_SIZE - DATA) // CL + 2

def make_wii_number(hollywood_id, counter=0, model=1, area=1):
    """A Wii number as IOS's KD makes one (NWC24MakeUserID), following
    Dolphin's version (Source/Core/Core/IOS/Network/KD/NetKDRequest.cpp):
    model (1: RVL, a retail Wii), area (1: USA), the console's Hollywood ID
    and a counter, made a multiple of the polynomial 0x635, then scrambled
    (two XORs, two rotates, a nibble table and a byte order)."""
    m53 = (1 << 53) - 1
    plain = area << 50 | model << 47 | hollywood_id << 15 | counter << 10
    rem = plain
    for bit in range(52, 9, -1):
        if rem >> bit & 1:
            rem ^= 0x635 << (bit - 10)
    x = (plain | rem) ^ 0xB3B3B3B3B3B3
    x = x >> 10 | (x & 0x3FF) << 43                       # rotate right by 10, in 53 bits
    nib = (4, 11, 7, 9, 15, 1, 13, 3, 12, 2, 6, 14, 8, 0, 10, 5)
    out = x & ~0xFFFFFFFFFFFF
    for i, dest in enumerate((1, 5, 0, 4, 2, 3)):         # byte i goes to byte dest
        b = x >> 8 * i & 0xFF
        out |= (nib[b >> 4] << 4 | nib[b & 15]) << 8 * dest
    out &= m53
    out = (out << 1 | out >> 52) & m53                    # rotate left by 1
    number = (out ^ 0x5E5E5E5E5E5E) & m53
    assert number <= 9999999999999999
    return number


def wii_number_ok(number):
    """make_wii_number's steps undone, in reverse: what is left must be a
    multiple of 0x635 (the Wii Menu's NWC24CheckUserId)."""
    if not 0 < number <= 9999999999999999:
        return False
    m53 = (1 << 53) - 1
    out = (number ^ 0x5E5E5E5E5E5E) & m53
    out = out >> 1 | (out & 1) << 52                      # rotate right by 1
    inv = {n: i for i, n in enumerate((4, 11, 7, 9, 15, 1, 13, 3, 12, 2, 6, 14, 8, 0, 10, 5))}
    x = out & ~0xFFFFFFFFFFFF
    for i, src in enumerate((1, 5, 0, 4, 2, 3)):          # byte i came back from byte src
        b = out >> 8 * src & 0xFF
        x |= (inv[b >> 4] << 4 | inv[b & 15]) << 8 * i
    rem = ((x << 10 | x >> 43) & m53) ^ 0xB3B3B3B3B3B3    # rotate left by 10
    for bit in range(52, 9, -1):
        if rem >> bit & 1:
            rem ^= 0x635 << (bit - 10)
    return rem == 0


WII = 1234567890123456
OTHER = make_wii_number(0x12345678, 3)  # another Wii, for the send box
SEND_SIZE, SEND_CTL = 0x200000, 0x4000
DOMAIN = "@wii.com"
APP, GROUP = 0x4F484243, 0x3031  # 'OHBC', "01"
UTC, LOCAL = "2026-10-22T18:30:05", "2026-10-22T11:30:05"
E_IO, E_FORMAT, E_FULL, E_ARG, E_NO_ID, E_TOO_BIG = -1, -2, -3, -5, -7, -9
F_FOR_APP, F_FOR_MENU = 0x4, 0x8   # the control entry's flags: an app message, a Wii Menu letter
LULZ = int.from_bytes(b"LULZ", "big")   # a title code: the Homebrew Channel's


def empty_ctl():
    """As the SDK's CreateCtrlFile() makes it: every entry free, chained
    through its app_id word."""
    ctl = bytearray(CTL_SIZE)
    struct.pack_into(">4s9I", ctl, 0, b"WcTf", 4, 0, 255, 0, CTL_SIZE, 1, 0x80, 0, BOX_SIZE)
    ctl[0x58:0x7f] = b"0" * 39
    for off in range(0x80, CTL_SIZE, 0x80):
        struct.pack_into(">I", ctl, off + 0x0C, (off + 0x80) % CTL_SIZE)
    return ctl


def empty_send():
    """The send box as the bench Wii has it with nothing to send: a 127-entry
    control file and a 2 MiB FAT12 VFF holding only "mb", its FATs as long
    as FAT16 ones (0x2000 bytes: the second at 0x2020, the root at 0x4020)."""
    ctl = bytearray(SEND_CTL)
    struct.pack_into(">4s9I", ctl, 0, b"WcTf", 4, 0, 127, 0, SEND_CTL, 1, 0x80, 0, SEND_SIZE)
    for off in range(0x80, SEND_CTL, 0x80):
        struct.pack_into(">I", ctl, off + 0x0C, (off + 0x80) % SEND_CTL)
    img = bytearray(SEND_SIZE)
    img[0:16] = bytes.fromhex("56464620feff010000200000" "00200000")
    for fat in (0x20, 0x2020):
        img[fat:fat + 6] = bytes.fromhex("f0ffffff0f00")   # FAT12: cluster 2 (mb) ends its chain
    img[0x4020:0x4040] = lfn_entry(b"MB         ", "mb")
    img[0x4040:0x4060] = dir_entry(b"MB         ", 0x10, 2, 0)
    img[0x5020:0x5040] = dir_entry(b".          ", 0x10, 2, 0)
    img[0x5040:0x5060] = dir_entry(b"..         ", 0x10, 0, 0)
    return ctl, img


class Fat12:
    """The send box's FAT12, read on its own: two FATs of 0x2000 bytes."""
    FAT1, FAT_LEN, ROOT, DATA = 0x20, 0x2000, 0x4020, 0x5020

    def __init__(self, img):
        self.img = img
        self.n = (SEND_SIZE - self.DATA) // CL + 2

    def next(self, c):
        w = struct.unpack_from("<H", self.img, self.FAT1 + c + c // 2)[0]
        return w >> 4 if c & 1 else w & 0xfff

    def chain(self, c):
        out = []
        while 2 <= c < 0xff8 and len(out) < self.n:   # a damaged chain may loop
            out.append(c)
            c = self.next(c)
        return out

    def entries(self, cluster):
        areas = ([(self.ROOT, 0x1000)] if cluster == 0 else
                 [(self.DATA + (c - 2) * CL, CL) for c in self.chain(cluster)])
        lfn = None
        for start, size in areas:
            for off in range(start, start + size, 32):
                e = self.img[off:off + 32]
                if e[0] == 0:
                    return
                if e[11] == 0x0f:
                    lfn = (e[1:11] + e[14:26] + e[28:32]).decode("utf-16-le").split("\0")[0]
                elif e[0] != 0xe5:
                    yield {"short": bytes(e[0:11]), "long": lfn, "attr": e[11],
                           "cluster": struct.unpack_from("<H", e, 26)[0],
                           "size": struct.unpack_from("<I", e, 28)[0]}
                    lfn = None

    def read(self, ent):
        return b"".join(self.img[self.DATA + (c - 2) * CL:self.DATA + (c - 1) * CL]
                        for c in self.chain(ent["cluster"]))[:ent["size"]]

    def free(self):
        return sum(1 for c in range(2, self.n) if self.next(c) == 0)


LRWII = make_wii_number(0x0BADF00D)   # a made-up Wii
NEW = make_wii_number(0xCAFE, 1)       # one more, for refusals on other grounds


def empty_fl():
    """An address book with no one in it: 'WcFl', version 2, 100 slots."""
    b = bytearray(32864)
    struct.pack_into(">4sIII", b, 0, b"WcFl", 2, 100, 0)
    return b


def put_friend(b, slot, number, nick, confirmed=False, mii_id=bytes(8), status=1):
    """As NWC24WriteFriendInfo writes a Wii (status 1, pending); KD's bit
    when confirmed."""
    e = 0x360 + 0x140 * slot
    struct.pack_into(">II24s8s", b, e, 1, status, nick.encode("utf-16-be").ljust(24, b"\0"), mii_id)
    struct.pack_into(">Q", b, e + 0x40, number)
    struct.pack_into(">Q", b, 0x40 + 8 * slot, number)
    struct.pack_into(">I", b, 0x0C, struct.unpack_from(">I", b, 0x0C)[0] + 1)
    if confirmed:
        w = 0x10 + 4 * (slot >> 5)
        struct.pack_into(">I", b, w, struct.unpack_from(">I", b, w)[0] | 1 << (slot & 31))


def put_email_friend(b, slot, addr, nick):
    """An e-mail contact as the Wii Menu's NWC24WriteFriendInfo (0x814ac74c)
    writes one: type 2, pending, the address from 0x40 (up to 0x100 bytes);
    the header's slot holds a key, 0x80 | the first 7 characters lowercased,
    then the length, never a Wii number (top bit set)."""
    e = 0x360 + 0x140 * slot
    struct.pack_into(">II24s", b, e, 2, 1, nick.encode("utf-16-be").ljust(24, b"\0"))
    b[e + 0x40:e + 0x140] = addr.encode().ljust(0x100, b"\0")
    key = 0x80
    for i in range(7):
        key = (key | (ord(addr[i].lower()) if i < len(addr) else 0)) << 8
    struct.pack_into(">Q", b, 0x40 + 8 * slot, (key | len(addr) & 0xff) & (1 << 64) - 1)
    struct.pack_into(">I", b, 0x0C, struct.unpack_from(">I", b, 0x0C)[0] + 1)


def lfn_entry(short, name):
    s = 0
    for ch in short:
        s = (((s & 1) << 7) | (s >> 1)) + ch & 0xff
    units = (name.encode("utf-16-le") + b"\0\0").ljust(26, b"\xff")
    e = bytearray(32)
    e[0], e[11], e[13] = 0x41, 0x0f, s
    e[1:11], e[14:26], e[28:32] = units[0:10], units[10:22], units[22:26]
    return e


def dir_entry(short, attr, cluster, size):
    e = bytearray(32)
    e[0:11], e[11], e[13] = short, attr, 1
    struct.pack_into("<HI", e, 26, cluster, size)
    return e


def empty_mbx(with_mb=True):
    """As the Wii Menu leaves an empty receive box (the Dolphin profile's
    copy): a FAT16 VFF holding only the folder "mb"."""
    img = bytearray(BOX_SIZE)
    img[0:16] = bytes.fromhex("56464620feff010000700000" "00200000")
    for fat in (FAT1, FAT2):
        img[fat:fat + 4] = b"\xf0\xff\xff\xff"
    if with_mb:
        for fat in (FAT1, FAT2):
            img[fat + 4:fat + 6] = b"\xff\xff"
        img[ROOT:ROOT + 32] = lfn_entry(b"MB         ", "mb")
        img[ROOT + 32:ROOT + 64] = dir_entry(b"MB         ", 0x10, 2, 0)
        img[DATA:DATA + 32] = dir_entry(b".          ", 0x10, 2, 0)
        img[DATA + 32:DATA + 64] = dir_entry(b"..         ", 0x10, 0, 0)
    return img


class Fat:
    """Just enough FAT16 to list a folder and read a file."""

    def __init__(self, img):
        self.img = img

    def next(self, c):
        return struct.unpack_from("<H", self.img, FAT1 + 2 * c)[0]

    def chain(self, c):
        out = []
        while 2 <= c < 0xfff8:
            out.append(c)
            c = self.next(c)
        return out

    def entries(self, cluster):
        if cluster == 0:
            areas = [(ROOT, 0x1000)]
        else:
            areas = [(DATA + (c - 2) * CL, CL) for c in self.chain(cluster)]
        lfn = None
        for start, size in areas:
            for off in range(start, start + size, 32):
                e = self.img[off:off + 32]
                if e[0] == 0:
                    return
                if e[0] == 0xe5:
                    lfn = None
                elif e[11] == 0x0f:
                    lfn = (e[1:11] + e[14:26] + e[28:32]).decode("utf-16-le").split("\0")[0]
                else:
                    yield {"short": bytes(e[0:11]), "long": lfn, "attr": e[11],
                           "cluster": struct.unpack_from("<H", e, 26)[0],
                           "size": struct.unpack_from("<I", e, 28)[0]}
                    lfn = None

    def read(self, ent):
        data = b"".join(self.img[DATA + (c - 2) * CL:DATA + (c - 1) * CL]
                        for c in self.chain(ent["cluster"]))
        return data[:ent["size"]]

    def free(self):
        return sum(1 for c in range(2, NCLUSTERS) if self.next(c) == 0)


def expected_message(msg_id, title, body, utc=UTC):
    t = datetime.datetime.strptime(utc, "%Y-%m-%dT%H:%M:%S")
    unix = int(t.replace(tzinfo=datetime.timezone.utc).timestamp())
    minutes = (unix + 2208988800) // 60
    addr = f"w{WII:016d}{DOMAIN}"
    head = (f"Date: {t.day:02d} {t.strftime('%b')} {t.year} {t:%H:%M:%S} -0000\r\n"
            f"From: {addr}\r\nTo: {addr}\r\n"
            f"Message-Id: <{msg_id:05X}{WII >> 32:08X}{WII & 0xffffffff:08X}{minutes:08X}{DOMAIN}>\r\n"
            f"X-Wii-AppId: 2-{APP:08X}-{GROUP:04X}\r\nX-Wii-Cmd: 00040001\r\n")
    alt = title.encode("utf-16-be") + b"\0\0"
    head += "X-Wii-AltName:" + "".join(
        " " + base64.b64encode(alt[i:i + 42]).decode() + "\r\n" for i in range(0, len(alt), 42))
    head += ("X-Wii-MB-NoReply: -\r\nMIME-Version: 1.0\r\n"
             "Content-Type: text/plain; charset=utf-16be\r\n"
             "Content-Transfer-Encoding: 8bit\r\n\r\n")
    return head.encode() + body.encode("utf-16-be"), minutes


# A Mii's RFLCharData: a creation ID at 0x18 is what makes it one.
FACE = bytes(range(0x18)) + bytes.fromhex("80aabbcc12345678") + bytes(range(0x20, 0x4a))
JPEG = b"\xff\xd8\xff\xe0" + bytes(range(256)) * 3 + b"\xff\xd9"   # 774 bytes
# A U8 archive's start (Nintendo's board data: chjump.bin, letterhead.arc).
BOARD = bytes.fromhex("55aa382d00000020") + bytes(171)          # 179 bytes


def sent_face(face, isolated=False):
    """A Mii as the Wii Menu sends it to another Wii (RFLiSetOfficial2NWC24Msg
    at 0x814e93d0): its favourite bit (byte 1 bit 0) cleared, and its
    local-only bit (byte 0x21 bit 2) set when this Wii's Miis do not mingle."""
    f = bytearray(face)
    f[1] &= 0xFE
    if isolated:
        f[0x21] |= 4
    return bytes(f)


# The Wii half's files, at their NAND paths (tests/host/mboard_host/wii.c).
NAND_CFG = "/shared2/wc24/nwc24msg.cfg"
NAND_RECV = ("/shared2/wc24/mbox/wc24recv.ctl", "/shared2/wc24/mbox/wc24recv.mbx")
NAND_SEND = ("/shared2/wc24/mbox/wc24send.ctl", "/shared2/wc24/mbox/wc24send.mbx")
NAND_CDB = "/title/00000001/00000002/data/cdb.vff"
NAND_WIIID = "/title/00000001/00000002/data/nocopy/cdbwiiid.dat"
NAND_RFL = "/shared2/menu/FaceLib/RFL_DB.dat"
NAND_FL = "/shared2/wc24/nwc24fl.bin"
NOW_SECS = int((datetime.datetime.fromisoformat(LOCAL) - datetime.datetime(2000, 1, 1)).total_seconds())


def nwc24_cfg(number=WII, domain=DOMAIN):
    """nwc24msg.cfg as the SDK's CheckConfig() takes it: 'WcCf', version 8,
    the Wii number, the domain at 0x18, the sum of the words before 0x3FC."""
    cfg = bytearray(0x400)
    struct.pack_into(">4sIQ", cfg, 0, b"WcCf", 8, number)
    cfg[0x18:0x18 + len(domain)] = domain.encode()
    struct.pack_into(">I", cfg, 0x3FC, sum(struct.unpack_from(">255I", cfg)) & 0xFFFFFFFF)
    return bytes(cfg)


def rfl_db(isolation, size=0x1D00, magic=b"RNOD"):
    """The start of RFL_DB.dat (docs/mii/README.md): FACE in slot 3, the
    isolation word at 0x1CEC when the file is that long."""
    db = bytearray(size)
    db[0:4] = magic
    db[4 + 3 * 74:4 + 4 * 74] = FACE
    if size >= 0x1CF0:
        struct.pack_into(">I", db, 0x1CEC, isolation)
    return bytes(db)


def io_calls(trace, path):
    """One NAND file's mboard_io calls in a wii.c trace, as the Wii half
    makes them: [kind, offset, [IOS_Read or IOS_Write lengths]], each call
    starting at its seek."""
    calls = []
    for t in trace:
        if t[0] not in ("seek", "read", "write") or t[1] != path:
            continue
        if t[0] == "seek":
            calls.append([None, int(t[2]), []])
            continue
        assert calls and calls[-1][0] in (None, t[0]), f"a {t[0]} of {path} without its own seek"
        calls[-1][0] = t[0]
        calls[-1][2].append(int(t[2]))
    return calls


def b64_lines(data, step):
    return [base64.b64encode(data[i:i + step]).decode() for i in range(0, len(data), step)]


def expected_full(msg_id, title, body, face=None, jpeg=None, board=None, reply=False,
                  delay=0, date=None, utc=UTC, to=WII, icon=None):
    """NWC24CommitMsg()'s bytes for a WII_MENU message to the Wii itself (or,
    with `to`, to another Wii: then the send box's, with its SMTP envelope),
    from its format strings; with `icon`, an app message with that IconNew
    (X-Wii-AppId's type digit 1, X-Wii-IconNew after the face, as
    NWC24CommitMsgInternal writes them). Returns (bytes, minutes, offsets)."""
    t = datetime.datetime.strptime(utc, "%Y-%m-%dT%H:%M:%S")
    unix = int(t.replace(tzinfo=datetime.timezone.utc).timestamp())
    minutes = (unix + 2208988800) // 60
    addr, to_addr = f"w{WII:016d}{DOMAIN}", f"w{to:016d}{DOMAIN}"
    h = f"MAIL FROM: {addr}\r\nRCPT TO: {to_addr}\r\nDATA\r\n" if to != WII else ""
    h += (f"Date: {t.day:02d} {t.strftime('%b')} {t.year} {t:%H:%M:%S} -0000\r\n"
         f"From: {addr}\r\nTo: {to_addr}\r\n"
         f"Message-Id: <{msg_id:05X}{WII >> 32:08X}{WII & 0xffffffff:08X}{minutes:08X}{DOMAIN}>\r\n"
         f"X-Wii-AppId: {1 if icon else 2}-{APP:08X}-{GROUP:04X}\r\nX-Wii-Cmd: 00040001\r\n")
    h += "X-Wii-AltName:" + "".join(f" {l}\r\n" for l in b64_lines(title.encode("utf-16-be") + b"\0\0", 42))
    if face:
        h += "X-WiiFace:" + "".join(f" {l}\r\n" for l in b64_lines(face, 42))
    if icon:
        h += f"X-Wii-IconNew: {icon:08X}\r\n"
    if not reply:
        h += "X-Wii-MB-NoReply: -\r\n"
    if date:
        y, mo, d = date
        h += f"X-Wii-MB-RegDate: {(y - 2000) << 9 | mo << 5 | d:04X}\r\n"
    if delay:
        h += f"X-Wii-MB-Delay: {delay:02X}\r\n"
    h += "MIME-Version: 1.0\r\n"
    atts = [(a, t_, s) for a, t_, s in ((jpeg, "image/jpeg", "jpg"),
                                         (board, "application/x-wii-msgboard", "wii")) if a]
    divider = f"Boundary-NWC24-{minutes:08X}{msg_id:05X}"
    if atts:
        h += f'Content-Type: multipart/mixed;\r\n boundary="{divider}"\r\n'
        start = len(h)
        h += f"\r\n--{divider}\r\n"
    b64 = to != WII   # to another Wii the text goes base64, like the Wii Menu's letters
    h += ("Content-Type: text/plain; charset=utf-16be\r\nContent-Transfer-Encoding: "
          + ("base64" if b64 else "8bit") + "\r\n\r\n")
    if not atts:
        start = len(h)
    out = h.encode()
    body_at = len(out)
    raw = body.encode("utf-16-be")
    if b64:
        full = len(raw) - len(raw) % 57
        out += "".join(l + "\r\n" for l in b64_lines(raw[:full], 57)).encode()
        out += base64.b64encode(raw[full:]) + b"\r\n\r\n"
    else:
        out += raw
    text_len = len(out) - body_at
    spans = []
    for i, (data, mime, suffix) in enumerate(atts):
        name = f"{chr(97 + i)}{msg_id:07d}.{suffix}"
        out += (f"\r\n--{divider}\r\nContent-Type: {mime};\r\n name={name}\r\n"
                "Content-Transfer-Encoding: base64\r\n"
                f"Content-Disposition: attachment;\r\n filename={name}\r\n\r\n").encode()
        at = len(out)
        full = len(data) - len(data) % 57
        out += "".join(l + "\r\n" for l in b64_lines(data[:full], 57)).encode()
        out += base64.b64encode(data[full:]) + b"\r\n\r\n"
        spans.append((at, len(out) - at, len(data), 0x20000 if suffix == "jpg" else 0x30001))
        if i == len(atts) - 1:
            out += f"\r\n--{divider}--\r\n".encode()
    return out, minutes, {"start": start, "body": body_at, "text_len": text_len, "atts": spans}


EXCHANGE_APP = 0x48414341   # 'HACA'
E_ISOLATED, E_NO_FRIENDS = -12, -13


def exchange_to(numbers, seed):
    """makeNWC24MsgforExchange_ (Wii Menu 4.3U 0x814e9630): more than 8
    recipients are shuffled on the Mii pick's random chain, then the first 8
    go. Returns (recipients, seed after)."""
    a = list(numbers)
    if len(a) > 8:
        for k in range(len(a)):
            seed = (seed + 0x02ED47B1) * 0x032ED8B7 & 0xFFFFFFFF
            j = seed % len(a)
            a[k], a[j] = a[j], a[k]
        a = a[:8]
    return a, seed


def expected_exchange(msg_id, to, face, utc=UTC):
    """NWC24CommitMsgInternal's bytes for the exchange letter: an RCPT line
    per recipient, a folded To:, the Menu's app ID and group, no X-Wii-Cmd,
    alt name or board headers, and a us-ascii 7bit text part with no text.
    Returns (bytes, minutes, the To: field's offset and length)."""
    t = datetime.datetime.strptime(utc, "%Y-%m-%dT%H:%M:%S")
    unix = int(t.replace(tzinfo=datetime.timezone.utc).timestamp())
    minutes = (unix + 2208988800) // 60
    addr = f"w{WII:016d}{DOMAIN}"
    rcpt = [f"w{n:016d}{DOMAIN}" for n in to]
    h = f"MAIL FROM: {addr}\r\n" + "".join(f"RCPT TO: {a}\r\n" for a in rcpt) + "DATA\r\n"
    h += (f"Date: {t.day:02d} {t.strftime('%b')} {t.year} {t:%H:%M:%S} -0000\r\n"
          f"From: {addr}\r\nTo: ")
    to_at = len(h)
    h += ",\r\n ".join(rcpt)
    to_len = len(h) - to_at
    h += (f"\r\nMessage-Id: <{msg_id:05X}{WII >> 32:08X}{WII & 0xffffffff:08X}{minutes:08X}{DOMAIN}>\r\n"
          f"X-Wii-AppId: 2-{EXCHANGE_APP:08X}-0001\r\n")
    h += "X-WiiFace:" + "".join(f" {l}\r\n" for l in b64_lines(face, 42))
    h += ("MIME-Version: 1.0\r\nContent-Type: text/plain; charset=us-ascii\r\n"
          "Content-Transfer-Encoding: 7bit\r\n\r\n")
    return h.encode(), minutes, (to_at, to_len)


@hostcc.requires_cc
class MboardTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.tmp = tempfile.TemporaryDirectory()
        cls.dir = pathlib.Path(cls.tmp.name)
        cls.exe = hostcc.build("mboard_host", ["-std=c99", "-O2", "-Wall", "-Wextra", "-Werror",
                                               "-D_CRT_SECURE_NO_WARNINGS", "-DMBOARD_NO_OGC",
                                               "-I", root / "sdk/mboard", root / "tests/host/mboard_host/main.c",
                                               root / "sdk/mboard/mboard.c"])

    @classmethod
    def tearDownClass(cls):
        cls.tmp.cleanup()

    def host(self, *args):
        out = subprocess.run([str(self.exe), *map(str, args)], check=True,
                             capture_output=True, text=True).stdout.strip()
        return int(out)

    # ---- Play history -----------------------------------------------------

    def test_play_same_bytes_as_the_reference(self):
        img_c = self.dir / "cdb.vff"
        img_c.write_bytes(empty_vff())
        img_py = empty_vff()
        codes = []
        for name, tid, start, end, now in SESSIONS:
            codes.append(self.host("play", img_c, name, tid, start, end, now, WIIID.hex()))
            try:
                ref.log(img_py, name, tid, tm(start), tm(end), tm(now), WIIID)
            except SystemExit:
                pass
            self.assertEqual(bytes(img_py), img_c.read_bytes(), f"after {name}")
        # Created, added, combined (HBC twice on one day), then apps 1-8
        # bring the day to the Wii Menu's 10 titles, so apps 9-11 go to
        # its "other" time (combined); then a new day.
        self.assertEqual(codes, [2, 0, 1] + [0] * 8 + [1] * 3 + [2])
        # The first day's message, as the Wii Menu would show it.
        msg, _ = self.day_message(img_c)
        data = img_c.read_bytes()
        self.assertEqual(struct.unpack_from(">I", data, msg + 0x74)[0], 10)
        text = data[msg + 0x548:msg + 0x2000].decode("utf-16-be", "replace").split("\0")
        apps = "".join(f"App number {i:02d} with a \nlong name\n     00:{i:02d}\n\n" for i in range(1, 9))
        self.assertEqual(text[:2], ["Today's Accomplishments",
                                    "Today's Play History\n\nHomebrew Channel\n     00:13\n\n"   # 12.5 + 1.1 min
                                    "Wii64\n     00:52\n\n" + apps +
                                    "Other\n     00:30\n\n"   # apps 9-11: 9 + 10 + 11 min
                                    "Total Play Time\n     02:11"])

    def day_message(self, img):
        """The first playtimelog message in a cdb image: (its offset, its list's)."""
        data = img.read_bytes()
        msg = data.index(b"CDBFILE\x02", ref.DATA)
        return msg, msg + 0x400 + struct.unpack_from(">I", data, msg + 0x52c)[0]

    def test_play_eleventh_title_goes_to_the_others_time(self):
        """The Wii Menu's list holds 10 titles; past them it adds the time to
        the u64 at list +0x558 and shows one "other" line. Before 1.0.0 the
        library wrote titles 11 and 12 over that total and the sent-letter
        log, and refused the 13th with E_FULL."""
        img = self.dir / "cdb_11.vff"
        img.write_bytes(empty_vff())
        day = "2026-10-01T%02d:%02d:00"
        codes = [self.host("play", img, f"App {i}", f"APP{i:02d}", day % (10, 0), day % (10, i + 1),
                           day % (10, i + 1), WIIID.hex()) for i in range(12)]
        self.assertEqual(codes, [2] + [0] * 9 + [1, 1])
        data = img.read_bytes()
        msg, lst = self.day_message(img)
        self.assertEqual(struct.unpack_from(">I", data, msg + 0x74)[0], 10)
        # Apps 10 and 11 ran 11 and 12 minutes.
        self.assertEqual(struct.unpack_from(">Q", data, lst + 0x558)[0], (11 + 12) * 60 * 60750000)
        self.assertEqual(data[lst + 0x560:lst + 0x668], bytes(0x108))

    def test_play_lines_show_as_the_menu_shows_them(self):
        """The Wii Menu's create_playlog_text shows a line as at least 1 min
        and at most 23:59, and totals those; its log() files a clock past
        2035 under 2035-12-31. Before 1.0.0: 00:00, 25:00, and /2040."""
        img = self.dir / "cdb_clamp.vff"
        img.write_bytes(empty_vff())
        self.assertEqual(self.host("play", img, "Long", "LONG", "2026-10-01T00:00:00", "2026-10-02T01:00:00",
                                   "2026-10-02T01:00:01", WIIID.hex()), 2)
        self.assertEqual(self.host("play", img, "Short", "SHORT", "2026-10-02T01:10:00", "2026-10-02T01:10:30",
                                   "2026-10-02T01:10:31", WIIID.hex()), 0)
        msg, _ = self.day_message(img)
        text = img.read_bytes()[msg + 0x548:msg + 0x900].decode("utf-16-be", "replace")
        for line in ("Long\n     23:59", "Short\n     00:01", "Total Play Time\n     24:00"):
            self.assertIn(line, text)
        img.write_bytes(empty_vff())
        self.assertEqual(self.host("play", img, "Late", "LATE", "2040-05-06T11:00:00", "2040-05-06T12:00:00",
                                   "2040-05-06T12:00:01", WIIID.hex()), 2)
        v, d = ref.Vff(bytearray(img.read_bytes())), 0
        for name in (b"2035", b"11", b"31", b"12", b"00"):
            off = v.find(d, name.ljust(11))
            self.assertIsNotNone(off, name)
            d = struct.unpack_from("<H", v.img, off + 26)[0]

    def test_play_keeps_the_menus_sent_letter_log(self):
        """A rewrite keeps the whole 0x668-byte list: the Wii Menu's word at
        +4 and its sent-letter log (+0x560 to +0x667). Before 1.0.0 build()
        zeroed them."""
        img = self.dir / "cdb_sent.vff"
        img.write_bytes(empty_vff())
        name, tid, start, end, now = SESSIONS[0]
        self.assertEqual(self.host("play", img, name, tid, start, end, now, WIIID.hex()), 2)
        data = bytearray(img.read_bytes())
        _, lst = self.day_message(img)
        menu = {4: b"\x00\x00\x00\x07", 0x560: b"\x01" + "Mum".encode("utf-16-be"), 0x664: b"\x00\x00\x00\x02"}
        for at, b in menu.items():
            data[lst + at:lst + at + len(b)] = b
        img.write_bytes(data)
        name, tid, start, end, now = SESSIONS[1]
        self.assertEqual(self.host("play", img, name, tid, start, end, now, WIIID.hex()), 0)
        data = img.read_bytes()
        _, lst = self.day_message(img)
        for at, b in menu.items():
            self.assertEqual(data[lst + at:lst + at + len(b)], b, hex(at))

    def test_play_end_before_start_is_a_bad_argument(self):
        """A session that ends before it starts is the caller's mistake:
        E_ARG (before 1.0.0, E_FORMAT, which says the file is bad)."""
        img = self.dir / "cdb_arg.vff"
        img.write_bytes(empty_vff())
        self.assertEqual(self.host("play", img, "Wii64", "HBWII6", "2026-10-01T10:00:00",
                                   "2026-10-01T09:00:00", "2026-10-01T10:00:01",
                                   WIIID.hex()), E_ARG)
        self.assertEqual(img.read_bytes(), empty_vff())

    def test_play_damaged_list_offset(self):
        """A day's message whose list offset (0x52c) points outside the file
        is refused with E_FORMAT and nothing is written. 0xFFFFFBF8 + 0x400
        wraps to 0xFFFFFFF8, and before 1.0.0 the size check passed and the
        list was read 4 GiB past the buffer."""
        name, tid, start, end, now = SESSIONS[0]
        for bad in (0xFFFFFBF8, 0xFFFFFC00, 0x2000):
            with self.subTest(offset=hex(bad)):
                img = self.dir / "cdb_bad.vff"
                img.write_bytes(empty_vff())
                self.assertEqual(self.host("play", img, name, tid, start, end, now,
                                           WIIID.hex()), 2)
                data = bytearray(img.read_bytes())
                msg = data.index(b"CDBFILE\x02", ref.DATA)
                self.assertEqual(data[msg + 0x14:msg + 0x20], b"playtimelog\0")
                struct.pack_into(">I", data, msg + 0x52c, bad)
                img.write_bytes(data)
                self.assertEqual(self.host("play", img, name, tid, start, end, now,
                                           WIIID.hex()), E_FORMAT)
                self.assertEqual(img.read_bytes(), bytes(data))

    def test_hbc_playlog_state_from_1_16_6_is_refused(self):
        """HBC keeps a launched app's mboard_session in its playlog.bin
        (playtime.c's state). 2.0.0's two-line name made the session bigger;
        a 1.16.6 file (magic 'HBPL', a 40-unit name) must not be read as the
        new layout: state_get takes only its own size and magic. The struct
        is compiled here as playtime.c has it, beside the 1.16.6 one."""
        src = (root / "channel/channelapp/source/playtime.c").read_text()
        struct_src = re.search(r"typedef struct \{.*?\} state;", src, re.S).group(0)
        magic = int(re.search(r"#define STATE_MAGIC (0x[0-9a-fA-F]+)", src).group(1), 16)
        self.assertIn("n == sizeof(*st) && st->magic == STATE_MAGIC", src)
        src = hostcc.sources("mboard_state", {"state.c": (
            "#include <stdio.h>\n#include \"mboard.h\"\ntypedef uint32_t u32;\n" + struct_src +
            "\ntypedef struct { uint16_t name[40]; char id[6]; uint64_t start, end; } old_session;\n"
            "typedef struct { u32 magic, pending, wiiload; old_session app; } old_state;\n"
            "int main(void) { printf(\"%u %u\\n\", (unsigned) sizeof(state), "
            "(unsigned) sizeof(old_state)); return 0; }\n")})
        exe = hostcc.build("mboard_state", ["-std=c99", "-Wall", "-Werror", "-I", root / "sdk/mboard",
                                            src / "state.c"])
        new, old = map(int, subprocess.run([str(exe)], check=True, capture_output=True,
                                           text=True).stdout.split())
        self.assertEqual(old, 120)
        self.assertNotEqual(new, old)
        self.assertNotEqual(magic, 0x4842504C)   # 'HBPL', the 1.16.6 magic

    def run_host(self, *args, sep=None):
        """The host's output split at sep (None: any white space)."""
        out = subprocess.run([str(self.exe), *map(str, args)], check=True, capture_output=True, text=True).stdout
        return out.rstrip("\n").split(sep)

    def test_play_console_id_from_the_mac(self):
        """Issue #41: a new day's message is headed by the console ID the Wii
        Menu makes (CDBInitHashedMacAddr: SHA-1 of the wireless MAC and "uyy",
        its first 8 bytes), so the play log works on an empty cdb.vff. Before
        2.0.0 the ID came from a message already in the file, and an empty one
        was E_FORMAT. No ID (NULL) is E_ARG, with nothing written.
        MBOARD_WIIID_PAIR: a wiiid_pair.txt from tests/wii/wii_mboard.py's
        `wiiid` step (a real Wii's MAC and the ID its cdb.vff messages carry)."""
        mac = bytes.fromhex("0017ab123456")
        want = hashlib.sha1(mac + b"uyy").digest()[:8]
        self.assertEqual(self.run_host("wiiid", mac.hex()), [want.hex()])
        self.assertEqual(ref.wiiid_of_mac(mac), want)
        img = self.dir / "cdb_id.vff"
        img.write_bytes(empty_vff())
        name, tid, start, end, now = SESSIONS[0]
        self.assertEqual(self.host("play", img, name, tid, start, end, now), E_ARG)
        self.assertEqual(img.read_bytes(), empty_vff())
        self.assertEqual(self.host("play", img, name, tid, start, end, now, want.hex()), 2)
        msg, _ = self.day_message(img)
        self.assertEqual(img.read_bytes()[msg + 8:msg + 16], want)
        pair = testenv.data("MBOARD_WIIID_PAIR")
        if pair:   # never printed: a MAC and a console ID identify a Wii
            got = dict(l.split(None, 1) for l in pathlib.Path(pair).read_text().splitlines() if l.strip())
            self.assertTrue(self.run_host("wiiid", got["mac"]) == [got["wiiid"]],
                            "the Wii's cdb.vff ID is not SHA-1(MAC + \"uyy\")")

    def test_wii_number_check(self):
        """Issue #42: a Wii number passes the Wii Menu's NWC24CheckUserId
        (0x814adfac) when, unscrambled, it is a multiple of the polynomial
        0x635. Numbers made as KD makes them pass, and of the 144 one-digit
        typos of one only those Python's own inverse also passes. Before
        2.0.0 only the range was checked. MBOARD_WII_NUMBERS: a file with
        real addresses (w<16 digits>@...), each of which must pass."""
        rng = random.Random(42)
        made = [make_wii_number(rng.getrandbits(32), rng.getrandbits(5), model=rng.choice((1, 2)),
                                area=rng.getrandbits(3)) for _ in range(200)]
        self.assertEqual(self.run_host("number", *made), ["1"] * len(made))
        self.assertTrue(all(map(wii_number_ok, made)))
        typos = [int(s[:i] + d + s[i + 1:]) for s in [f"{OTHER:016d}"] for i in range(16)
                 for d in "0123456789" if d != s[i]]
        got = self.run_host("number", *typos)
        self.assertEqual(got, [str(int(wii_number_ok(n))) for n in typos])
        self.assertLess(got.count("1"), 3)
        self.assertEqual(self.run_host("number", 0, 10 ** 16, OTHER + 1, NEW + 1), ["0"] * 4)
        real = testenv.data("MBOARD_WII_NUMBERS")
        if real:   # never printed
            numbers = re.findall(r"\bw(\d{16})@", pathlib.Path(real).read_text())
            self.assertTrue(numbers)
            self.assertTrue(self.run_host("number", *numbers) == ["1"] * len(numbers),
                            "a real Wii number fails the check")

    def test_play_name_on_two_lines(self):
        """Issue #44: the Wii Menu keeps a title's name as two lines of 21
        units (create_playlog_text 0x81340dec shows line 2, at name + 42
        bytes, only when it has text). A '\\n' starts line 2; a longer name
        flows on into it; each line is cut at 21 units, never in half a
        surrogate pair. Before 2.0.0 the name was one line of up to 40 units.
        The C writer and cdb_log.py make the same bytes."""
        cases = [("Super Mario Galaxy 2 Deluxe Ed", "Super Mario Galaxy 2 \nDeluxe Ed"),
                 ("A\nB", "A\nB"),
                 ("Short", "Short"),
                 ("x" * 20 + "\U0001F600tail", "x" * 20 + "\n\U0001F600tail"),
                 ("One\n" + "y" * 30, "One\n" + "y" * 21),
                 ("z" * 50, "z" * 21 + "\n" + "z" * 21)]
        for name, shown in cases:
            with self.subTest(name=name):
                img = self.dir / "cdb_name.vff"
                img.write_bytes(empty_vff())
                py = empty_vff()
                _, tid, start, end, now = SESSIONS[0]
                self.assertEqual(self.host("play", img, "hex:" + name.encode().hex(), tid, start, end, now,
                                           WIIID.hex()), 2)
                ref.log(py, name, tid, tm(start), tm(end), tm(now),
                        WIIID)
                self.assertEqual(img.read_bytes(), bytes(py))
                msg, lst = self.day_message(img)
                data = img.read_bytes()
                self.assertEqual(ref.name_text(data[lst + 8 + 12:lst + 8 + 12 + 84]), shown)
                text = data[msg + 0x548:msg + 0x700].decode("utf-16-be", "replace")
                self.assertIn("History\n\n" + shown + "\n     00:12\n", text)

    # ---- Receive box ------------------------------------------------------

    def box(self, ctl=None, mbx=None, name="box"):
        c, m = self.dir / f"{name}.ctl", self.dir / f"{name}.mbx"
        c.write_bytes(ctl if ctl is not None else empty_ctl())
        m.write_bytes(mbx if mbx is not None else empty_mbx())
        return c, m

    def post(self, c, m, title="WiiStation", body="Played Final Fantasy VII\nfor 42 minutes.",
             utc=UTC, wii=WII, domain=DOMAIN, **opts):
        args = []
        for key in ("face", "jpeg", "board"):
            if opts.get(key) is not None:
                f = self.dir / f"part.{key}"
                f.write_bytes(opts[key])
                args.append(f"{key}={f}")
        if opts.get("reply"):
            args.append("reply=1")
        if opts.get("delay"):
            args.append(f"delay={opts['delay']}")
        if opts.get("date"):
            args.append("date=%04d-%02d-%02d" % opts["date"])
        if opts.get("to"):
            args.append(f"to={opts['to']}")
        if opts.get("isolated"):
            args.append("isolated=1")
        if opts.get("icon") is not None:
            args.append(f"icon={opts['icon']:x}")
        def utf8(text):   # bytes go as they are: UTF-8 that may be malformed
            return (text if isinstance(text, bytes) else text.encode()).hex()
        args = ["post", c, m, wii, domain, f"{APP:08x}", f"{GROUP:04x}", utc, LOCAL,
                utf8(title), utf8(body), *args]
        if not opts.get("io_counts"):
            return self.host(*args)
        r = subprocess.run([str(self.exe), *map(str, args)], check=True, capture_output=True, text=True)
        counts = r.stderr.split()   # reads N writes N
        return int(r.stdout), int(counts[1]), int(counts[3])

    def check_box(self, ctl, mbx, posts):
        """posts: [(id, title, body)] in the order they were made."""
        fat = Fat(mbx)
        self.assertEqual(mbx[FAT1:FAT1 + FAT_LEN], mbx[FAT2:FAT2 + FAT_LEN], "FAT copies differ")
        mb = [e for e in fat.entries(0) if e["short"] == b"MB         "]
        self.assertEqual(len(mb), 1)
        self.assertEqual(mb[0]["attr"], 0x10)
        files = {e["long"]: e for e in fat.entries(mb[0]["cluster"]) if e["attr"] == 0x20}
        total = 0
        for i, (msg_id, title, body) in enumerate(posts):
            name = f"r{msg_id:07d}.msg"
            self.assertIn(name, files)
            data = fat.read(files[name])
            want, minutes = expected_message(msg_id, title, body)
            # The file is zero-padded to 32 bytes; the entry has the exact length.
            self.assertEqual(data, want + bytes(-len(want) % 32))
            total += len(want)
            e = ctl[0x80 * (i + 1):0x80 * (i + 2)]
            f = struct.unpack(">8IQIIBBH5I2I8I3II", bytes(e))
            body_at = want.index(b"\r\n\r\n", want.index(b"Content-Transfer-Encoding")) + 4
            frm = want.index(b"From: ") + 6
            to = want.index(b"To: ") + 4
            ct = want.index(b"utf-16be")
            te = want.index(b"8bit")
            alen = len(f"w{WII:016d}{DOMAIN}")
            text = len(body.encode("utf-16-be"))
            self.assertEqual(f[0:8], (msg_id, 0x200329, len(want), APP, body_at, 0, 0x40001, 0))
            self.assertEqual(f[8:14], (WII, minutes, 0, 1, 0, GROUP))
            self.assertEqual(f[14:19], (frm | alen << 20, to | alen << 20, 0, ct | 9 << 20, te | 5 << 20))
            self.assertEqual(f[19:21], (body_at, text))
            self.assertEqual(f[21:29], (0, 0, 0, 0, 0, 0, 0x10000, 0x10000))
            self.assertEqual(f[29:33], (text, 0, 0x80000000, 0))
        n = len(posts)
        num, cap, tot, size, nxt, free, oldest, space = struct.unpack_from(">8I", ctl, 8)
        self.assertEqual((num, cap, tot, size), (n, 255, total, CTL_SIZE))
        self.assertEqual(nxt, posts[-1][0] + 1 if posts else 1)
        self.assertEqual(free, 0x80 * (n + 1))
        self.assertEqual(oldest, posts[0][0] if posts else 0)
        # As the VF library counts it: the last cluster is never used.
        self.assertEqual(space, (fat.free() - 1) * CL)

    def test_post(self):
        c, m = self.box()
        self.assertEqual(self.post(c, m), 0)
        posts = [(1, "WiiStation", "Played Final Fantasy VII\nfor 42 minutes.")]
        self.check_box(c.read_bytes(), m.read_bytes(), posts)
        self.assertEqual(self.post(c, m, "Wii — Station ✓", "Crash 🦊 0:07"), 0)
        posts.append((2, "Wii — Station ✓", "Crash 🦊 0:07"))
        self.check_box(c.read_bytes(), m.read_bytes(), posts)

    def test_post_makes_the_folder(self):
        c, m = self.box(mbx=empty_mbx(with_mb=False))
        self.assertEqual(self.post(c, m), 0)
        mbx = m.read_bytes()
        self.assertEqual(mbx[ROOT:ROOT + 32], lfn_entry(b"MB         ", "mb"))
        self.check_box(c.read_bytes(), mbx, [(1, "WiiStation", "Played Final Fantasy VII\nfor 42 minutes.")])

    def test_long_message_spans_clusters(self):
        c, m = self.box()
        body = ("Played for a long while. " * 40)[:1000]
        title = "A long sender name that is cut at 34 units"
        self.assertEqual(self.post(c, m, title, body + "and more"), 0)
        self.check_box(c.read_bytes(), m.read_bytes(), [(1, title[:34], body)])

    def test_malformed_utf8_and_a_pair_at_the_cap(self):
        """mboard_utf16 through a post: each malformed sequence is one U+FFFD
        (a stray continuation byte, an overlong form, a cut sequence, an
        encoded surrogate, past U+10FFFF, a byte that starts nothing), and a
        character that needs a surrogate pair with one unit left at the
        title's 34 or the body's 1000 ends the text there, not half a pair.
        Before 1.0.1 the bytes F5-FF started a 3-byte sequence, so
        F8 80 80 read as U+8000."""
        bad = (b"a\x80b\xc0\xafc\xe2\x82Ad\xed\xa0\x80e\xf4\x90\x80\x80f\xf8\x80\x80g\xf5\x80\x80h"
               b"\xff\xfei")
        want = ("a�b��c�Ad�e�f���g���h"
                "��i")
        fox = "\U0001F98A"
        c, m = self.box()
        self.assertEqual(self.post(c, m, "Wii" + fox, bad), 0)
        self.assertEqual(self.post(c, m, "T" * 33 + fox, "B" * 999 + fox), 0)
        self.assertEqual(self.post(c, m, "T" * 32 + fox, "B" * 998 + fox + "C"), 0)
        self.check_box(c.read_bytes(), m.read_bytes(),
                       [(1, "Wii" + fox, want), (2, "T" * 33, "B" * 999), (3, "T" * 32 + fox, "B" * 998 + fox)])

    def test_box_folder_grows_past_8_clusters(self):
        """/mb holds two entries a message (its long name and 8.3 name) beside
        "." and "..": 70 posts need 142 entries, 9 clusters. Before 1.0.0 a
        folder stopped at 8 clusters (128 entries) and the 64th post was
        E_FULL in a box that holds 255."""
        c, m = self.box()
        posts = [(i, "WiiStation", f"post {i}") for i in range(1, 71)]
        self.assertEqual([self.post(c, m, body=b) for _, _, b in posts], [0] * 70)
        self.check_box(c.read_bytes(), m.read_bytes(), posts)

    def test_a_failed_control_write_is_retried_in_place(self):
        """The message file is written first; if the control file never gets
        its entry, the next post takes the same id and reuses the file."""
        c, m = self.box()
        self.assertEqual(self.post(c, m, body="first"), 0)
        free_once = Fat(m.read_bytes()).free()
        c.write_bytes(empty_ctl())
        self.assertEqual(self.post(c, m, body="second try"), 0)
        self.check_box(c.read_bytes(), m.read_bytes(), [(1, "WiiStation", "second try")])
        self.assertEqual(Fat(m.read_bytes()).free(), free_once)

    def test_a_file_past_512_entries_is_found(self):
        """/mb grown to 40 clusters (640 entries) with 598 deleted entries
        (0xe5) before a live message at entries 600 and 601, as the Wii's VF
        library leaves a box after many deletions. A post that takes that
        message's id reuses its file. Before 1.0.1 a folder stopped at 512
        entries, so the file past them was not found and a second
        R0000001MSG went into a deleted slot, its old clusters still taken."""
        c, m = self.box()
        self.assertEqual(self.post(c, m, body="first"), 0)
        mbx = bytearray(m.read_bytes())
        fat = Fat(mbx)
        mb = DATA + (2 - 2) * CL
        self.assertEqual(fat.chain(2), [2])
        live = mbx[mb + 64:mb + 128]                      # the message's long and 8.3 entries
        free = [c_ for c_ in range(3, NCLUSTERS - 1) if fat.next(c_) == 0][:39]
        for a, b in zip([2] + free, free + [0xffff]):
            for f in (FAT1, FAT2):
                struct.pack_into("<H", mbx, f + 2 * a, b)
        chain = [2] + free
        self.assertEqual(Fat(mbx).chain(2), chain)

        def entry(i):
            c_ = chain[i // 16]
            return DATA + (c_ - 2) * CL + 32 * (i % 16)
        for i in range(2, 600):
            mbx[entry(i):entry(i) + 32] = b"\xe5" + bytes(31)
        mbx[entry(600):entry(600) + 32] = live[:32]
        mbx[entry(601):entry(601) + 32] = live[32:]
        m.write_bytes(mbx)
        free_before = Fat(mbx).free()
        c.write_bytes(empty_ctl())
        self.assertEqual(self.post(c, m, body="second"), 0)
        mbx = m.read_bytes()
        self.assertEqual(sum(1 for e in Fat(mbx).entries(2) if e["short"] == b"R0000001MSG"), 1)
        self.assertEqual(Fat(mbx).free(), free_before)
        self.check_box(c.read_bytes(), mbx, [(1, "WiiStation", "second")])

    def test_a_reused_file_frees_its_old_clusters(self):
        """A failed post's file reused for a smaller message gives back every
        cluster past what it needs: the same free space as one text post.
        Before 1.0.0 the chain walk stopped at need + 2, and the ~270
        clusters of a 100 KiB photo stayed taken with nothing pointing to
        them. A file entry whose first cluster is not one (0xFFF0) gets the
        new chain's first, not left pointing nowhere."""
        c, m = self.box(name="single")
        self.assertEqual(self.post(c, m, body="text"), 0)
        free_single = Fat(m.read_bytes()).free()
        c, m = self.box()
        self.assertEqual(self.post(c, m, body="photo", jpeg=JPEG + bytes(100 * 1024 - len(JPEG))), 0)
        c.write_bytes(empty_ctl())
        self.assertEqual(self.post(c, m, body="text"), 0)
        self.check_box(c.read_bytes(), m.read_bytes(), [(1, "WiiStation", "text")])
        self.assertEqual(Fat(m.read_bytes()).free(), free_single)
        # The entry's first cluster damaged: the file is written anew.
        mbx = bytearray(m.read_bytes())
        struct.pack_into("<H", mbx, mbx.index(b"R0000001MSG", DATA) + 26, 0xFFF0)
        m.write_bytes(mbx)
        c.write_bytes(empty_ctl())
        self.assertEqual(self.post(c, m, body="again"), 0)
        self.check_box(c.read_bytes(), m.read_bytes(), [(1, "WiiStation", "again")])

    def test_one_version(self):
        # MBOARD_VERSION, the README's Version line and sdk/README.md's table agree.
        version = re.search(r'#define MBOARD_VERSION "([\d.]+)"',
                            (root / "sdk/mboard/mboard.h").read_text()).group(1)
        self.assertIn(f"Version {version} (`MBOARD_VERSION`)", (root / "sdk/mboard/README.md").read_text())
        self.assertIn(f"| [mboard](mboard/README.md) | {version} |", (root / "sdk/README.md").read_text())

    # ---- The Wii half: mboard.c with libogc, on a NAND folder ---------------

    def wii(self, nand, *cmd, ahbprot=1, mac=None):
        """mboard.c without MBOARD_NO_OGC, built against a libogc stub whose
        IOS files are a folder's (tests/host/mboard_host/wii.c): (result,
        {call kind: count}, the IOS calls as [op, path, number])."""
        exe = hostcc.build("mboard_wii", ["-std=c99", "-O2", "-Wall", "-Wextra", "-Werror", "-Wno-pointer-to-int-cast",
                                          "-Wno-int-to-pointer-cast", "-D_CRT_SECURE_NO_WARNINGS", "-D_DEFAULT_SOURCE",
                                          "-I", root / "sdk/mboard", "-I", root / "tests/host/mboard_host/ogc_stub",
                                          root / "sdk/mboard/mboard.c", root / "tests/host/mboard_host/wii.c"])
        r = subprocess.run([str(exe), str(nand) if nand else "-", str(ahbprot), mac.hex() if mac else "-",
                            str(NOW_SECS), *map(str, cmd)], capture_output=True, text=True)
        if r.returncode == 77:   # macOS keeps the low 4 GiB unmapped
            self.skipTest(r.stdout.strip())
        self.assertEqual(r.returncode, 0, r.stderr[-2000:])
        out = r.stdout.split()
        return int(out[0]), dict(zip(out[1::2], map(int, out[2::2]))), [l.split() for l in r.stderr.splitlines()]

    def nand(self, name, files):
        d = self.dir / name
        shutil.rmtree(d, ignore_errors=True)
        for path, data in files.items():
            (d / path[1:]).parent.mkdir(parents=True, exist_ok=True)
            (d / path[1:]).write_bytes(data)
        return d

    def test_no_ahbprot_has_its_own_result(self):
        """mboard_log_play with AHBPROT closed, through the Wii half
        (tests/host/mboard_host/wii.c): MBOARD_E_NO_AHBPROT (-11), named so
        that the app's author knows what to add, not IOS's "permission
        denied", after one read of the AHBPROT register and nothing else: no
        MEM2_PROT read or write, no IOS, ISFS or MAC call. A bad argument is
        E_ARG before AHBPROT is read."""
        res, counts, _ = self.wii(None, "log", "WiiStation", "SLES12", 60, ahbprot=0)
        self.assertEqual((res, counts), (-11, dict(read32=1, read16=0, write16=0, ios=0, isfs=0, mac=0)))
        for name, id_ in (("", "SLES12"), ("WiiStation", "SL ES"), ("WiiStation", "SLES123")):
            with self.subTest(name=name, id=id_):
                res, counts, _ = self.wii(None, "log", name, id_, 60, ahbprot=0)
                self.assertEqual((res, counts["read32"]), (E_ARG, 0))
        self.assertEqual(self.run_host("strerror", -11, sep="\n"), ["needs AHBPROT (<ahb_access/> in meta.xml)"])

    def kd_requests(self, trace):
        return [int(t[2]) for t in trace if t[0] == "ioctl" and t[1] == "/dev/net/kd/request"]

    def test_wii_post_seeks_once_per_call(self):
        """mboard_post_msg through the Wii half, with a 130 KiB photo: the Wii
        number and domain from nwc24msg.cfg, the app from ES and ISFS, KD
        suspended (2) and resumed (3) around it, and the box's ctl and mbx
        the same bytes as mboard_post_box's on the PC. Each mboard_io call
        (ios_read, ios_write) is one IOS_Seek, then 8 KiB transfers through
        the bounce buffer, the last one shorter: as many seeks as the PC's
        mboard_io calls, and a run of clusters longer than the buffer (the
        photo) under one seek."""
        jpeg = JPEG[:-2] + bytes(130 * 1024) + b"\xff\xd9"
        part = self.dir / "wii_big.jpg"
        part.write_bytes(jpeg)
        nand = self.nand("nand_post", {NAND_CFG: nwc24_cfg(), NAND_RECV[0]: empty_ctl(),
                                       NAND_RECV[1]: empty_mbx()})
        res, _, trace = self.wii(nand, "post", "WiiStation", "Big.", f"jpeg={part}")
        self.assertEqual(res, 0)
        self.assertEqual(self.kd_requests(trace), [2, 3])
        c, m = self.box(name="pc_post")
        res, reads, writes = self.post(c, m, "WiiStation", "Big.", utc=LOCAL, jpeg=jpeg, io_counts=True)
        self.assertEqual(res, 0)
        self.assertEqual((nand / NAND_RECV[0][1:]).read_bytes(), c.read_bytes())
        self.assertEqual((nand / NAND_RECV[1][1:]).read_bytes(), m.read_bytes())
        self.check_full(c.read_bytes(), m.read_bytes(), 1, 1, "WiiStation", "Big.", jpeg=jpeg, utc=LOCAL)
        calls = io_calls(trace, NAND_RECV[1])
        kinds = [k for k, _, _ in calls]
        self.assertEqual((kinds.count("read"), kinds.count("write")), (reads, writes))
        for kind, off, lens in calls:
            self.assertTrue(lens and all(n == 8192 for n in lens[:-1]) and 0 < lens[-1] <= 8192,
                            f"{kind} at {off:#x}: {lens}")
        self.assertTrue(any(k == "write" and sum(l) > 64 * 1024 for k, _, l in calls))
        self.assertTrue(any(k == "read" and len(l) > 1 for k, _, l in calls))

    def test_wii_log_play_console_id(self):
        """Issue #41 through the Wii half, AHBPROT open: mboard_log_play takes
        the console ID from cdbwiiid.dat when it is exactly 0x28 bytes, and
        then never asks for the MAC; else (no file, or one of another size)
        mboard_wiiid of net_get_mac_address's MAC; with neither it is E_IO
        and cdb.vff is not even opened. cdb.vff ends as mboard_play_vff
        leaves it on the PC with that ID, one IOS_Seek per mboard_io call."""
        mac = bytes.fromhex("0017ab123456")
        from_mac = hashlib.sha1(mac + b"uyy").digest()[:8]
        own = bytes.fromhex("1122334455667788")
        dat = own + bytes(range(0x20))
        start = (datetime.datetime.fromisoformat(LOCAL) - datetime.timedelta(seconds=754)).isoformat()
        for label, wiiid, mac_, want in [("the file", dat, mac, own), ("the file, no MAC", dat, None, own),
                                         ("a short file", dat[:0x20], mac, from_mac),
                                         ("a long file", dat + bytes(8), mac, from_mac),
                                         ("no file", None, mac, from_mac), ("neither", None, None, None)]:
            with self.subTest(label):
                files = {NAND_CDB: empty_vff()}
                if wiiid is not None:
                    files[NAND_WIIID] = wiiid
                nand = self.nand("nand_log", files)
                res, counts, trace = self.wii(nand, "log", "WiiStation", "SLES12", 754, mac=mac_)
                cdb = nand / NAND_CDB[1:]
                self.assertEqual(counts["mac"], 0 if wiiid is not None and len(wiiid) == 0x28 else 1)
                self.assertEqual((nand / NAND_WIIID[1:]).exists(), wiiid is not None)   # never written
                if want is None:
                    self.assertEqual(res, E_IO)
                    self.assertEqual(cdb.read_bytes(), empty_vff())
                    self.assertNotIn(NAND_CDB, [t[1] for t in trace if t[0] == "open"])
                    continue
                img = self.dir / "cdb_pc.vff"
                img.write_bytes(empty_vff())
                r = subprocess.run([str(self.exe), "play", img, "WiiStation", "SLES12", start, LOCAL, LOCAL,
                                    want.hex()], check=True, capture_output=True, text=True)
                pc = r.stderr.split()   # reads N writes N
                self.assertEqual(res, int(r.stdout))
                self.assertEqual(cdb.read_bytes(), img.read_bytes())
                msg, _ = self.day_message(cdb)
                self.assertEqual(cdb.read_bytes()[msg + 8:msg + 16], want)
                kinds = [k for k, _, _ in io_calls(trace, NAND_CDB)]
                self.assertEqual((kinds.count("read"), kinds.count("write")), (int(pc[1]), int(pc[3])))

    def test_wii_send_takes_isolation_from_the_mii_database(self):
        """Issue #45 end to end through the Wii half: mboard_send_msg with a
        Mii reads RFL_DB.dat's isolation (bit 31 of the word at 0x1CEC, as
        RFLiGetIsolation), and the Mii goes local-only (byte 0x21 bit 2)
        only when it is set; a database it cannot read (none, not "RNOD",
        too short) counts as set, as the Wii Menu's does. Never a favourite
        (byte 1 bit 0). KD: suspended, resumed, then asked to send now (11).
        A post to this Wii, and a send without a Mii, never open the
        database; the post keeps the Mii as given. mboard_mii reads slot 3."""
        face = self.dir / "wii_face.bin"
        face.write_bytes(FACE)
        for label, db, opt, isolated in [("mingling", rfl_db(0x7FFFFFFF), "face=slot:3", False),
                                         ("isolated", rfl_db(0x80000000), "face=slot:3", True),
                                         ("no database", None, f"face={face}", True),
                                         ("not RNOD", rfl_db(0, magic=b"RNHD"), f"face={face}", True),
                                         ("too short", rfl_db(0, size=0x200), "face=slot:3", True)]:
            with self.subTest(label):
                ctl0, mbx0 = empty_send()
                files = {NAND_CFG: nwc24_cfg(), NAND_SEND[0]: ctl0, NAND_SEND[1]: mbx0}
                if db is not None:
                    files[NAND_RFL] = db
                nand = self.nand("nand_send", files)
                res, _, trace = self.wii(nand, "send", OTHER, "WiiStation", "Mii.", opt)
                self.assertEqual(res, 0)
                self.assertEqual(self.kd_requests(trace), [2, 3, 11])
                fat = Fat12((nand / NAND_SEND[1][1:]).read_bytes())
                mb = next(e for e in fat.entries(0) if e["short"] == b"MB         ")
                f = next(e for e in fat.entries(mb["cluster"]) if e["attr"] == 0x20)
                want, _, _ = expected_full(1, "WiiStation", "Mii.", to=OTHER, utc=LOCAL,
                                           face=sent_face(FACE, isolated=isolated))
                self.assertEqual(fat.read(f), want + bytes(-len(want) % 32))
        ctl0, mbx0 = empty_send()
        nand = self.nand("nand_send", {NAND_CFG: nwc24_cfg(), NAND_SEND[0]: ctl0, NAND_SEND[1]: mbx0,
                                       NAND_RFL: rfl_db(0x80000000)})
        res, _, trace = self.wii(nand, "send", OTHER, "WiiStation", "No Mii.")
        self.assertEqual(res, 0)
        self.assertNotIn(NAND_RFL, [t[1] for t in trace if t[0] == "open"])
        nand = self.nand("nand_post", {NAND_CFG: nwc24_cfg(), NAND_RECV[0]: empty_ctl(),
                                       NAND_RECV[1]: empty_mbx(), NAND_RFL: rfl_db(0x80000000)})
        res, _, trace = self.wii(nand, "post", "WiiStation", "Mii.", f"face={face}")
        self.assertEqual(res, 0)
        self.assertNotIn(NAND_RFL, [t[1] for t in trace if t[0] == "open"])
        self.check_full((nand / NAND_RECV[0][1:]).read_bytes(), (nand / NAND_RECV[1][1:]).read_bytes(), 1, 1,
                        "WiiStation", "Mii.", face=FACE, utc=LOCAL)

    def test_wii_exchange(self):
        """mboard_send_exchange through the Wii half: the Address Book read
        with KD suspended, the letter in the send box as mboard_exchange_box
        makes it, then KD asked to send now (11). With isolation on, KD is
        resumed and nothing is written or sent."""
        face = self.dir / "wii_xface.bin"
        face.write_bytes(FACE)
        fl = empty_fl()
        put_friend(fl, 0, OTHER, "other", confirmed=True)
        put_friend(fl, 1, LRWII, "pending")
        put_friend(fl, 4, NEW, "new", status=2)
        for label, isolation, want_res, want_kd in [("mingling", 0x7FFFFFFF, 0, [2, 3, 11]),
                                                     ("isolated", 0x80000000, E_ISOLATED, [2, 3])]:
            with self.subTest(label):
                ctl0, mbx0 = empty_send()
                nand = self.nand("nand_exch", {NAND_CFG: nwc24_cfg(), NAND_SEND[0]: ctl0,
                                               NAND_SEND[1]: mbx0, NAND_FL: fl, NAND_RFL: rfl_db(isolation)})
                res, _, trace = self.wii(nand, "exchange", f"face={face}", 5)
                self.assertEqual(res, want_res)
                self.assertEqual(self.kd_requests(trace), want_kd)
                self.assertEqual((nand / NAND_FL[1:]).read_bytes(), bytes(fl))
                ctl, mbx = (nand / NAND_SEND[0][1:]).read_bytes(), (nand / NAND_SEND[1][1:]).read_bytes()
                if want_res:
                    self.assertEqual((ctl, mbx), (bytes(ctl0), bytes(mbx0)))
                    continue
                want, _, _ = expected_exchange(1, [OTHER, NEW], sent_face(FACE), utc=LOCAL)
                self.assertEqual(self.exchange_letter(mbx), want + bytes(-len(want) % 32))
                self.assertEqual(ctl[0x80 + 0x30], 2)

    def test_strerror_names_what_happened(self):
        """MBOARD_OK is "done" for every call, not "posted"; E_ARG is any bad
        argument, not only text or an ID. HBC's play log prints these."""
        codes = range(-14, 5)   # MBOARD_E_NO_FRIENDS (-13) to MBOARD_QUEUED (3), and one past each end
        names = dict(zip(codes, self.run_host("strerror", *codes, sep="\n")))
        self.assertEqual((names[0], names[E_ARG]), ("done", "bad argument"))
        known = [names[c] for c in range(-13, 4)]
        self.assertEqual(len(set(known)), 17, known)   # one name each
        self.assertNotIn("unknown error", known)
        self.assertEqual((names[-14], names[4]), ("unknown error", "unknown error"))

    def test_refusals_change_nothing(self):
        def ctl_with(**kw):
            ctl = empty_ctl()
            where = {"magic": 0, "version": 4, "num": 8, "free": 0x1c, "space": 0x24, "next": 0x18}
            for k, v in kw.items():
                struct.pack_into(">I", ctl, where[k], v)
            return ctl

        used = empty_ctl()
        struct.pack_into(">I", used, 0x80, 7)  # the free chain's first entry is in use
        dup = empty_ctl()
        struct.pack_into(">I", dup, 0x100, 1)  # a message already has the next id
        small = bytearray(0x200000)
        small[0:16] = bytes.fromhex("56464620feff010000200000" "00200000")
        cases = [
            ("full", ctl_with(num=255), None, E_FULL),
            ("no free entry", ctl_with(free=0), None, E_FULL),
            ("no room", ctl_with(space=0x4000), None, E_FULL),
            ("magic", ctl_with(magic=0x42524b4e), None, E_FORMAT),
            ("version", ctl_with(version=3), None, E_FORMAT),
            ("chain", ctl_with(free=0x84), None, E_FORMAT),
            ("chain in use", used, None, E_FORMAT),
            ("duplicate id", dup, None, E_FORMAT),
            ("not a VFF", None, bytearray(BOX_SIZE), E_FORMAT),
            ("FAT12", None, small, E_FORMAT),
        ]
        for name, ctl, mbx, want in cases:
            with self.subTest(name):
                c, m = self.box(ctl, mbx, name="refused")
                before = (c.read_bytes(), m.read_bytes())
                self.assertEqual(self.post(c, m), want)
                self.assertEqual((c.read_bytes(), m.read_bytes()), before)
        c, m = self.box(name="refused")
        before = (c.read_bytes(), m.read_bytes())
        self.assertEqual(self.post(c, m, wii=0), E_NO_ID)
        self.assertEqual(self.post(c, m, domain="wii.com"), E_NO_ID)
        self.assertEqual(self.post(c, m, body=""), E_ARG)
        self.assertEqual((c.read_bytes(), m.read_bytes()), before)

    # ---- The full message: face, photo, board data, Reply, delay, date ----

    def check_full(self, ctl, mbx, msg_id, slot, title, body, **opts):
        want, minutes, at = expected_full(msg_id, title, body, **opts)
        fat = Fat(mbx)
        mb = next(e for e in fat.entries(0) if e["short"] == b"MB         ")
        files = {e["long"]: fat.read(e) for e in fat.entries(mb["cluster"]) if e["attr"] == 0x20}
        self.assertEqual(files[f"r{msg_id:07d}.msg"], want + bytes(-len(want) % 32))
        e = bytes(ctl[0x80 * slot:0x80 * (slot + 1)])
        f = struct.unpack(">8IQIIBBH5I2I8I3II", e)
        atts = at["atts"]
        flags = 0x200329 | (0x10000 if atts else 0) | (0x1000000 if opts.get("delay") else 0)
        if opts.get("icon"):
            flags ^= F_FOR_MENU | F_FOR_APP     # an app message
        text = len(body.encode("utf-16-be"))
        self.assertEqual(f[0:8], (msg_id, flags, len(want), APP, at["start"], 0, 0x40001, 0))
        self.assertEqual(f[8:14], (WII, minutes, minutes + 60 * opts.get("delay", 0) if opts.get("delay") else 0,
                                   1, len(atts), GROUP))
        self.assertEqual(f[19:21], (at["body"], text))
        pad = [(0, 0, 0, 0x10000)] * (2 - len(atts))
        a = atts + pad
        self.assertEqual(f[21:29], (a[0][0], a[0][1], a[1][0], a[1][1], a[0][2], a[1][2], a[0][3], a[1][3]))
        self.assertEqual(f[29:33], (text, 0, opts.get("icon") or 0x80000000, 0))
        return want

    def test_full_message(self):
        """Every option at once: the bytes the SDK writes, and a MIME
        reader gets each part back."""
        c, m = self.box()
        opts = dict(face=FACE, jpeg=JPEG, board=BOARD, delay=3, date=(2026, 10, 24))
        self.assertEqual(self.post(c, m, "WiiStation", "Played Wii Sports\nfor 5 minutes.", **opts), 0)
        want = self.check_full(c.read_bytes(), m.read_bytes(), 1, 1, "WiiStation",
                               "Played Wii Sports\nfor 5 minutes.", **opts)
        msg = email.message_from_bytes(want, policy=email.policy.compat32)
        self.assertTrue(msg.is_multipart())
        parts = msg.get_payload()
        self.assertEqual([p.get_content_type() for p in parts],
                         ["text/plain", "image/jpeg", "application/x-wii-msgboard"])
        self.assertEqual(parts[0].get_payload(decode=True).decode("utf-16-be"),
                         "Played Wii Sports\nfor 5 minutes.")
        self.assertEqual(parts[1].get_payload(decode=True), JPEG)
        self.assertEqual(parts[2].get_payload(decode=True), BOARD)
        self.assertEqual(parts[1].get_filename(), "a0000001.jpg")
        self.assertEqual(base64.b64decode("".join(msg["X-WiiFace"].split())), FACE)
        self.assertEqual(msg["X-Wii-MB-NoReply"], "-")  # no Reply button unless asked
        self.assertEqual((msg["X-Wii-MB-RegDate"], msg["X-Wii-MB-Delay"]), ("3558", "03"))
        self.check_box_header(c.read_bytes(), m.read_bytes(), [len(want)])

    def test_each_option_alone(self):
        cases = [dict(face=FACE), dict(reply=True), dict(delay=240), dict(date=(2028, 2, 29)),
                 dict(jpeg=JPEG), dict(board=BOARD),
                 dict(jpeg=bytes.fromhex("ffd8ffe0") + bytes(57 * 4 - 4))]  # a whole number of lines
        c, m = self.box()
        sizes = []
        for i, opts in enumerate(cases, 1):
            with self.subTest(opts=sorted(opts)):
                self.assertEqual(self.post(c, m, body=f"option {i}", **opts), 0)
                sizes.append(len(self.check_full(c.read_bytes(), m.read_bytes(), i, i, "WiiStation",
                                                 f"option {i}", **opts)))
        self.check_box_header(c.read_bytes(), m.read_bytes(), sizes)

    def check_box_header(self, ctl, mbx, sizes):
        num, cap, tot, size, nxt, free, oldest, space = struct.unpack_from(">8I", ctl, 8)
        self.assertEqual((num, tot, nxt, free, oldest), (len(sizes), sum(sizes), len(sizes) + 1,
                                                         0x80 * (len(sizes) + 1), 1))
        self.assertEqual(space, (Fat(mbx).free() - 1) * CL)
        self.assertEqual(mbx[FAT1:FAT1 + FAT_LEN], mbx[FAT2:FAT2 + FAT_LEN])

    def test_big_attachments(self):
        """Board data at its limit, and a photo near the SDK's total."""
        c, m = self.box()
        board = BOARD + bytes(0x1E000 - len(BOARD))
        self.assertEqual(self.post(c, m, board=board), 0)
        jpeg = JPEG + bytes(0x20000 - len(JPEG))
        self.assertEqual(self.post(c, m, body="big photo", jpeg=jpeg), 0)
        self.check_full(c.read_bytes(), m.read_bytes(), 2, 2, "WiiStation", "big photo", jpeg=jpeg)

    def test_option_refusals_change_nothing(self):
        bad_face = FACE[:0x18] + bytes(8) + FACE[0x20:]
        cases = [
            ("face with no creation ID", dict(face=bad_face), E_ARG),
            ("not a JPEG", dict(jpeg=b"\x89PNG" + bytes(100)), E_ARG),
            ("board data not U8", dict(board=b"RIFF" + bytes(100)), E_ARG),
            ("board data too big", dict(board=BOARD + bytes(0x1E000 - len(BOARD) + 1)), E_TOO_BIG),
            ("photo and board over the total",
             dict(jpeg=JPEG + bytes(0x245B0 - 0x1E000 - len(JPEG)), board=BOARD + bytes(0x1E000 - len(BOARD))),
             E_TOO_BIG),
            ("delay over 240 h", dict(delay=241), E_ARG),
            ("30 February", dict(date=(2026, 2, 30)), E_ARG),
            ("29 February, not a leap year", dict(date=(2027, 2, 29)), E_ARG),
            ("year 2036", dict(date=(2036, 1, 1)), E_ARG),
            ("month 13", dict(date=(2026, 13, 1)), E_ARG),
        ]
        for name, opts, want in cases:
            with self.subTest(name):
                c, m = self.box(name="refused")
                before = (c.read_bytes(), m.read_bytes())
                self.assertEqual(self.post(c, m, **opts), want)
                self.assertEqual((c.read_bytes(), m.read_bytes()), before)

    # ---- A channel's "New": app messages ----------------------------------

    def take(self, c, m, code, max_=8):
        """mboard_take_box: (result, [(id, from, utc, text)]); max_ -1 passes no out."""
        out = subprocess.run([str(self.exe), "take", c, m, f"{code:x}", str(max_)], check=True,
                             capture_output=True, text=True).stdout.splitlines()
        msgs = []
        for line in out[1:]:
            i, frm, utc, text = line.split()
            msgs.append((int(i), int(frm), int(utc), "" if text == "-" else bytes.fromhex(text).decode()))
        return int(out[0]), msgs

    def test_app_message(self):
        """msg.icon_new makes an app message (NWC24GetMsgType 1), the kind the
        Wii Menu 4.3U reads for a channel's "New": FOR_RECIPIENT and FOR_APP,
        no FOR_MENU, the title code at +0x78, X-Wii-AppId's type digit 1 and
        X-Wii-IconNew after the face, as NWC24CommitMsgInternal writes them;
        the rest as a letter. To another Wii, the same in the send box."""
        c, m = self.box()
        self.assertEqual(self.post(c, m, body="New from WiiStation", face=FACE, icon=LULZ), 0)
        want = self.check_full(c.read_bytes(), m.read_bytes(), 1, 1, "WiiStation", "New from WiiStation",
                               face=FACE, icon=LULZ)
        msg = email.message_from_bytes(want, policy=email.policy.compat32)
        self.assertEqual((msg["X-Wii-AppId"], msg["X-Wii-IconNew"]), (f"1-{APP:08X}-{GROUP:04X}", "4C554C5A"))
        self.assertLess(want.index(b"X-WiiFace:"), want.index(b"X-Wii-IconNew:"))
        self.assertLess(want.index(b"X-Wii-IconNew:"), want.index(b"X-Wii-MB-NoReply:"))
        ctl0, mbx0 = empty_send()
        c, m = self.box(ctl0, mbx0, name="send_app")
        self.assertEqual(self.post(c, m, body="New for you", to=OTHER, icon=LULZ), 0)
        ctl, mbx = c.read_bytes(), m.read_bytes()
        want, _, _ = expected_full(1, "WiiStation", "New for you", to=OTHER, icon=LULZ)
        fat = Fat12(mbx)
        mb = next(e for e in fat.entries(0) if e["short"] == b"MB         ")
        sent = next(e for e in fat.entries(mb["cluster"]) if e["long"] == "s0000001.msg")
        self.assertEqual(fat.read(sent), want + bytes(-len(want) % 32))
        self.assertEqual(struct.unpack_from(">2I", ctl, 0x80), (1, 0x200315))   # TO_SEND, FOR_APP
        self.assertEqual(struct.unpack_from(">I", ctl, 0x80 + 0x78)[0], LULZ)
        # 0x80000000 is the SDK's "none": refused, and nothing written.
        c, m = self.box(name="refused")
        before = (c.read_bytes(), m.read_bytes())
        self.assertEqual(self.post(c, m, icon=0x80000000), E_ARG)
        self.assertEqual((c.read_bytes(), m.read_bytes()), before)

    def test_take_leaves_a_box_as_if_never_posted(self):
        """mboard_take_box takes every readable app message for its code,
        oldest first, and only those: a letter, another code's message and
        one NWC24iIsMsgObjReadable() refuses (a flag in 0xfe000000) stay. The
        box is then as if they were never posted: the count, total, oldest
        id and free space a box with only the others has, the freed entries
        first on the free list (ClearMBCEntry), the files' long-name and 8.3
        entries marked deleted (0xe5) and their clusters free. A later post
        takes the last freed entry and still works."""
        def unreadable(c):
            ctl = bytearray(c.read_bytes())
            struct.pack_into(">I", ctl, 0x200 + 4, struct.unpack_from(">I", ctl, 0x204)[0] | 0x2000000)
            c.write_bytes(ctl)

        c, m = self.box()
        posts = [("a letter", {}), ("New 1", dict(icon=LULZ)), ("theirs", dict(icon=APP)),
                 ("unreadable", dict(icon=LULZ)), ("New 2", dict(icon=LULZ))]
        for body, opts in posts:
            self.assertEqual(self.post(c, m, body=body, **opts), 0)
        unreadable(c)   # id 4, in the entry at 0x200
        ref_c, ref_m = self.box(name="ref")
        for body, opts in posts:
            if body not in ("New 1", "New 2"):
                self.assertEqual(self.post(ref_c, ref_m, body=body, **opts), 0)
        sizes = {i: struct.unpack_from(">I", c.read_bytes(), 0x80 * i + 8)[0] for i in range(1, 6)}
        res, msgs = self.take(c, m, LULZ)
        self.assertEqual(res, 2)
        minutes = (int(datetime.datetime.fromisoformat(UTC).replace(tzinfo=datetime.timezone.utc).timestamp())
                   + 2208988800) // 60
        utc = minutes * 60 - 2208988800
        self.assertEqual(msgs, [(2, WII, utc, "New 1"), (5, WII, utc, "New 2")])
        ctl, mbx = c.read_bytes(), m.read_bytes()
        num, cap, tot, size, nxt, free, oldest, space = struct.unpack_from(">8I", ctl, 8)
        self.assertEqual((num, tot, nxt, oldest), (3, sizes[1] + sizes[3] + sizes[4], 6, 1))
        self.assertEqual(ctl[0x100:0x180], bytes(12) + struct.pack(">I", 0x300) + bytes(0x70))
        self.assertEqual(ctl[0x280:0x300], bytes(12) + struct.pack(">I", 0x100) + bytes(0x70))
        self.assertEqual(free, 0x280)
        self.assertEqual(mbx[FAT1:FAT1 + FAT_LEN], mbx[FAT2:FAT2 + FAT_LEN])
        fat = Fat(mbx)
        self.assertEqual(fat.free(), Fat(ref_m.read_bytes()).free())
        self.assertEqual(space, (fat.free() - 1) * CL)
        names = sorted(e["long"] for e in fat.entries(2) if e["attr"] == 0x20)
        self.assertEqual(names, ["r0000001.msg", "r0000003.msg", "r0000004.msg"])
        for gone in (2, 5):
            at = mbx.index(b"\xe5" + b"%07dMSG" % gone, DATA)
            self.assertEqual((mbx[at - 32], mbx[at - 32 + 11]), (0xe5, 0x0f), "its long name deleted too")
        # Nothing more for that code; the others' messages are still there.
        self.assertEqual(self.take(c, m, LULZ), (0, []))
        self.assertEqual((c.read_bytes(), m.read_bytes()), (ctl, mbx))
        self.assertEqual(self.post(c, m, body="later", icon=LULZ), 0)
        ctl = c.read_bytes()
        self.assertEqual(struct.unpack_from(">2I", ctl, 0x280), (6, 0x200325))
        self.assertEqual(struct.unpack_from(">I", ctl, 0x08)[0], 4)
        self.assertEqual(struct.unpack_from(">I", ctl, 0x1c)[0], 0x100)
        self.assertIn("r0000006.msg", [e["long"] for e in Fat(m.read_bytes()).entries(2)])
        self.assertEqual(self.take(c, m, APP), (1, [(3, WII, utc, "theirs")]))
        # Without out: deleted all the same, nothing given back.
        self.assertEqual(self.take(c, m, LULZ, -1), (1, []))
        self.assertEqual(struct.unpack_from(">I", c.read_bytes(), 0x08)[0], 2)   # the letter, the unreadable one

    def received(self, c, m, text, charset, encoding):
        """A mail from another Wii in the receive box, as KD would file it: an
        app message for LULZ posted first, then its file and its control
        entry's sender, size and text fields rewritten in place (the fields
        the SDK's reader takes the text from; that KD fills them so is not
        proven)."""
        self.assertEqual(self.post(c, m, body="x" * 400, icon=LULZ), 0)
        ctl, mbx = bytearray(c.read_bytes()), bytearray(m.read_bytes())
        msg_id = struct.unpack_from(">I", ctl, 0x18)[0] - 1
        slot = next(o for o in range(0x80, CTL_SIZE, 0x80) if struct.unpack_from(">I", ctl, o)[0] == msg_id)
        head = (f"Date: 22 Oct 2026 18:30:05 -0000\r\nFrom: w{OTHER:016d}{DOMAIN}\r\nTo: w{WII:016d}{DOMAIN}\r\n"
                f"X-Wii-AppId: 1-{APP:08X}-{GROUP:04X}\r\nX-Wii-IconNew: {LULZ:08X}\r\nMIME-Version: 1.0\r\n"
                f"Content-Type: text/plain; charset={charset}\r\nContent-Transfer-Encoding: {encoding}\r\n\r\n")
        data = head.encode() + text
        ct, te, body = data.index(charset.encode()), data.index(b"Encoding: ") + 10, len(head)
        padded = data + bytes(-len(data) % 32)
        entry = mbx.index(b"R%07dMSG" % msg_id, DATA)
        chain = Fat(mbx).chain(struct.unpack_from("<H", mbx, entry + 26)[0])
        self.assertLessEqual(len(padded), len(chain) * CL)
        padded += bytes(len(chain) * CL - len(padded))
        for i, cl in enumerate(chain):
            mbx[DATA + (cl - 2) * CL:DATA + (cl - 1) * CL] = padded[i * CL:(i + 1) * CL]
        struct.pack_into("<I", mbx, entry + 28, len(data) + (-len(data) % 32))
        old = struct.unpack_from(">I", ctl, slot + 8)[0]
        struct.pack_into(">I", ctl, slot + 8, len(data))
        struct.pack_into(">I", ctl, 0x10, struct.unpack_from(">I", ctl, 0x10)[0] - old + len(data))
        struct.pack_into(">Q", ctl, slot + 0x20, OTHER)
        struct.pack_into(">4I", ctl, slot + 0x40, ct | (len(charset) + 1) << 20,
                         te | (len(encoding) + 1) << 20, body, len(text))
        c.write_bytes(ctl)
        m.write_bytes(mbx)
        return msg_id

    def test_take_received_mail(self):
        """Text as it may arrive from another Wii: UTF-16 in base64 (as
        mboard_send_msg sends it, 57 bytes a line), us-ascii in 7bit with
        CRLF line ends (taken as "\\n"), UTF-8 in 8bit; the sender's Wii
        number from the entry. A message whose file is gone is still taken,
        with no text. After all of them the box has none left."""
        long_text = "Hi from the living room Wii ✓\n" + "and more " * 20
        raw = long_text.encode("utf-16-be")
        b64 = "".join(l + "\r\n" for l in b64_lines(raw, 57)).encode()
        c, m = self.box()
        ids = [self.received(c, m, b64, "utf-16be", "base64"),
               self.received(c, m, b"Plain\r\nline 2", "us-ascii", "7bit"),
               self.received(c, m, "Grüße 🦊".encode(), "UTF-8", "8bit")]
        self.assertEqual(self.post(c, m, body="gone soon", icon=LULZ), 0)
        mbx = bytearray(m.read_bytes())
        at = mbx.index(b"R0000004MSG", DATA)
        mbx[at] = 0xe5
        m.write_bytes(mbx)
        res, msgs = self.take(c, m, LULZ)
        self.assertEqual(res, 4)
        self.assertEqual([(i, f, t) for i, f, _, t in msgs],
                         [(ids[0], OTHER, long_text), (ids[1], OTHER, "Plain\nline 2"),
                          (ids[2], OTHER, "Grüße 🦊"), (4, WII, "")])
        ctl = c.read_bytes()
        self.assertEqual(struct.unpack_from(">3I", ctl, 8)[0::2], (0, 0))   # no message, no bytes
        self.assertEqual(struct.unpack_from(">I", ctl, 0x20)[0], 0)          # no oldest

    def test_take_refusals_change_nothing(self):
        c, m = self.box()
        self.assertEqual(self.post(c, m, body="New", icon=LULZ), 0)
        before = (c.read_bytes(), m.read_bytes())
        self.assertEqual(self.take(c, m, 0), (E_ARG, []))
        self.assertEqual(self.take(c, m, 0x80000000), (E_ARG, []))
        bad = bytearray(before[0])
        bad[0] ^= 1
        c.write_bytes(bad)
        self.assertEqual(self.take(c, m, LULZ), (E_FORMAT, []))
        c.write_bytes(before[0])
        m.write_bytes(bytearray(BOX_SIZE))
        self.assertEqual(self.take(c, m, LULZ), (E_FORMAT, []))
        self.assertEqual(c.read_bytes(), before[0])

    def test_wii_take(self):
        """mboard_app_take through the Wii half: code 0 is the title's own
        (ES: OHBC in the stub), KD suspended (2) and resumed (3) around it,
        and the box ends as mboard_take_box leaves it on the PC."""
        nand = self.nand("nand_take", {NAND_CFG: nwc24_cfg(), NAND_RECV[0]: empty_ctl(),
                                       NAND_RECV[1]: empty_mbx()})
        for opt in (f"icon={APP:x}", f"icon={LULZ:x}", f"icon={APP:x}"):
            self.assertEqual(self.wii(nand, "post", "WiiStation", "New.", opt)[0], 0)
        c, m = self.box((nand / NAND_RECV[0][1:]).read_bytes(), (nand / NAND_RECV[1][1:]).read_bytes(),
                        name="pc_take")
        res, _, trace = self.wii(nand, "take", "0")
        self.assertEqual(res, 2)
        self.assertEqual(self.kd_requests(trace), [2, 3])
        self.assertEqual(self.take(c, m, APP)[0], 2)
        self.assertEqual((nand / NAND_RECV[0][1:]).read_bytes(), c.read_bytes())
        self.assertEqual((nand / NAND_RECV[1][1:]).read_bytes(), m.read_bytes())
        self.assertEqual(self.wii(nand, "take", "80000000")[0], E_ARG)

    # ---- To another Wii: the send box ------------------------------------

    def test_send(self):
        """Two messages into a FAT12 send box: the SMTP envelope and the other
        Wii in To:, TO_SEND in the entry, both FATs packed FAT12, /mb/s*.msg."""
        ctl0, mbx0 = empty_send()
        c, m = self.box(ctl0, mbx0, name="send")
        opts = dict(face=FACE, jpeg=JPEG, board=BOARD, reply=True)
        self.assertEqual(self.post(c, m, "WiiStation", "Hello from the bench\nWii.", to=OTHER, **opts), 0)
        self.assertEqual(self.post(c, m, "WiiStation", "A second one.", to=OTHER), 0)
        ctl, mbx = c.read_bytes(), m.read_bytes()
        self.assertEqual(mbx[0x20:0x2020], mbx[0x2020:0x4020], "FAT copies differ")
        fat = Fat12(mbx)
        mb = next(e for e in fat.entries(0) if e["short"] == b"MB         ")
        files = {e["long"]: e for e in fat.entries(mb["cluster"]) if e["attr"] == 0x20}
        self.assertEqual(sorted(files), ["s0000001.msg", "s0000002.msg"])
        sizes = []
        sent = dict(opts, face=sent_face(FACE))   # as the Wii Menu sends a Mii
        for i, (body, o) in enumerate([("Hello from the bench\nWii.", sent), ("A second one.", {})], 1):
            want, minutes, at = expected_full(i, "WiiStation", body, to=OTHER, **o)
            self.assertEqual(fat.read(files[f"s{i:07d}.msg"]), want + bytes(-len(want) % 32))
            self.assertTrue(want.startswith(f"MAIL FROM: w{WII:016d}{DOMAIN}\r\nRCPT TO: "
                                            f"w{OTHER:016d}{DOMAIN}\r\nDATA\r\nDate: ".encode()))
            f = struct.unpack(">8IQIIBBH5I2I8I3II", ctl[0x80 * i:0x80 * (i + 1)])
            flags = 0x200319 | (0x10000 if at["atts"] else 0)       # TO_SEND, not TO_RECV
            self.assertEqual(f[0:5], (i, flags, len(want), APP, at["start"]))
            self.assertEqual(f[8:14], (WII, minutes, 0, 1, len(at["atts"]), GROUP))
            to_at = want.index(b"\r\nTo: ") + 6
            self.assertEqual(f[15], to_at | len(f"w{OTHER:016d}{DOMAIN}") << 20)
            te = want.index(b"base64\r\n\r\n")
            self.assertEqual(f[18], te | 7 << 20)                    # "base64"
            self.assertEqual(f[19:21], (at["body"], at["text_len"]))  # the encoded text
            self.assertEqual(f[29], len(body.encode("utf-16-be")))   # its size before encoding
            # The text survives WiiLink's server: send.go deletes every NUL
            # byte (it keeps mail as text), and receive.go makes every LF a
            # CRLF (WiiLink24/Mail-Server). Raw UTF-16 did not: its ASCII lost
            # every other byte and read back as CJK characters.
            served = want.split(b"DATA\r\n", 1)[1].replace(b"\x00", b"")
            served = served.replace(b"\n", b"\r\n").replace(b"\r\r\n", b"\r\n")
            msg = email.message_from_bytes(served, policy=email.policy.compat32)
            part = msg.get_payload()[0] if msg.is_multipart() else msg
            self.assertEqual(part.get_payload(decode=True).decode("utf-16-be"), body)
            sizes.append(len(want))
        num, cap, tot, size, nxt, free, oldest, space = struct.unpack_from(">8I", ctl, 8)
        self.assertEqual((num, cap, tot, size, nxt, free, oldest), (2, 127, sum(sizes), SEND_CTL, 3, 0x180, 1))
        self.assertEqual(space, (fat.free() - 1) * CL)
        # A message's clusters chain through the FAT12 entries and end it.
        chain = fat.chain(files["s0000001.msg"]["cluster"])
        self.assertEqual(len(chain), -(-(sizes[0] + (-sizes[0] % 32)) // CL))
        self.assertEqual(fat.next(chain[-1]), 0xfff)

    def test_sent_mii_as_the_menu_sends_it(self):
        """Issue #45: a Mii sent to another Wii goes as the Wii Menu sends one
        (RFLiSetOfficial2NWC24Msg 0x814e93d0): not a favourite (byte 1 bit 0
        cleared), and local-only (byte 0x21 bit 2) when this Wii's Miis do not
        mingle (mboard_env.isolated). A post to this Wii keeps the Mii as
        given. Before 2.0.0 a sent Mii went as stored."""
        self.assertEqual(FACE[1] & 1, 1)
        self.assertEqual(FACE[0x21] & 4, 0)
        ctl0, mbx0 = empty_send()
        c, m = self.box(ctl0, mbx0, name="sendmii")
        self.assertEqual(self.post(c, m, "WiiStation", "Mii.", to=OTHER, face=FACE, isolated=True), 0)
        fat = Fat12(m.read_bytes())
        mb = next(e for e in fat.entries(0) if e["short"] == b"MB         ")
        f = next(e for e in fat.entries(mb["cluster"]) if e["attr"] == 0x20)
        want, _, _ = expected_full(1, "WiiStation", "Mii.", to=OTHER, face=sent_face(FACE, isolated=True))
        self.assertEqual(fat.read(f), want + bytes(-len(want) % 32))
        c, m = self.box(name="postmii")
        self.assertEqual(self.post(c, m, "WiiStation", "Mii.", face=FACE, isolated=True), 0)
        self.check_full(c.read_bytes(), m.read_bytes(), 1, 1, "WiiStation", "Mii.", face=FACE)

    def test_a_big_post_writes_runs_of_clusters(self):
        """Issue #43: on the bench Wii a 140 KiB letter took 845 ms, 841 of
        them in IOS calls: 454 writes of one 512-byte cluster, each with its
        seek. A run of consecutive clusters now goes in one mboard_io write
        (and both FAT copies' changed sectors in one each), and the bytes
        are the same as before. Before 2.0.0: a write per cluster."""
        jpeg = JPEG[:-2] + bytes(130 * 1024) + b"\xff\xd9"
        c, m = self.box(name="big")
        res, reads, writes = self.post(c, m, "WiiStation", "Big.", face=FACE, jpeg=jpeg, board=BOARD,
                                       io_counts=True)
        self.assertEqual(res, 0)
        want = self.check_full(c.read_bytes(), m.read_bytes(), 1, 1, "WiiStation", "Big.",
                               face=FACE, jpeg=jpeg, board=BOARD)
        clusters = -(-len(want) // CL)
        self.assertGreater(clusters, 250)
        self.assertLess(writes, 12, f"{writes} writes for {clusters} clusters")

    def test_send_refusals(self):
        ctl0, mbx0 = empty_send()
        for name, kw, want in [("to itself", dict(to=WII), E_ARG),
                               ("a number of 17 digits", dict(to=10 ** 16), E_ARG)]:
            with self.subTest(name):
                c, m = self.box(ctl0, mbx0, name="sendref")
                before = (c.read_bytes(), m.read_bytes())
                self.assertEqual(self.post(c, m, **kw), want)
                self.assertEqual((c.read_bytes(), m.read_bytes()), before)
        # The receive box's control file is not a send box's.
        c, m = self.box(empty_ctl()[:SEND_CTL], mbx0, name="sendref")
        self.assertEqual(self.post(c, m, to=OTHER), E_FORMAT)

    # ---- The daily Mii exchange (issue #51) ---------------------------------

    def exchange(self, fl, face=FACE, seed=0x12345678, isolated=False, name="exch"):
        """Returns (result, seed after, recipients, ctl, mbx, ctl and mbx before)."""
        ctl0, mbx0 = empty_send()
        c, m = self.box(ctl0, mbx0, name=name)
        f = self.dir / f"{name}.fl"
        f.write_bytes(fl)
        fa = "-"
        if face is not None:
            fa = self.dir / f"{name}.face"
            fa.write_bytes(face)
        out = self.run_host("exchange", c, m, f, WII, DOMAIN, UTC, LOCAL, fa, seed,
                            *(["isolated=1"] if isolated else []), sep="\n")
        return (int(out[0]), int(out[1]), [int(n) for n in out[2:]], c.read_bytes(), m.read_bytes(),
                ctl0, mbx0)

    def exchange_letter(self, mbx):
        fat = Fat12(mbx)
        mb = next(e for e in fat.entries(0) if e["short"] == b"MB         ")
        files = {e["long"]: e for e in fat.entries(mb["cluster"]) if e["attr"] == 0x20}
        self.assertEqual(sorted(files), ["s0000001.msg"])
        return fat.read(files["s0000001.msg"])

    def test_exchange_letter(self):
        """The Wii Menu's exchange letter (makeNWC24MsgforExchange_ 0x814e9630,
        commitHiddenDB 0x8133ed68, NWC24CommitMsgInternal 0x814a6590): to
        every Wii whose status is confirmed (2) or whose KD bit is set, in
        slot order; not to a pending Wii or an e-mail contact; app ID HACA,
        group 0001, type 2; the Mii not favourite and free to mingle; no text."""
        fl = empty_fl()
        wiis = [make_wii_number(0x1000 + i) for i in range(5)]
        put_friend(fl, 0, wiis[0], "bit", confirmed=True)          # KD's bit
        put_friend(fl, 1, wiis[1], "status", status=2)             # the entry's status
        put_friend(fl, 2, wiis[2], "pending")
        put_email_friend(fl, 3, "someone@example.com", "mail")
        struct.pack_into(">I", fl, 0x10, struct.unpack_from(">I", fl, 0x10)[0] | 1 << 3)   # its KD bit too
        put_friend(fl, 5, wiis[4], "five", confirmed=True)
        face = bytearray(FACE)
        face[0x21] |= 4                                            # local-only: cleared
        res, seed, to, ctl, mbx, _, _ = self.exchange(fl, face=bytes(face), seed=77)
        self.assertEqual(res, 0)
        self.assertEqual(to, [wiis[0], wiis[1], wiis[4]])
        self.assertEqual(seed, 77)                                 # 8 or fewer: no shuffle
        sent = bytearray(face)
        sent[1] &= 0xFE
        sent[0x21] &= ~4 & 0xFF
        want, minutes, (to_at, to_len) = expected_exchange(1, to, bytes(sent))
        self.assertEqual(self.exchange_letter(mbx), want + bytes(-len(want) % 32))
        for h in (b"X-Wii-Cmd", b"X-Wii-AltName", b"X-Wii-MB-", b"utf-16be", b"base64\r\n\r\n"):
            self.assertNotIn(h, want)
        f = struct.unpack(">8IQIIBBH5I2I8I3II", ctl[0x80:0x100])
        self.assertEqual(f[0:5], (1, 0x200319, len(want), EXCHANGE_APP, len(want)))
        self.assertEqual(f[6], 0)                                  # no LED pattern
        self.assertEqual(f[8:14], (WII, minutes, 0, 3, 0, 1))      # 3 recipients, group 1
        self.assertEqual(f[15], to_at | to_len << 20)
        self.assertEqual(f[18], want.index(b"7bit\r\n\r\n") | 5 << 20)
        self.assertEqual(f[19:21], (len(want), 0))                 # no text
        self.assertEqual(f[29], 0)

    def test_exchange_shuffles_more_than_8(self):
        """Eleven confirmed Wiis: the Menu's shuffle on the caller's seed,
        the first 8 in the letter, and the seed carried on."""
        fl = empty_fl()
        wiis = [make_wii_number(0x2000 + i) for i in range(11)]
        for i, n in enumerate(wiis):
            put_friend(fl, i * 9, n, f"w{i}", confirmed=True)
        for seed in (0, 0x12345678, 0xFFFFFFFF):
            with self.subTest(seed=seed):
                want_to, want_seed = exchange_to(wiis, seed)
                res, after, to, ctl, mbx, _, _ = self.exchange(fl, seed=seed)
                self.assertEqual((res, after, to), (0, want_seed, want_to))
                self.assertEqual(len(set(to)), 8)
                want, _, _ = expected_exchange(1, want_to, sent_face(FACE))
                self.assertEqual(self.exchange_letter(mbx), want + bytes(-len(want) % 32))
                self.assertEqual(ctl[0x80 + 0x30], 8)

    def test_exchange_refusals_change_nothing(self):
        fl = empty_fl()
        put_friend(fl, 0, OTHER, "other", confirmed=True)
        alone = empty_fl()
        put_friend(alone, 0, OTHER, "pending")
        broken = bytearray(fl)
        broken[0:4] = b"WcFm"
        no_id = bytearray(FACE)
        no_id[0x18:0x20] = bytes(8)
        for name, kw, want in [("isolated", dict(fl=fl, isolated=True), E_ISOLATED),
                               ("no confirmed Wii", dict(fl=alone), E_NO_FRIENDS),
                               ("no face", dict(fl=fl, face=None), E_ARG),
                               ("a Mii with no creation ID", dict(fl=fl, face=bytes(no_id)), E_ARG),
                               ("a damaged Address Book", dict(fl=broken), E_FORMAT)]:
            with self.subTest(name):
                res, _, _, ctl, mbx, ctl0, mbx0 = self.exchange(name="exchref", **kw)
                self.assertEqual(res, want)
                self.assertEqual((ctl, mbx), (bytes(ctl0), bytes(mbx0)))

    # ---- The address book (nwc24fl.bin) -------------------------------------

    def fl(self, *args):
        out = subprocess.run([str(self.exe), "friends", *map(str, args)], check=True,
                             capture_output=True, text=True).stdout.split("\n")
        return int(out[0]), [l.split() for l in out[1:] if l.strip()]

    def test_address_book(self):
        """As the SDK's NWC24WriteFriendInfo, UpdateFriendInfo and
        DeleteFriendInfo leave it, byte for byte. mboard_book_parse with
        out NULL counts the contacts (2.2.1; before, it wrote through
        NULL)."""
        f = self.dir / "nwc24fl.bin"
        img = empty_fl()
        # One Wii already in it, confirmed by KD (the header's bit).
        put_friend(img, 0, LRWII, "Dev Wii", confirmed=True)
        f.write_bytes(img)
        mii = bytes.fromhex("89abcdefc0ffee00")
        self.assertEqual(self.fl(f, "add", OTHER, "Bench Wii".encode().hex(), mii.hex())[0], 1)
        want = bytearray(img)
        put_friend(want, 1, OTHER, "Bench Wii", mii_id=mii)
        struct.pack_into(">I", want, 0x3C, 1)                        # the changed flag
        self.assertEqual(f.read_bytes(), bytes(want))
        n, rows = self.fl(f, "list")
        self.assertEqual(n, 2)
        self.assertEqual(self.fl(f, "count")[0], 2)
        self.assertEqual(rows[0][:4], ["0", "1", "1", f"{LRWII:016d}"])
        self.assertEqual(rows[1], ["1", "1", "0", f"{OTHER:016d}", "Bench Wii".encode("utf-16-be").hex(), mii.hex()])
        # Nickname and Mii only; a nickname of 10 units is the most: the Wii
        # Menu's NWC24WriteFriendInfo wants a NUL within 11.
        self.assertEqual(self.fl(f, "set", 0, "Livingroom".encode().hex(), mii.hex())[0], 0)
        struct.pack_into(">24s", want, 0x360 + 8, "Livingroom".encode("utf-16-be").ljust(24, b"\0"))
        want[0x360 + 0x20:0x360 + 0x28] = mii
        self.assertEqual(f.read_bytes(), bytes(want))
        before = f.read_bytes()
        for args, err in [(("add", OTHER, "Again".encode().hex()), E_ARG),          # already there
                          (("add", 10 ** 16, "Big".encode().hex()), E_ARG),
                          (("add", NEW, "Twelve chars".encode().hex()), E_ARG),
                          (("add", NEW, "Living room".encode().hex()), E_ARG),   # 11 units
                          (("set", 0, "Living room".encode().hex()), E_ARG),
                          (("set", 5, "Nobody".encode().hex()), E_ARG),
                          # A Mii with no creation ID is no Mii (as for a post's face).
                          (("add", NEW, "NoMii".encode().hex(), "00" * 8), E_ARG),
                          # A mistyped number: NWC24CheckUserId refuses it.
                          (("add", NEW + 1, "Typo".encode().hex()), E_ARG),
                          (("set", 0, "-", "00" * 8), E_ARG),
                          (("remove", 99), E_ARG)]:
            with self.subTest(args):
                self.assertEqual(self.fl(f, *args)[0], err)
                self.assertEqual(f.read_bytes(), before)
        # Remove: the entry and its slot cleared, the count one less.
        self.assertEqual(self.fl(f, "remove", 1)[0], 0)
        want[0x360 + 0x140:0x360 + 0x280] = bytes(0x140)
        struct.pack_into(">Q", want, 0x48, 0)
        struct.pack_into(">I", want, 0x0C, 1)
        self.assertEqual(f.read_bytes(), bytes(want))
        # The book full: no slot left.
        full = empty_fl()
        for i in range(100):
            put_friend(full, i, 1000 + i, f"W{i}")
        f.write_bytes(full)
        self.assertEqual(self.fl(f, "add", NEW, "Late".encode().hex())[0], E_FULL)
        self.assertEqual(self.fl(f, "count")[0], 100)
        f.write_bytes(b"XXXX" + empty_fl()[4:])
        self.assertEqual(self.fl(f, "list")[0], E_FORMAT)
        self.assertEqual(self.fl(f, "count")[0], E_FORMAT)

    def test_address_book_email_contacts(self):
        """E-mail contacts beside Wiis: listed as type 2 with the address (cut
        at 63 bytes), skipped by add, renamed and removed by slot; the
        header's key for them is never taken for a Wii number."""
        f = self.dir / "nwc24fl.bin"
        img = empty_fl()
        short, long_ = "Friend@Example.org", "a.very.long.mailbox.name.for.testing@" + "x" * 30 + ".example.com"
        put_email_friend(img, 0, short, "Mail")
        put_friend(img, 1, LRWII, "Dev Wii")
        put_email_friend(img, 2, long_, "Long")
        f.write_bytes(img)
        n, rows = self.fl(f, "list")
        self.assertEqual(n, 3)
        self.assertEqual(rows[0], ["0", "2", "0", "0" * 16, "Mail".encode("utf-16-be").hex(), "00" * 8,
                                   short.encode().hex()])
        self.assertEqual(rows[1][:4], ["1", "1", "0", f"{LRWII:016d}"])
        self.assertEqual(len(rows[1]), 6)
        self.assertEqual(rows[2][1], "2")
        self.assertEqual(rows[2][6], long_.encode()[:63].hex())
        # A Wii goes in the first empty slot, past the e-mail contacts.
        self.assertEqual(self.fl(f, "add", OTHER, "Bench".encode().hex())[0], 3)
        want = bytearray(img)
        put_friend(want, 3, OTHER, "Bench")
        struct.pack_into(">I", want, 0x3C, 1)
        self.assertEqual(f.read_bytes(), bytes(want))
        # Rename the e-mail contact: its type, address and key stay.
        self.assertEqual(self.fl(f, "set", 0, "Mailbox".encode().hex())[0], 0)
        struct.pack_into(">24s", want, 0x360 + 8, "Mailbox".encode("utf-16-be").ljust(24, b"\0"))
        self.assertEqual(f.read_bytes(), bytes(want))
        # Remove it: the slot and its key cleared, the count one less.
        self.assertEqual(self.fl(f, "remove", 0)[0], 0)
        want[0x360:0x360 + 0x140] = bytes(0x140)
        struct.pack_into(">Q", want, 0x40, 0)
        struct.pack_into(">I", want, 0x0C, 3)
        self.assertEqual(f.read_bytes(), bytes(want))

    def test_send_fat12_entry_across_a_sector(self):
        """FAT12 packs cluster 341's entry into bytes 511 and 512 of the FAT,
        across its first two sectors. A message whose chain ends at cluster
        341 changes only that entry's second byte in sector 1 (its end mark,
        0xFFF): both sectors must reach both FAT copies, or the chain reads
        0x00F there and the message runs into free clusters."""
        ctl0, mbx0 = empty_send()

        def clusters(size):
            want = expected_full(1, "WiiStation", "big", jpeg=JPEG + bytes(size - len(JPEG)), to=OTHER)[0]
            return -(-(len(want) + (-len(want) % 32)) // CL)
        lo, hi = len(JPEG), 0x20000           # the smallest photo that takes clusters 3 to 341
        while lo < hi:
            mid = (lo + hi) // 2
            lo, hi = (mid + 1, hi) if clusters(mid) < 339 else (lo, mid)
        jpeg = JPEG + bytes(lo - len(JPEG))
        self.assertEqual(clusters(lo), 339)
        c, m = self.box(ctl0, mbx0, name="send12")
        self.assertEqual(self.post(c, m, "WiiStation", "big", to=OTHER, jpeg=jpeg), 0)
        mbx = m.read_bytes()
        self.assertEqual(mbx[0x20:0x2020], mbx[0x2020:0x4020], "FAT copies differ")
        fat = Fat12(mbx)
        mb = next(e for e in fat.entries(0) if e["short"] == b"MB         ")
        ent = next(e for e in fat.entries(mb["cluster"]) if e["long"] == "s0000001.msg")
        self.assertEqual(fat.chain(ent["cluster"]), list(range(3, 342)))
        self.assertEqual(fat.next(341), 0xfff)
        want = expected_full(1, "WiiStation", "big", jpeg=jpeg, to=OTHER)[0]
        self.assertEqual(fat.read(ent), want + bytes(-len(want) % 32))

    @testenv.needs("MBOARD_REAL_BOX")
    def test_post_into_a_real_box(self):
        real = pathlib.Path(testenv.data("MBOARD_REAL_BOX"))
        ctl0, mbx0 = (real / "wc24recv.ctl").read_bytes(), (real / "wc24recv.mbx").read_bytes()
        c, m = self.box(ctl0, mbx0, name="real")
        self.assertEqual(self.post(c, m), 0)
        ctl, mbx = c.read_bytes(), m.read_bytes()
        n0, n1 = struct.unpack_from(">I", ctl0, 8)[0], struct.unpack_from(">I", ctl, 8)[0]
        self.assertEqual(n1, n0 + 1)
        # The free space the VF library recorded before, less this message's clusters.
        used = -(-(len(expected_message(1, "WiiStation", "Played Final Fantasy VII\nfor 42 minutes.")[0])) // CL)
        self.assertEqual(struct.unpack_from(">I", ctl, 0x24)[0],
                         struct.unpack_from(">I", ctl0, 0x24)[0] - used * CL)
        self.assertEqual(ctl[0x80:struct.unpack_from(">I", ctl0, 0x1c)[0]],
                         ctl0[0x80:struct.unpack_from(">I", ctl0, 0x1c)[0]], "entries before the new one changed")
        msg_id = struct.unpack_from(">I", ctl, 0x18)[0] - 1
        fat = Fat(mbx)
        mb = next(e for e in fat.entries(0) if e["short"] == b"MB         ")
        files = {e["long"]: fat.read(e) for e in fat.entries(mb["cluster"]) if e["attr"] == 0x20}
        want = expected_message(msg_id, "WiiStation", "Played Final Fantasy VII\nfor 42 minutes.")[0]
        self.assertEqual(files[f"r{msg_id:07d}.msg"], want + bytes(-len(want) % 32))
        # Every message already there reads back unchanged.
        old = Fat(mbx0)
        mb0 = next(e for e in old.entries(0) if e["short"] == b"MB         ")
        for e in old.entries(mb0["cluster"]):
            if e["attr"] == 0x20:
                self.assertEqual(files[e["long"]], old.read(e))


if __name__ == "__main__":
    unittest.main()
