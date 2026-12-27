"""Check tools/hbc.py against a fake HBC that follows docs/devnet.md."""

import contextlib
import hashlib
import io
import json
import os
import pathlib
import socket
import struct
import sys
import tempfile
import threading
import time
import unittest
from unittest import mock
import zlib

root = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(root / "tests" / "lib"))
import testenv  # noqa: E402,F401  tools/ and every test layer on sys.path
import hbc  # noqa: E402

ENOENT, ENOTDIR, EISDIR, EINVAL, ENOTEMPTY = 2, 20, 21, 22, 90
EPERM, EACCES, ELOOP = 1, 13, 92
WII = "127.0.0.1"


def parent(path):
    head = path.rsplit("/", 1)[0]
    return head + "/" if head.endswith(":") else head


class FakeHBC:
    def __init__(self):
        self.sock = socket.socket()
        self.sock.bind(("127.0.0.1", 0))
        self.sock.listen(8)
        self.port = self.sock.getsockname()[1]
        self.lock = threading.Lock()
        self.reset()
        threading.Thread(target=self.serve, daemon=True).start()

    def reset(self):
        """Every field back to a new HBC 1.2.0 with an empty card (each test
        starts here)."""
        with self.lock:
            self._reset()

    def _reset(self):
        self.files = {}
        self.mtimes = {}       # path -> the fake Wii's file time
        self.clock = 0         # the fake Wii's clock minus the PC's (HBCS "time")
        self.old_listing = False
        self.dirs = {"sd:/"}
        self.log = None
        self.log_ports = []
        self.uploads = []
        self.upload_names = []  # HBCA: the play log's name for the next upload
        self.upload_flags = []  # HBCA's flags (protocol 6)
        self.upload_files = []  # HBCA: the receive dialog's file, after a NUL
        # Protocol 6: what HBC makes of each upload, for HBCS "upload"; None
        # acts as an older HBC that does not say.
        self.next_result = None
        self.keep_result = False  # an HBC that restarted: its counter is back at 0
        self.reset_upload = False  # reset the connection of an upload after 1000 bytes
        self.upload = None
        self.requests = []  # (op, path) of every HBCF request
        self.truncate = False
        self.tree_delete = False  # protocol 9: op E; else ENOSYS as an older HBC
        self.rm_depth = 16        # a deeper tree is refused with ELOOP
        self.rm_fail_after = None  # op E fails with EIO after this many entries
        self.agent = False  # an agent app answers instead of HBC
        self.agent_uptime_ms = 1000
        self.crash = None
        self.lastlog = None  # (why, uptime_ms, app, text) for HBCL
        self.exits = 0
        self.keys = b""
        self.no_rename = False  # an HBC or agent before op R (1.10.14)
        self.version = "1.2.0"   # what HBCV answers
        self.attrs = {}          # path -> FAT attribute bits (op A, listings)
        self.full = set()        # paths whose put fails with ENOSPC
        self.card_hash = False   # protocol 10: op H; else ENOSYS as an older HBC
        self.card = {}           # path -> what op H reads from the card instead of the file
        self.card_extra = []     # op H lines added to every reply (a file new on the card)
        self.hash_limit = None   # op H lists this many files, then "! truncated"
        self.mii_faces = (0, b"sd:/wiimenu: saved faces, bodies, pointers, keyboard, font")  # HBCM's reply
        # Protocol 11, op F: device -> [total, free as noted, free as counted, cluster];
        # None answers ENOSYS as an older HBC.
        self.space = None
        self.unmountable = {}
        self.uptime_ms = None    # HBCS "uptime_ms" (1.16.1); None as an older HBC

    def serve(self):
        while True:
            conn, (addr, _) = self.sock.accept()
            with conn, self.lock:
                try:
                    self.handle(conn, addr)
                except OSError:
                    pass

    @staticmethod
    def recv(conn, n):
        data = b""
        while len(data) < n:
            chunk = conn.recv(n - len(data))
            if not chunk:
                raise ConnectionError("client closed")
            data += chunk
        return data

    def reply(self, conn, status, payload=b""):
        conn.sendall(struct.pack(">iI", status, len(payload)) + payload)

    def letters(self, path):
        bits = self.attrs.get(path, 0)
        return "".join(c for c, b in (("r", 1), ("h", 2), ("s", 4), ("a", 0x20)) if bits & b) or "-"

    def entry(self, kind, path):
        size = len(self.files[path]) if kind == "f" else 0
        return f"{kind} {size} {self.mtimes.get(path, 0)} {self.letters(path)} {path.rsplit('/', 1)[1]}\n"

    def make_dirs(self, path):
        while path not in self.dirs:
            self.dirs.add(path)
            path = parent(path)

    def children(self, path):
        return ([("d", p) for p in sorted(self.dirs) if p != path and parent(p) == path] +
                [("f", p) for p in sorted(self.files) if parent(p) == path])

    @staticmethod
    def protected(path):
        dev, _, rest = path.lower().partition(":")
        parts = [p for p in rest.split("/") if p not in ("", ".")]
        return parts in ([], ["apps"])

    def subtree(self, path):
        return ([d for d in self.dirs if d.startswith(path + "/")],
                [f for f in self.files if f.startswith(path + "/")])

    def tree_remove(self, conn, path, flags):
        """Op E as devfile.c's file_remove() does it: flags 2 glob, 4
        recursive. Nothing is deleted unless the whole request can be."""
        glob, recursive = flags & 2, flags & 4
        head, _, last = path.rpartition("/")
        if glob and any(c in last for c in "*?"):
            head = head + "/" if head.endswith(":") else head
            if recursive and self.protected(head):
                return self.reply(conn, -EPERM)
            rx = hbc.glob_regex(last)
            targets = [p for _, p in self.children(head) if rx.fullmatch(p.rsplit("/", 1)[1])]
            if any(self.protected(t) for t in targets):
                return self.reply(conn, -EPERM)
            if not targets:
                return self.reply(conn, -ENOENT)
        else:
            targets = [path]
        entries = []
        for t in targets:
            if self.protected(t):
                return self.reply(conn, -EPERM)
            if t not in self.files and t not in self.dirs:
                return self.reply(conn, -ENOENT)
            dirs, files = self.subtree(t) if t in self.dirs else ([], [])
            if t in self.dirs and not recursive and (dirs or files):
                return self.reply(conn, -ENOTEMPTY)
            if any(d.count("/") - t.count("/") >= self.rm_depth for d in dirs):
                return self.reply(conn, -ELOOP)
            entries += files + sorted(dirs, key=lambda d: -d.count("/")) + [t]
        if any(self.attrs.get(e, 0) & 1 for e in entries):
            return self.reply(conn, -EACCES)   # read-only: kept, as op D keeps it
        for n, e in enumerate(entries):
            if self.rm_fail_after is not None and n == self.rm_fail_after:
                # An I/O error mid-delete: the reply carries done and total.
                return self.reply(conn, -5, struct.pack(">II", n, len(entries)))
            self.files.pop(e, None)
            self.dirs.discard(e)
        self.reply(conn, 0, struct.pack(">I", len(entries)))

    def hash_tree(self, conn, path):
        """Op H as devfile.c's file_hash() does it: each file's size and
        CRC-32 as the card holds it (self.card overrides the file)."""
        def line(p, rel):
            data = self.card.get(p, self.files[p])
            return f"f {len(data)} {zlib.crc32(data):08x} {rel}\n"
        if path.startswith(("carda:", "cardb:")):
            return self.reply(conn, -134)   # newlib ENOTSUP: HBC refuses the SD Gecko
        if path in self.files:
            lines = [line(path, path.rsplit("/", 1)[1])]
        elif path in self.dirs and path.partition(":/")[2]:
            dirs, files = self.subtree(path)
            n = len(path) + 1
            lines = [f"d {d[n:]}\n" for d in sorted(dirs)] + \
                    [line(f, f[n:]) for f in sorted(files)]
        else:
            return self.reply(conn, -(ENOENT if path not in self.dirs else EINVAL))
        lines += self.card_extra
        if self.hash_limit is not None:
            files = [l for l in lines if l.startswith("f ")][:self.hash_limit]
            lines = [l for l in lines if l.startswith("d ")] + files + ["! truncated\n"]
        self.reply(conn, 0, ("#hash 1\n" + "".join(lines)).encode())

    def send_log(self, text):
        addr, port = self.log.rsplit(":", 1)
        with socket.create_connection((addr, int(port)), timeout=5) as log:
            log.sendall(text)

    def handle(self, conn, addr):
        hdr = self.recv(conn, 16)
        magic = hdr[:4]
        if magic == b"HBCV":
            conn.sendall(b"1.5.0 agent\0" if self.agent else self.version.encode() + b"\0")
        elif magic == b"HBCS":
            st = {"version": "1.2.0", "proto": 2, "log": self.log, "unmountable": self.unmountable,
                  "time": int(time.time()) + self.clock}
            if self.next_result is not None:
                st.update(proto=6, upload=self.upload)
            if self.card_hash:
                st["proto"] = 10
            if self.uptime_ms is not None:
                st["uptime_ms"] = self.uptime_ms
            if self.agent:
                st = {"agent": True, "version": "1.5.0", "proto": 3, "log": self.log,
                      "app": "otherapp", "uptime_ms": self.agent_uptime_ms}
            elif self.crash is not None:
                st.update(proto=4, crash=self.crash or None,
                          lastlog={"why": self.lastlog[0], "bytes": len(self.lastlog[3])}
                          if self.lastlog else None)
            self.reply(conn, 0, json.dumps(st).encode())
        elif magic == b"HBCM":
            self.reply(conn, *self.mii_faces)
        elif magic == b"HBCX" and self.agent:
            self.reply(conn, 0)
            self.agent = False  # the app exits to HBC
            self.exits += 1
        elif magic == b"HBCK":
            n = struct.unpack(">H", hdr[4:6])[0]
            self.keys += self.recv(conn, n)
            self.reply(conn, 0)
        elif magic == b"HBCP":
            # 4x2 pixels: a red pair and a white pair on each row.
            frame = bytes([81, 90, 81, 240, 235, 128, 235, 128]) * 2
            conn.sendall(struct.pack(">iIII", 0, 8 + len(frame), 4, 2) + frame)
        elif magic == b"HBCH":
            self.reply(conn, 0, json.dumps({"System": {"Console": "Wii RVL-001(USA)"},
                                            "USB": {"057e:0305": "Device"}}).encode())
        elif magic == b"HBCC":
            self.crash = {}
            self.reply(conn, 0)
        elif magic == b"HBCL":
            if self.lastlog:
                why, up, app, text = self.lastlog
                self.reply(conn, 0, f"HBCL 1 {why} {up} {app}\n{text}".encode())
            else:
                self.reply(conn, -2)  # ENOENT
        elif magic == b"HBCN":
            port = struct.unpack(">H", hdr[4:6])[0]
            self.log_ports.append(port)
            self.log = f"{addr}:{port}" if port else None
            self.reply(conn, 0)
        elif magic == b"HBCA":
            n, flags = struct.unpack(">HH", hdr[4:8])
            name, _, file = self.recv(conn, n).decode().partition("\0")
            self.upload_names.append(name)
            self.upload_files.append(file)
            self.upload_flags.append(flags)
            self.reply(conn, 0)
        elif magic == b"HAXX":
            args_len, size, size_un = struct.unpack(">HII", hdr[6:16])
            if self.reset_upload:   # an HBC that restarts mid-upload: the connection resets
                self.recv(conn, 1000)
                conn.setsockopt(socket.SOL_SOCKET, socket.SO_LINGER, struct.pack("ii", 1, 0))
                return
            data = self.recv(conn, size)
            args = self.recv(conn, args_len)
            self.uploads.append((zlib.decompress(data) if size_un else data, args))
            if self.next_result is not None and not self.keep_result:
                seq = (self.upload or {}).get("seq", 0) + 1
                self.upload = dict(self.next_result, seq=seq, ago_ms=0)
            if self.log and b"log-me" in args:
                threading.Thread(target=self.send_log, args=(b"hello from the app\n",),
                                 daemon=True).start()
        elif magic == b"HBCF":
            op = chr(hdr[4])
            path_len, size = struct.unpack(">HI", hdr[6:12])
            path = self.recv(conn, path_len).decode()
            self.requests.append((op, path))
            if op in "pP" and path.endswith("/"):
                self.reply(conn, -EISDIR)  # refused before any data is read
                conn.shutdown(socket.SHUT_WR)
                while conn.recv(4096):
                    pass
                return
            if len(path) > 4 and path.endswith("/") and path[-2] != ":":
                path = path[:-1]
            if ".." in path or "//" in path:
                self.reply(conn, -EINVAL)
            elif op in "pP" and path in self.dirs:
                self.reply(conn, -EISDIR)
            elif op == "P":
                self.make_dirs(parent(path))
                self.files[path] = self.recv(conn, size)
                self.mtimes[path] = int(time.time()) + self.clock
                self.reply(conn, 0)
            elif op in "GgC" and path not in self.files:
                self.reply(conn, -(EISDIR if path in self.dirs and op == "C" else ENOENT))
            elif op == "G":
                self.reply(conn, 0, self.files[path])
            elif op == "C":
                data = self.files[path]
                self.reply(conn, 0, struct.pack(">II", len(data), zlib.crc32(data)))
            elif op == "p" and path in self.full:
                self.reply(conn, -28)   # ENOSPC, before any data; then read on, as HBC does
                conn.shutdown(socket.SHUT_WR)
                while conn.recv(65536):
                    pass
            elif op == "p":
                data, left = bytearray(), size
                while left:
                    raw_len, wire_len, crc = struct.unpack(">III", self.recv(conn, 12))
                    wire = self.recv(conn, wire_len)
                    raw = zlib.decompress(wire) if wire_len < raw_len else wire
                    if zlib.crc32(raw) != crc:
                        self.reply(conn, -77)  # newlib EBADMSG
                        return
                    data += raw
                    left -= raw_len
                self.make_dirs(parent(path))
                self.files[path] = bytes(data)
                self.mtimes[path] = int(time.time()) + self.clock
                self.reply(conn, 0)
            elif op == "g":
                data = self.files[path]
                conn.sendall(struct.pack(">iI", 0, len(data)))
                for frame in hbc.frames(data, level=6 if hdr[5] & 1 else 0):
                    conn.sendall(frame)
                conn.sendall(bytes(12))
            elif op == "L":
                if path not in self.dirs:
                    self.reply(conn, -(ENOTDIR if path in self.files else ENOENT))
                    return
                if self.old_listing:   # HBC 1.10.5 and older
                    lines = "".join(f"d {p.rsplit('/', 1)[1]}\n" if kind == "d" else
                                    f"f {len(self.files[p])} {p.rsplit('/', 1)[1]}\n"
                                    for kind, p in self.children(path))
                else:
                    lines = "#list 2\n" + "".join(self.entry(kind, p)
                                                   for kind, p in self.children(path))
                if self.truncate:
                    lines += "! truncated\n"
                self.reply(conn, 0, lines.encode())
            elif op == "S":
                if path in self.files or path in self.dirs:
                    kind = "f" if path in self.files else "d"
                    self.reply(conn, 0, self.entry(kind, path).encode())
                else:
                    self.reply(conn, -ENOENT)
            elif op == "F" and self.space is not None:
                sp = self.space.get(path[:-2])
                if not sp:
                    self.reply(conn, -19)   # ENODEV
                    return
                if size & 1:
                    sp[1] = sp[2]
                self.reply(conn, 0, json.dumps({"total": sp[0], "free": sp[1], "cluster": sp[3],
                                                "counted": bool(size & 1), "ms": 1}).encode())
            elif op == "D":
                if path in self.dirs and self.children(path):
                    self.reply(conn, -ENOTEMPTY)
                elif (path in self.files or path in self.dirs) and self.attrs.get(path, 0) & 1:
                    self.reply(conn, -13)   # EACCES: read-only
                elif path in self.files:
                    del self.files[path]
                    self.reply(conn, 0)
                elif path in self.dirs:
                    self.dirs.discard(path)
                    self.reply(conn, 0)
                else:
                    self.reply(conn, -ENOENT)
            elif op == "A":
                value, mask = size & 0xff, (size >> 8) & 0xff
                if mask & ~0x27 or size >> 16:
                    self.reply(conn, -EINVAL)
                elif path not in self.files and path not in self.dirs:
                    self.reply(conn, -ENOENT)
                else:
                    cur = self.attrs.get(path, 0)
                    self.attrs[path] = (cur & ~mask) | (value & mask)
                    self.reply(conn, 0, self.letters(path).encode())
            elif op == "M":
                self.make_dirs(path)
                self.reply(conn, 0)
            elif op == "E" and self.tree_delete:
                self.tree_remove(conn, path, hdr[5])
            elif op == "H" and self.card_hash:
                self.hash_tree(conn, path)
            elif op == "R" and not self.no_rename:
                self.rename(conn, path, self.recv(conn, size).decode(), hdr[5])
            elif op == "R":
                # No op R. A real old HBC leaves the destination unread (which
                # is why hbc.py asks its version first); read it here so the
                # test sees the answer, not a reset.
                self.recv(conn, size)
                self.reply(conn, -88)
            else:
                self.reply(conn, -88)  # newlib ENOSYS

    def rename(self, conn, src, dst, flags):
        """Op R as devfile.c's file_move() does it."""
        into = dst.endswith("/")
        if into and dst[-2] != ":":
            dst = dst[:-1]
        if into or (dst in self.dirs and dst.lower() != src.lower()):
            dst = dst.rstrip("/") + "/" + src.rsplit("/", 1)[1]
        is_dir = src in self.dirs
        if not is_dir and src not in self.files:
            return self.reply(conn, -ENOENT)
        if dst.split(":")[0] != src.split(":")[0]:
            return self.reply(conn, -18)   # newlib EXDEV
        if is_dir and dst.lower().startswith(src.lower() + "/"):
            return self.reply(conn, -EINVAL)
        if dst != src and (dst in self.files or dst in self.dirs):
            if not flags & 2:
                return self.reply(conn, -17)   # EEXIST
            if dst in self.dirs:
                return self.reply(conn, -EISDIR)
            if is_dir:
                return self.reply(conn, -ENOTDIR)
            if self.attrs.get(dst, 0) & 1:
                return self.reply(conn, -13)   # EACCES: read-only kept
            del self.files[dst]
        self.make_dirs(parent(dst))
        if is_dir:
            for p in [p for p in self.files if p.startswith(src + "/")]:
                self.files[dst + p[len(src):]] = self.files.pop(p)
            for p in [p for p in self.dirs if p == src or p.startswith(src + "/")]:
                self.dirs.discard(p)
                self.dirs.add(dst + p[len(src):])
        elif dst != src:
            self.files[dst] = self.files.pop(src)
        self.reply(conn, 0, dst.encode())


class HBCToolTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.fake = FakeHBC()
        hbc.PORT = cls.fake.port

    def setUp(self):
        self.fake.reset()
        hbc._no_tree_delete.clear()
        hbc._proto.clear()
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.tmp = pathlib.Path(tmp.name)
        # `run` listens for the app's log on a free port, not 4405: copies
        # running at once, or a real `hbc.py run` or bench job, may hold that.
        port = mock.patch.object(hbc, "LOG_PORT", 0)
        port.start()
        self.addCleanup(port.stop)

    def cli(self, *argv):
        out = io.StringIO()
        with contextlib.redirect_stdout(out), contextlib.redirect_stderr(io.StringIO()):
            hbc.main(["--wii", WII, *argv])
        return out.getvalue()

    def make_tree(self, base, files):
        for rel, data in files.items():
            path = pathlib.Path(base, *rel.split("/"))
            path.parent.mkdir(parents=True, exist_ok=True)
            path.write_bytes(data)

    def remote(self, prefix):
        return {k: v for k, v in self.fake.files.items() if k.startswith(prefix)}

    def test_mii_faces(self):
        self.fake.version = "1.10.20"
        self.assertEqual(self.cli("mii-faces"), "sd:/wiimenu: saved faces, bodies, pointers, keyboard, font\n")
        # A failure prints HBC's own message and exits 1.
        self.fake.mii_faces = (-13, b"Wii Menu art: needs AHBPROT (HBC's own IOS)")
        try:
            with self.assertRaises(SystemExit) as caught:
                self.cli("mii-faces")
            self.assertEqual(caught.exception.code, 1)
            self.assertEqual(hbc.mii_faces(WII), (False, "Wii Menu art: needs AHBPROT (HBC's own IOS)"))
        finally:
            self.fake.mii_faces = (0, b"sd:/wiimenu: saved faces, bodies, pointers, keyboard, font")
        # An HBC before 1.10.20 has no HBCM: refused before asking.
        self.fake.version = "1.10.19"
        with self.assertRaises(SystemExit):
            self.cli("mii-faces")

    def test_version_and_status(self):
        self.assertEqual(hbc.version(WII), "1.2.0")
        self.assertEqual(hbc.status(WII)["version"], "1.2.0")

    def test_send_exits_a_running_agent_app_first(self):
        app = self.tmp / "app.dol"
        app.write_bytes(bytes(100))
        self.fake.agent = True
        self.cli("send", str(app))
        self.assertEqual(self.fake.exits, 1)
        self.assertFalse(self.fake.agent)
        # send() returns once the data is sent; the fake records it after.
        deadline = time.monotonic() + 5
        while [args for _, args in self.fake.uploads[-1:]] != [b"app.dol\0\0"] and time.monotonic() < deadline:
            time.sleep(0.05)
        self.assertEqual([args for _, args in self.fake.uploads[-1:]], [b"app.dol\0\0"])

    def test_a_bench_job_leaves_an_older_agent_app_running(self):
        # Another workstation's app, running since before this job started.
        app = self.tmp / "app.dol"
        app.write_bytes(bytes(100))
        self.fake.agent = True
        self.fake.agent_uptime_ms = 600_000
        with mock.patch.dict(os.environ, WII_BENCH_JOB_START=str(time.time() - 30)):
            with self.assertRaisesRegex(SystemExit, "Wii busy: otherapp is running"):
                self.cli("send", str(app))
        self.assertEqual(self.fake.exits, 0)
        self.assertTrue(self.fake.agent)

    def test_a_bench_job_exits_an_agent_app_it_started(self):
        app = self.tmp / "app.dol"
        app.write_bytes(bytes(100))
        self.fake.agent = True
        self.fake.agent_uptime_ms = 5_000
        with mock.patch.dict(os.environ, WII_BENCH_JOB_START=str(time.time() - 30)):
            self.cli("send", str(app))
        self.assertEqual(self.fake.exits, 1)

    def test_exit_needs_an_agent_app(self):
        self.fake.agent = True
        self.assertEqual(self.cli("exit").strip(), "1.2.0")
        with self.assertRaisesRegex(SystemExit, "no agent app"):
            self.cli("exit")

    def test_crash_report_and_clear(self):
        self.fake.crash = {"app": "demo", "exception": 3, "name": "DSI", "pc": "80004cac",
                           "lr": "800047a8", "msr": "00009032", "cr": "20002494",
                           "ctr": "00000000", "dar": "00000010", "dsisr": "42000000",
                           "sp": "8008b160", "uptime_ms": 1002, "frames": ["80004004"]}
        out = self.cli("crash")
        self.assertIn("demo crashed after 1.0 s: DSI exception (3)", out)
        self.assertIn("dar   00000010", out)
        self.assertIn("#0   80004004", out)
        self.assertEqual(json.loads(self.cli("crash", "--json"))["pc"], "80004cac")
        self.fake.crash["reason"] = "agent crash hook faulted: pc 80bc74cc dar 00000398"
        self.assertIn("demo crashed after 1.0 s: DSI exception (3); agent crash hook faulted: "
                      "pc 80bc74cc dar 00000398", self.cli("crash"))
        self.cli("crash", "--clear")
        self.assertEqual(self.cli("crash").strip(), "no crash reported")
        self.fake.agent = True
        with self.assertRaisesRegex(SystemExit, "agent app is running"):
            self.cli("crash")

    def test_fatal_and_hang_reports(self):
        base = {"app": "demo", "exception": 0, "name": "unknown", "pc": "80004cac",
                "lr": "800047a8", "msr": "00009032", "cr": "00000000", "ctr": "00000000",
                "dar": "00000000", "dsisr": "00000000", "sp": "8008b160", "uptime_ms": 61500,
                "frames": ["80004004"]}
        self.fake.crash = dict(base, kind="fatal", code=0x81, reason="guest segfault at PC 80012345")
        self.fake.lastlog = ("fatal", 61500, "demo", "loading\nlevel 3\ndemo: fatal (129): guest segfault\n")
        out = self.cli("crash")
        # The app's own code is shown, never interpreted.
        self.assertIn("demo stopped after 61.5 s: guest segfault at PC 80012345 "
                      "(fatal, app code 129 = 0x81)", out)
        self.assertNotIn("dar", out)
        self.assertIn("  last output:\n    loading\n    level 3\n    demo: fatal (129)", out)
        self.fake.crash = dict(base, kind="hang", code=0, reason="no hbc_agent_alive() for 60 s")
        self.assertIn("demo hung after 61.5 s: no hbc_agent_alive() for 60 s", self.cli("crash"))
        self.assertNotIn("  left ", self.cli("crash"))
        # How the agent got the Wii back (HBC 1.10.18 on).
        self.fake.crash["way_out"] = "es_launch"
        self.assertIn("  left  HBC launched through ES (IOS acked every close)",
                      self.cli("crash"))
        self.fake.crash["way_out"] = "stub"
        self.assertIn("  left  through the reload stub (IOS well, ES launched no HBC title)", self.cli("crash"))
        self.fake.crash["way_out"] = "warp"   # from a newer agent: said, not dropped
        self.assertIn("  left  warp (a way out this hbc.py does not know)", self.cli("crash"))

    def test_lastlog(self):
        self.fake.crash = {}
        self.assertIn("no kept log", self.cli("lastlog"))
        self.fake.lastlog = ("exit", 4200, "demo", "hello\nbye\n")
        out = self.cli("lastlog")
        self.assertIn("-- demo (ended by exit, 4.2 s) --\nhello\nbye\n", out)
        self.assertEqual(json.loads(self.cli("lastlog", "--json"))["text"], "hello\nbye\n")

    def test_upload_names_for_the_play_log(self):
        def wait_upload(n):
            deadline = time.monotonic() + 5
            while len(self.fake.uploads) < n and time.monotonic() < deadline:
                time.sleep(0.05)

        folder = self.tmp / "apps" / "Wii64"
        folder.mkdir(parents=True)
        (folder / "boot.dol").write_bytes(bytes(64))
        (self.tmp / "netblock.elf").write_bytes(bytes(64))
        start = len(self.fake.uploads)
        self.cli("send", str(folder / "boot.dol"), "sd:/roms/Mario Kart 64.v64")
        self.cli("send", str(self.tmp / "netblock.elf"))
        self.cli("send", "--name", "WiiStation", str(folder / "boot.dol"), "--diag")
        wait_upload(start + 3)
        # The folder of a boot.dol, else the file; --name over both. The
        # app's arguments (a ROM, an option) are never the name.
        self.assertEqual(self.fake.upload_names[-3:], ["Wii64", "netblock", "WiiStation"])
        # The receive dialog shows the file, with a boot.dol's folder.
        self.assertEqual(self.fake.upload_files[-3:],
                         ["Wii64/boot.dol", "netblock.elf", "Wii64/boot.dol"])
        self.assertEqual(self.fake.uploads[-1][1], b"boot.dol\0--diag\0\0")

    def test_upload_file_metadata_respects_the_63_byte_limit(self):
        # The HBCA length counts UTF-8 bytes, including its separator NUL.
        # A 29-byte stem plus NUL plus its 33-byte filename fits exactly;
        # longer names retain the legacy name-only payload.
        for stem in ("x" * 29, "x" * 30, "é" * 14, "é" * 15):
            with self.subTest(stem=stem):
                app = self.tmp / (stem + ".dol")
                app.write_bytes(bytes(64))
                self.cli("send", str(app))
                shown = app.name if len(stem.encode()) + 1 + len(app.name.encode()) <= 63 else ""
                self.assertEqual(self.fake.upload_names[-1], stem)
                self.assertEqual(self.fake.upload_files[-1], shown)
                self.assertEqual(self.fake.upload_flags[-1], 0)

    def test_send_reports_what_hbc_made_of_the_upload(self):
        app = self.tmp / "app.dol"
        app.write_bytes(bytes(64))
        # An HBC that could not use it: send fails with HBC's message.
        self.fake.next_result = {"result": "error", "error": "not_wii_app",
                                 "text": "This is not a valid Wii application"}
        with self.assertRaises(SystemExit) as caught:
            self.cli("send", str(app))
        self.assertIn("not_wii_app", str(caught.exception.code))
        self.assertIn("not a valid Wii application", str(caught.exception.code))
        # A ZIP nobody answered for.
        self.fake.next_result = {"result": "declined", "error": None, "text": ""}
        with self.assertRaises(SystemExit) as caught:
            self.cli("send", str(app))
        self.assertIn("--yes", str(caught.exception.code))
        # --yes asks HBC to install it unasked (HBCA flag 1).
        self.fake.next_result = {"result": "installed", "error": None, "text": "myapp"}
        self.cli("send", "--yes", str(app))
        self.assertEqual(self.fake.upload_flags[-1], 1)
        # A launch is fine, and an older HBC is not asked at all.
        self.fake.next_result = {"result": "launched", "error": None, "text": ""}
        self.cli("send", str(app))
        self.assertEqual(self.fake.upload_flags[-1], 0)
        self.fake.next_result = None
        self.cli("send", str(app))

    def test_send_no_wait_does_not_wait_for_a_lost_verdict(self):
        app = self.tmp / "app.dol"
        app.write_bytes(bytes(64))
        # An app that ended and brought HBC back: it answers, but its upload
        # counter is back at 0, so the verdict never comes (60 s for send).
        self.fake.next_result = {"result": "launched", "error": None, "text": ""}
        self.fake.keep_result = True
        # It looks for the verdict for NO_WAIT_SECONDS (a short one here),
        # then gives up quietly: not at once, and not for send's 60 s.
        with mock.patch.object(hbc, "NO_WAIT_SECONDS", 0.5):
            start = time.monotonic()
            self.cli("send", "--no-wait", str(app), "arg1")
            took = time.monotonic() - start
        self.assertGreaterEqual(took, 0.5)
        self.assertLess(took, 0.5 + 4)
        self.assertEqual(self.fake.uploads[-1][1], b"app.dol\0arg1\0\0")

    def test_send_sees_a_new_hbc_by_its_uptime(self):
        app = self.tmp / "hbc.dol"
        app.write_bytes(bytes(64))
        # HBC sent itself (or an app came back): the new HBC's counter is at
        # 0 again, but its uptime is shorter than the wait: launched at once.
        self.fake.next_result = {"result": "launched", "error": None, "text": ""}
        self.fake.keep_result = True
        self.fake.uptime_ms = 0
        try:
            start = time.monotonic()
            self.cli("send", str(app))
            self.assertLess(time.monotonic() - start, 5)
        finally:
            self.fake.uptime_ms = None

    def test_send_no_wait_still_reports_an_error_hbc_gives_at_once(self):
        app = self.tmp / "app.dol"
        app.write_bytes(bytes(64))
        self.fake.next_result = {"result": "error", "error": "not_wii_app",
                                 "text": "This is not a valid Wii application"}
        with self.assertRaises(SystemExit) as caught:
            self.cli("send", "--no-wait", str(app))
        self.assertIn("not_wii_app", str(caught.exception.code))
        self.fake.next_result = {"result": "launched", "error": None, "text": ""}
        self.cli("send", "--no-wait", str(app))

    def test_send_no_wait_is_for_send_only(self):
        with self.assertRaisesRegex(SystemExit, "unknown option"):
            self.cli("ls", "--no-wait", "sd:/")

    def test_quick_outcome_calls_a_silent_hbc_launched(self):
        with mock.patch.object(hbc, "request", side_effect=OSError("gone")):
            self.assertEqual(hbc.upload_outcome(WII, 0, 8, quick=True), {"result": "launched"})

    def test_hw_prints_the_info_pages(self):
        out = self.cli("hw")
        self.assertIn("System\n  Console          Wii RVL-001(USA)", out)
        self.assertIn("USB\n  057e:0305        Device", out)

    def test_key_sends_presses(self):
        self.fake.keys = b""
        self.cli("key", "hrra")
        self.assertEqual(self.fake.keys, b"hrra")
        with self.assertRaisesRegex(SystemExit, "keys are"):
            self.cli("key", "x")

    def test_screen_writes_png(self):
        out = self.tmp / "tv.png"
        self.assertIn("4x2", self.cli("screen", str(out)))
        png = out.read_bytes()
        self.assertEqual(png[:8], b"\x89PNG\r\n\x1a\n")
        self.assertEqual(struct.unpack(">II", png[16:24]), (4, 2))
        raw = zlib.decompress(png[png.index(b"IDAT") + 4:png.index(b"IEND") - 8])
        self.assertEqual(raw[0], 0)                 # filter byte, then RGB
        self.assertGreater(raw[1], 200)             # red
        self.assertLess(raw[3], 60)
        self.assertEqual(tuple(raw[7:10]), (255, 255, 255))

    def test_help(self):
        out = io.StringIO()
        with contextlib.redirect_stdout(out):
            hbc.main([])
        self.assertIn("Common tasks", out.getvalue())
        self.assertIn("hbc.py help COMMAND", out.getvalue())
        out = io.StringIO()
        with contextlib.redirect_stdout(out):
            hbc.main(["help", "sync"])
        self.assertTrue(out.getvalue().startswith("hbc.py sync [--delete] [--checksum] [--no-verify] LOCAL PATH"))
        for name in ("status", "run", "get", "put", "key", "screen", "crash"):
            self.assertIn(name, hbc.COMMAND_HELP)
        with contextlib.redirect_stdout(io.StringIO()), self.assertRaises(SystemExit) as exc:
            hbc.main(["frob"])
        self.assertEqual(exc.exception.code, 2)

    def test_agent_versions(self):
        self.assertTrue(hbc.is_agent("1.5.0 agent"))
        self.assertFalse(hbc.is_agent("1.5.0"))

    def test_file_round_trip(self):
        data = bytes(range(256)) * 300
        hbc.file_request(WII, "P", "sd:/apps/x/data.bin", len(data), data)
        self.assertEqual(hbc.file_request(WII, "G", "sd:/apps/x/data.bin"), data)
        listing = hbc.file_request(WII, "L", "sd:/apps/x").decode()
        self.assertTrue(listing.startswith("#list 2\n"))
        self.assertRegex(listing, rf"\nf {len(data)} \d+ - data.bin\n")
        e = hbc.stat_remote(WII, "sd:/apps/x/data.bin")
        self.assertEqual((e["type"], e["size"], e["readonly"], e["name"]),
                         ("f", len(data), False, "data.bin"))
        self.assertEqual(hbc.checksum(WII, "sd:/apps/x/data.bin"), (len(data), zlib.crc32(data)))
        hbc.file_request(WII, "D", "sd:/apps/x/data.bin")
        with self.assertRaisesRegex(hbc.HBCError, "ENOENT"):
            hbc.file_request(WII, "G", "sd:/apps/x/data.bin")
        with self.assertRaisesRegex(hbc.HBCError, "EINVAL"):
            hbc.file_request(WII, "L", "sd:/../x")
        with self.assertRaises(hbc.HBCError) as cm:
            hbc.checksum(WII, "sd:/apps/x")
        self.assertEqual(cm.exception.code, EISDIR)

    def test_framed_round_trip(self):
        seen = []
        for data in (b"", b"a", bytes(200_000), bytes(range(256)) * 700):
            hbc.put_file(WII, "sd:/f.bin", data, progress=lambda d, t: seen.append((d, t)))
            self.assertEqual(self.fake.files["sd:/f.bin"], data)
            self.assertEqual(hbc.get_file(WII, "sd:/f.bin"), data)
        self.assertEqual(seen[-1], (179_200, 179_200))
        got = []
        hbc.get_file(WII, "sd:/f.bin", progress=lambda d, t: got.append(d))
        self.assertEqual(got, [65536, 131072, 179_200])

    def test_frames_compress_only_when_smaller(self):
        zeros = list(hbc.frames(bytes(70_000)))
        self.assertEqual(len(zeros), 2)
        raw_len, wire_len, _ = struct.unpack(">III", zeros[0][:12])
        self.assertEqual(raw_len, 65536)
        self.assertLess(wire_len, 1000)
        noise = list(hbc.frames(bytes((i * 7919) & 0xff ^ (i >> 8) for i in range(4096))))
        raw_len, wire_len, _ = struct.unpack(">III", noise[0][:12])
        self.assertLessEqual(wire_len, raw_len)

    def test_progress_only_on_a_tty(self):
        class Tty(io.StringIO):
            def isatty(self):
                return True

        stream = Tty()
        progress = hbc.Progress("x", stream)
        progress(1000, 1000)  # below the threshold
        progress(hbc.PROGRESS_MIN, hbc.PROGRESS_MIN)
        self.assertRegex(stream.getvalue(), r"^\rx: 100% +[\d.]+ MB/s\n$")
        quiet = io.StringIO()
        hbc.Progress("x", quiet)(hbc.PROGRESS_MIN, hbc.PROGRESS_MIN)
        self.assertEqual(quiet.getvalue(), "")

    def test_send_compresses_and_terminates_arguments(self):
        start = len(self.fake.uploads)
        app = self.tmp / "app.dol"
        app.write_bytes(bytes(4096))
        hbc.send(WII, str(app), ["a", "b c"])
        zipped = self.tmp / "app.zip"
        zipped.write_bytes(bytes(4096))
        hbc.send(WII, str(zipped), [])
        for _ in range(100):
            if len(self.fake.uploads) >= start + 2:
                break
            threading.Event().wait(0.05)
        (data, args), (zdata, zargs) = self.fake.uploads[-2:]
        self.assertEqual(data, bytes(4096))
        self.assertEqual(args, b"app.dol\0a\0b c\0\0")
        self.assertEqual(zdata, bytes(4096))  # ZIPs are sent as they are
        self.assertEqual(zargs, b"app.zip\0\0")

    def test_log_registration(self):
        server = hbc.LogServer(0)
        server.register(WII)
        self.assertTrue(hbc.status(WII)["log"].endswith(f":{server.port}"))
        server.unregister(WII)
        self.assertIsNone(hbc.status(WII)["log"])
        with self.assertRaises(OSError):
            hbc.LogServer(server.port)  # a second listener cannot share the port
        server.close()

    def test_run_prints_log_and_unregisters(self):
        app = self.tmp / "app.dol"
        app.write_bytes(bytes(1024))
        out = self.cli("run", str(app), "log-me", "-v")
        self.assertIn("hello from the app", out)
        self.assertEqual(self.fake.uploads[-1][1], b"app.dol\0log-me\0-v\0\0")
        self.assertEqual(self.fake.log_ports[-1], 0)
        self.assertIsNone(self.fake.log)

    def test_run_says_where_a_reset_upload_stopped(self):
        app = self.tmp / "app.dol"
        app.write_bytes(os.urandom(8 << 20))   # incompressible: more than the socket buffers hold
        self.fake.reset_upload = True
        with self.assertRaises(SystemExit) as caught:
            self.cli("run", str(app))
        msg = str(caught.exception)
        self.assertEqual(caught.exception.code, msg)   # a message: exit status 1
        self.assertRegex(msg, r"^hbc\.py: run failed while uploading \(stopped at \d+ of \d+ bytes\): "
                              r"\w+Error: ")
        self.assertEqual(self.fake.log_ports[-1], 0)

    def test_run_names_the_timeout_stage(self):
        app = self.tmp / "app.dol"
        app.write_bytes(bytes(1024))
        with self.assertRaisesRegex(SystemExit, "run failed while waiting for the app's log: HBCError"):
            self.cli("--timeout", "0.2", "run", str(app))

    def test_run_unregisters_on_timeout(self):
        app = self.tmp / "app.dol"
        app.write_bytes(bytes(1024))
        with self.assertRaisesRegex(SystemExit, "did not close its log"):
            self.cli("--timeout", "0.2", "run", str(app))
        self.assertNotEqual(self.fake.log_ports[-2], 0)
        self.assertEqual(self.fake.log_ports[-1], 0)

    def test_df(self):
        """Every drive there is; a named one that cannot say its size fails."""
        self.fake.space = {"sd": [10**9, 2000, 1000, 500], "usb": [10**6, 0, 0, 500]}
        out = self.cli("df")
        self.assertEqual(out.splitlines(), [
            "sd:    1000000000 bytes total, 2000 free (1.00 GB, 2.00 KB free)",
            "usb:   1000000 bytes total, 0 free (1.00 MB, 0 bytes free)"])
        self.assertIn("1000 free (1.00 GB, 1.00 KB free, counted)", self.cli("df", "sd:/", "--count"))
        self.assertEqual(json.loads(self.cli("df", "--json", "usb"))["usb"]["cluster"], 500)
        self.fake.unmountable = {"usb2": "MBR types 07 (NTFS/exFAT)"}
        self.assertIn("usb2:  a drive is in, but it has no FAT volume to read (MBR types 07 (NTFS/exFAT))",
                      self.cli("df"))
        for args in (["usb2"], ["sd", "usb2"]):
            with self.assertRaises(SystemExit) as stop:
                self.cli("df", *args)
            self.assertEqual(stop.exception.code, 1)
        with self.assertRaisesRegex(SystemExit, "takes a device"):
            self.cli("df", "sd:/apps")
        self.fake.space = {}
        self.fake.unmountable = {}
        with self.assertRaises(SystemExit):
            self.cli("df")   # no drive at all
        self.fake.space = None   # an older HBC
        self.assertIn("update it", hbc.df(WII, ["sd"])[0][0][2])

    def test_stat_of_a_device_root(self):
        self.assertIn("folder sd:/", self.cli("stat", "sd:/"))
        self.assertEqual(hbc.stat_remote(WII, "sd:/")["name"], "sd:/")

    def test_no_room_writes_nothing(self):
        """sync and put refuse before the first folder or file; a noted free
        space that is too low is counted before it is believed."""
        src = self.tmp / "game"
        self.make_tree(src, {"disc/a.cue": b"cue", "disc/a.bin": b"b" * 4000})
        one = src / "disc" / "a.bin"
        self.fake.space = {"sd": [10**6, 4500, 4500, 500]}   # 1 + 8 clusters, 2 folders, 1 kept over
        for args in (["sync", str(src), "sd:/iso"], ["put", "-r", str(src), "sd:/iso"]):
            with self.assertRaisesRegex(SystemExit, "sd: not enough room: 2 file.*nothing was written"):
                self.cli(*args)
        self.fake.space["sd"][1:3] = [4000, 4000]
        with self.assertRaisesRegex(SystemExit, "not enough room"):
            self.cli("put", str(one), "sd:/a.bin")
        self.assertEqual((self.fake.files, self.fake.dirs), ({}, {"sd:/"}))
        self.fake.space["sd"][1:3] = [0, 6000]   # noted full, but it is not
        self.cli("sync", str(src), "sd:/iso")
        self.assertEqual(len(self.fake.files), 2)
        # Full now: nothing to do is no reason to refuse.
        self.fake.space["sd"][1:3] = [0, 0]
        self.cli("sync", str(src), "sd:/iso")

    def test_room_counts_what_goes(self):
        """A replaced file's room comes back after it, a deleted one's before."""
        self.fake.space = {"sd": [10**6, 2000, 2000, 500]}
        room = lambda *args, **kw: hbc.check_room(WII, "sd:/x", *args, **kw)  # noqa: E731
        room([(1500, 1500), (1500, 0)])
        with self.assertRaisesRegex(hbc.HBCError, "500 bytes short"):
            room([(1500, 0), (500, 0)])
        room([(1500, 0), (500, 0)], freed=[1])
        with self.assertRaises(hbc.HBCError):
            room([(1500, 0)], dirs=1)
        self.fake.space = None
        room([(10**9, 0)])   # an older HBC: its own refusal stands

    def test_put_to_directory_appends_basename(self):
        local = self.tmp / "boot.dol"
        local.write_bytes(b"dol")
        self.cli("put", str(local), "sd:/apps/slash/")
        self.assertEqual(self.fake.files["sd:/apps/slash/boot.dol"], b"dol")
        with self.assertRaisesRegex(hbc.HBCError, "EISDIR"):
            hbc.put_file(WII, "sd:/apps/slash/", b"x")  # the Wii refuses it
        with self.assertRaisesRegex(SystemExit, "is a directory; use put -r"):
            self.cli("put", str(self.tmp), "sd:/apps/slash")
        with self.assertRaisesRegex(SystemExit, "is a directory; use get -r"):
            self.cli("get", "sd:/apps/slash", str(self.tmp / "x"))

    def test_recursive_put_get_round_trip(self):
        tree = {"boot.dol": b"a" * 100, "meta.xml": b"<app/>",
                "data/one.bin": bytes(300_000), "data/deep/two.bin": b"2"}
        src = self.tmp / "src"
        self.make_tree(src, tree)
        (src / "empty").mkdir()
        self.cli("put", "-r", str(src), "sd:/apps/tree")
        self.assertEqual(self.remote("sd:/apps/tree/"),
                         {f"sd:/apps/tree/{k}": v for k, v in tree.items()})
        self.assertIn("sd:/apps/tree/empty", self.fake.dirs)
        self.cli("get", "-r", "sd:/apps/tree", str(self.tmp / "dst"))
        for rel, data in tree.items():
            self.assertEqual((self.tmp / "dst" / rel).read_bytes(), data)
        self.assertTrue((self.tmp / "dst" / "empty").is_dir())
        self.cli("put", "--recursive", str(src), "sd:/apps/")
        self.assertIn("sd:/apps/src/data/deep/two.bin", self.fake.files)

    def test_recursive_rm_deletes_bottom_up(self):
        self.make_tree(self.tmp, {"a.txt": b"a", "sub/b.txt": b"b", "sub/deeper/c.txt": b"c"})
        hbc.put_tree(WII, str(self.tmp), "sd:/apps/gone", out=lambda _: None)
        start = len(self.fake.requests)
        self.cli("rm", "-r", "sd:/apps/gone/")
        deletes = [p for op, p in self.fake.requests[start:] if op == "D"]
        self.assertEqual(deletes[-3:], ["sd:/apps/gone/sub/deeper", "sd:/apps/gone/sub",
                                        "sd:/apps/gone"])
        self.assertEqual(set(deletes[:3]), {"sd:/apps/gone/a.txt", "sd:/apps/gone/sub/b.txt",
                                            "sd:/apps/gone/sub/deeper/c.txt"})
        self.assertFalse(self.remote("sd:/apps/gone"))
        self.assertNotIn("sd:/apps/gone", self.fake.dirs)

    def test_recursive_rm_refuses_roots_and_apps(self):
        start = len(self.fake.requests)
        for path in ("sd:/", "sd:", "SD:/", "usb:/", "carda:", "cardb:/", "sd:/apps",
                     "sd:/apps/", "SD:/Apps//", "usb:/./apps"):
            with self.assertRaisesRegex(SystemExit, "refusing"):
                self.cli("rm", "-r", path)
        with self.assertRaisesRegex(SystemExit, "refusing"):
            self.cli("sync", "--delete", str(self.tmp), "sd:/apps/")
        self.assertEqual(self.fake.requests[start:], [])
        self.assertFalse(hbc.protected("sd:/apps/myapp"))

    def test_errors_name_the_path(self):
        with self.assertRaisesRegex(SystemExit, "sd:/nosuch: Wii returned ENOENT"):
            self.cli("ls", "sd:/nosuch")
        missing = str(self.tmp / "nosuch.bin")
        with self.assertRaisesRegex(SystemExit, "nosuch.bin: no such file or folder on this PC"):
            self.cli("put", missing, "sd:/x.bin")

    def test_order_sets_and_shows_sort_ids(self):
        meta = b'<?xml version="1.0"?>\n<app version="1">\n\t<name>Beta</name>\n</app>\n'
        hbc.put_file(WII, "sd:/ordertest/beta/meta.xml", meta)
        hbc.put_file(WII, "sd:/ordertest/beta/boot.dol", b"b")
        hbc.put_file(WII, "sd:/ordertest/alpha/boot.dol", b"a")
        hbc.put_file(WII, "sd:/ordertest/gamma/boot.dol", b"g")
        self.cli("order", "sd:/ordertest", "gamma", "beta")
        self.assertEqual(self.fake.files["sd:/ordertest/beta/meta.xml"],
                         meta.replace(b"</app>", b"\t<sort_id>20</sort_id>\n</app>"))
        self.assertEqual(hbc.meta_sort_id(self.fake.files["sd:/ordertest/gamma/meta.xml"]), 10)
        self.assertNotIn("sd:/ordertest/alpha/meta.xml", self.fake.files)
        rows = json.loads(self.cli("--json", "order", "sd:/ordertest"))
        self.assertEqual([(r["sort_id"], r["folder"]) for r in rows],
                         [(10, "gamma"), (20, "beta"), (None, "alpha")])
        self.cli("order", "--clear", "sd:/ordertest")
        self.assertEqual(self.fake.files["sd:/ordertest/beta/meta.xml"], meta)
        with self.assertRaises(SystemExit):
            self.cli("order", "sd:/ordertest", "nosuch")

    def test_sync_by_date_reads_nothing(self):
        src = self.tmp / "dated"
        self.make_tree(src, {"big.img": b"x" * 5000, "small.txt": b"hi"})
        quiet = lambda _: None  # noqa: E731
        old = time.time() - 3600
        for f in src.iterdir():
            os.utime(f, (old, old))   # changed an hour ago, before the upload
        self.fake.clock = -7200   # a Wii two hours behind (another zone): no matter
        try:
            hbc.sync(WII, str(src), "sd:/apps/dated", out=quiet)
            start = len(self.fake.requests)
            self.assertEqual(hbc.sync(WII, str(src), "sd:/apps/dated", out=quiet), (0, 2, 0, 0))
            self.assertNotIn("C", {op for op, _ in self.fake.requests[start:]})
            # Changed here since (same size): the Wii's copy is older, so the
            # CRCs decide, and it goes up.
            (src / "small.txt").write_bytes(b"HI")
            self.assertEqual(hbc.sync(WII, str(src), "sd:/apps/dated", out=quiet)[:2], (1, 1))
            # --checksum reads every same-size file.
            start = len(self.fake.requests)
            hbc.sync(WII, str(src), "sd:/apps/dated", out=quiet, checksum_all=True)
            self.assertEqual(sum(op == "C" for op, _ in self.fake.requests[start:]), 2)
        finally:
            self.fake.clock = 0

    def test_old_listing_says_update(self):
        hbc.put_file(WII, "sd:/apps/old/a.bin", b"a")
        self.fake.old_listing = True
        try:
            with self.assertRaisesRegex(hbc.HBCError, "lists folders the old way"):
                hbc.list_dir(WII, "sd:/apps/old")
        finally:
            self.fake.old_listing = False

    def test_sync_goes_on_past_a_failed_file(self):
        src = self.tmp / "src2"
        self.make_tree(src, {"a.bin": b"a" * 10, "b.bin": b"b" * 20, "c.bin": b"c" * 30})
        quiet = lambda _: None  # noqa: E731
        hbc.sync(WII, str(src), "sd:/apps/sync2", out=quiet)
        (src / "a.bin").write_bytes(b"A" * 10)   # same size: the CRC decides
        (src / "c.bin").write_bytes(b"C" * 30)
        real = hbc.checksum
        seen = []

        def flaky(wii, remote, size=0):
            seen.append((remote, size))
            if remote.endswith("a.bin"):
                raise hbc.HBCError("timed out")
            return real(wii, remote, size)

        lines = []
        with mock.patch.object(hbc, "checksum", flaky):
            with self.assertRaisesRegex(hbc.HBCError, "1 file\\(s\\) failed: sd:/apps/sync2/a.bin"):
                hbc.sync(WII, str(src), "sd:/apps/sync2", out=lines.append)
        self.assertIn(("sd:/apps/sync2/a.bin", 10), seen)   # the size, for the timeout
        self.assertEqual(self.fake.files["sd:/apps/sync2/c.bin"], b"C" * 30)   # went on
        self.assertEqual([l for l in lines if "failed" in l],
                         ["sd:/apps/sync2/a.bin: failed: timed out",
                          "sync: 1 uploaded (30 bytes), 1 unchanged, 0 deleted, 1 failed"])

    def test_put_reads_back_and_uploads_again(self):
        src = self.tmp / "rb.bin"
        src.write_bytes(b"r" * 40)
        real = hbc.checksum
        answers = []

        def wrong_first(wii, remote, size=0):
            got = real(wii, remote, size)
            answers.append(got)
            return (got[0], got[1] ^ 1) if len(answers) < 3 else got

        lines = []
        with mock.patch.object(hbc, "checksum", wrong_first):
            hbc.upload(WII, str(src), "sd:/apps/rb/rb.bin", out=lines.append)
        self.assertEqual(len(answers), 3)   # wrong, wrong, right: three uploads
        self.assertEqual(sum("uploading again" in l for l in lines), 2)
        self.assertIn("(40 bytes, read back)", lines[-1])

        with mock.patch.object(hbc, "checksum", lambda w, r, s=0: (s, 0)):
            with self.assertRaisesRegex(hbc.HBCError, "read back wrong after 3 uploads"):
                hbc.upload(WII, str(src), "sd:/apps/rb/rb.bin", out=lambda _: None)

        start = len(self.fake.requests)
        out = self.cli("put", "--no-verify", str(src), "sd:/apps/rb/")
        self.assertNotIn("read back", out)
        self.assertEqual([op for op, _ in self.fake.requests[start:] if op == "C"], [])
        self.assertEqual(self.fake.files["sd:/apps/rb/rb.bin"], b"r" * 40)

    def test_file_crc_streams(self):
        path = self.tmp / "big.bin"
        data = bytes(range(256)) * 9000   # over 1 MiB
        path.write_bytes(data)
        self.assertEqual(hbc.file_crc(str(path)), zlib.crc32(data))

    def test_sync_uploads_only_changes(self):
        src = self.tmp / "src"
        self.make_tree(src, {"boot.dol": b"one", "data/a.bin": b"a" * 50, "data/b.bin": b"b"})
        quiet = lambda _: None  # noqa: E731
        self.assertEqual(hbc.sync(WII, str(src), "sd:/apps/sync", out=quiet), (3, 0, 0, 54))
        self.assertEqual(hbc.sync(WII, str(src), "sd:/apps/sync", out=quiet), (0, 3, 0, 0))
        (src / "boot.dol").write_bytes(b"two")  # same size, different CRC
        start = len(self.fake.requests)
        self.assertEqual(hbc.sync(WII, str(src), "sd:/apps/sync", out=quiet), (1, 2, 0, 3))
        puts = [p for op, p in self.fake.requests[start:] if op in "pP"]
        self.assertEqual(puts, ["sd:/apps/sync/boot.dol"])
        hbc.put_file(WII, "sd:/apps/sync/extra.txt", b"x")
        hbc.put_file(WII, "sd:/apps/sync/old/stale.bin", b"y")
        out = self.cli("sync", str(src), "sd:/apps/sync", "--delete")
        self.assertIn("sync: 0 uploaded (0 bytes), 3 unchanged, 3 deleted", out)
        self.assertEqual(set(self.remote("sd:/apps/sync/")),
                         {"sd:/apps/sync/boot.dol", "sd:/apps/sync/data/a.bin",
                          "sd:/apps/sync/data/b.bin"})
        self.assertNotIn("sd:/apps/sync/old", self.fake.dirs)

    def deletes(self, start):
        return [(op, p) for op, p in self.fake.requests[start:] if op in "DE"]

    def test_recursive_rm_is_one_request_when_the_wii_can_walk_it(self):
        self.fake.tree_delete = True
        self.make_tree(self.tmp, {"a.txt": b"a", "sub/b.txt": b"b", "sub/deeper/c.txt": b"c"})
        hbc.put_tree(WII, str(self.tmp), "sd:/apps/gone", out=lambda _: None)
        start = len(self.fake.requests)
        out = self.cli("rm", "-r", "sd:/apps/gone/")
        self.assertEqual(self.deletes(start), [("E", "sd:/apps/gone")])
        self.assertIn("rm: 6 entries deleted", out)
        self.assertFalse(self.remote("sd:/apps/gone"))
        self.assertNotIn("sd:/apps/gone/sub/deeper", self.fake.dirs)
        self.assertNotIn("sd:/apps/gone", self.fake.dirs)

    def test_failed_tree_delete_says_how_far_it_got(self):
        self.fake.tree_delete = True
        self.fake.rm_fail_after = 2
        self.put({"sd:/part/a.bin": b"a", "sd:/part/b.bin": b"b", "sd:/part/c.bin": b"c"})
        start = len(self.fake.requests)
        with self.assertRaisesRegex(SystemExit, r"removed 2 of 4 before: EIO"):
            self.cli("rm", "-r", "sd:/part")
        # No fallback to entry-by-entry deletes after a partial failure.
        self.assertEqual(self.deletes(start), [("E", "sd:/part")])

    def test_listing_names_that_would_leave_the_folder_are_refused(self):
        for name in ("", ".", "..", "../x", "a/b", "a\\b", "C:\\x", "C:x", "a\0b", "/abs"):
            with self.assertRaises(hbc.HBCError, msg=repr(name)):
                hbc.parse_entry(f"f 1 0 - {name}")
        self.assertEqual(hbc.parse_entry("f 1 0 - ok name.txt")["name"], "ok name.txt")

    def test_get_r_refuses_a_hostile_listing_and_writes_nothing(self):
        real = hbc.list_entries
        hbc.list_entries = lambda wii, path: ([hbc.parse_entry("f 1 0 - ..")], False)
        try:
            with self.assertRaises(hbc.HBCError):
                hbc.get_tree(WII, "sd:/apps/x", str(self.tmp / "out"), out=lambda _: None)
        finally:
            hbc.list_entries = real
        self.assertFalse((self.tmp / "out").exists())

    def test_tree_too_deep_for_the_wii_falls_back_to_one_request_per_entry(self):
        self.fake.tree_delete = True
        self.fake.rm_depth = 1
        hbc.put_file(WII, "sd:/apps/deep/a/b/c.bin", b"c")
        start = len(self.fake.requests)
        self.cli("rm", "-r", "sd:/apps/deep")
        ops = self.deletes(start)
        self.assertEqual(ops[0], ("E", "sd:/apps/deep"))
        self.assertEqual(ops[-1], ("D", "sd:/apps/deep"))
        self.assertNotIn("sd:/apps/deep", self.fake.dirs)

    def test_tree_delete_keeps_read_only_unless_force(self):
        self.fake.tree_delete = True
        self.fake.version = "1.10.15"
        self.put({"sd:/tro/a.bin": b"a", "sd:/tro/sub/b.bin": b"b"})
        self.fake.attrs["sd:/tro/sub/b.bin"] = 1
        with self.assertRaisesRegex(SystemExit, "EACCES.*read-only.*nothing was deleted"):
            self.cli("rm", "-r", "sd:/tro")
        self.assertIn("sd:/tro/a.bin", self.fake.files, "the Wii counts first")
        start = len(self.fake.requests)
        self.cli("rm", "-r", "--force", "sd:/tro")
        self.assertEqual(self.deletes(start)[0], ("E", "sd:/tro"))
        self.assertIn(("A", "sd:/tro/sub/b.bin"), self.fake.requests[start:])
        self.assertNotIn("sd:/tro", self.fake.dirs)

    def test_glob_rm_sends_the_pattern_to_the_wii(self):
        self.fake.tree_delete = True
        for name in ("a.log", "B.LOG", "keep.txt"):
            hbc.put_file(WII, f"sd:/logs/{name}", b"x")
        hbc.put_file(WII, "sd:/logs/old/inner.log", b"x")
        start = len(self.fake.requests)
        with self.assertRaisesRegex(SystemExit, "ENOTEMPTY"):
            self.cli("rm", "sd:/logs/*")   # a folder needs -r; nothing is deleted
        self.assertEqual(len(self.remote("sd:/logs/")), 4)
        out = self.cli("rm", "sd:/logs/*.log")
        self.assertIn("rm: 2 entries deleted", out)
        self.assertEqual(set(self.remote("sd:/logs/")),
                         {"sd:/logs/keep.txt", "sd:/logs/old/inner.log"})
        out = self.cli("rm", "-r", "sd:/logs/o?d")
        self.assertIn("rm: 2 entries deleted", out)
        with self.assertRaisesRegex(SystemExit, "ENOENT"):
            self.cli("rm", "sd:/logs/*.nope")
        self.assertEqual([op for op, _ in self.deletes(start)], ["E"] * 4)

    def test_glob_rm_expands_here_for_an_older_hbc(self):
        for name in ("a.log", "B.LOG", "keep.txt"):
            hbc.put_file(WII, f"sd:/logs/{name}", b"x")
        hbc.put_file(WII, "sd:/logs/sub/z.log", b"x")
        with self.assertRaisesRegex(SystemExit, "use rm -r"):
            self.cli("rm", "sd:/logs/*")
        self.assertEqual(len(self.remote("sd:/logs/")), 4)
        out = self.cli("rm", "sd:/logs/*.log")
        self.assertIn("rm: 2 entries deleted", out)
        self.assertEqual(set(self.remote("sd:/logs/")), {"sd:/logs/keep.txt", "sd:/logs/sub/z.log"})
        self.cli("rm", "-r", "sd:/logs/s*")
        self.assertNotIn("sd:/logs/sub", self.fake.dirs)
        with self.assertRaisesRegex(SystemExit, "wildcards work only"):
            self.cli("rm", "sd:/lo*/x.log")

    def test_glob_rm_never_takes_the_apps_folder(self):
        hbc.put_file(WII, "sd:/apps/x/boot.dol", b"x")
        hbc.put_file(WII, "sd:/zzz.bin", b"x")
        for new in (False, True):
            self.fake.tree_delete = new
            hbc._no_tree_delete.clear()
            for argv in (("rm", "-r", "sd:/*"), ("rm", "-r", "sd:/a*"), ("rm", "-r", "sd:/./AP?S")):
                with self.assertRaises(SystemExit):
                    self.cli(*argv)
        self.assertIn("sd:/apps/x/boot.dol", self.fake.files)
        self.assertIn("sd:/zzz.bin", self.fake.files)

    def test_glob_rm_takes_no_folders_at_a_device_top(self):
        hbc.put_file(WII, "sd:/bootmii/armboot.bin", b"x")
        hbc.put_file(WII, "sd:/logs/a.log", b"x")
        start = len(self.fake.requests)
        for argv in (("rm", "-r", "sd:/b*"), ("rm", "-r", "usb:/*")):
            with self.assertRaises(SystemExit):
                self.cli(*argv)
        self.assertEqual(len(self.fake.requests), start)   # refused before asking
        self.assertIn("sd:/bootmii/armboot.bin", self.fake.files)
        self.cli("rm", "-r", "sd:/logs/*")                   # one level down is fine
        self.assertNotIn("sd:/logs/a.log", self.fake.files)

    def test_glob_rm_r_never_empties_apps(self):
        # 1.14 audit: rm -r sd:/apps/* deleted every app.
        hbc.put_file(WII, "sd:/apps/x/boot.dol", b"x")
        hbc.put_file(WII, "sd:/apps/y/boot.dol", b"x")
        start = len(self.fake.requests)
        for argv in (("rm", "-r", "sd:/apps/*"), ("rm", "-r", "SD:/Apps/?"),
                     ("rm", "-r", "sd://apps/*"), ("rm", "-r", "sd:/./apps/./*"), ("rm", "-r", "sd://*")):
            with self.subTest(argv=argv), self.assertRaisesRegex(SystemExit, "no wildcard"):
                self.cli(*argv)
        self.assertEqual(len(self.fake.requests), start)   # refused before asking
        self.assertIn("sd:/apps/x/boot.dol", self.fake.files)
        self.cli("rm", "-r", "sd:/apps/x/*")                 # inside one app is fine
        self.assertNotIn("sd:/apps/x/boot.dol", self.fake.files)
        self.assertIn("sd:/apps/y/boot.dol", self.fake.files)

    def test_wii_refuses_rm_r_pattern_in_apps(self):
        # The Wii side, for a client that skips hbc.py's check.
        self.fake.tree_delete = True
        hbc.put_file(WII, "sd:/apps/x/boot.dol", b"x")
        with self.assertRaises(hbc.HBCError) as cm:
            hbc.remote_delete(WII, "sd:/apps/*", True, glob=True)
        self.assertEqual(cm.exception.code, EPERM)
        self.assertIn("sd:/apps/x/boot.dol", self.fake.files)

    def test_sync_delete_removes_gone_folders_in_one_request(self):
        self.fake.tree_delete = True
        src = self.tmp / "src"
        self.make_tree(src, {"boot.dol": b"d"})
        for rel in ("old/a.bin", "old/sub/b.bin", "stale.txt"):
            hbc.put_file(WII, f"sd:/apps/sy/{rel}", b"x")
        start = len(self.fake.requests)
        out = self.cli("sync", str(src), "sd:/apps/sy", "--delete")
        self.assertEqual(self.deletes(start), [("E", "sd:/apps/sy/old"), ("D", "sd:/apps/sy/stale.txt")])
        self.assertIn("5 deleted", out)
        self.assertEqual(set(self.remote("sd:/apps/sy/")), {"sd:/apps/sy/boot.dol"})
        self.assertNotIn("sd:/apps/sy/old/sub", self.fake.dirs)

    def test_tree_delete_still_refuses_roots_here(self):
        self.fake.tree_delete = True
        start = len(self.fake.requests)
        for path in ("sd:/", "SD:/apps/", "usb:/./apps"):
            with self.assertRaisesRegex(SystemExit, "refusing"):
                self.cli("rm", "-r", path)
        self.assertEqual(self.fake.requests[start:], [])

    def test_truncated_listing_stops_recursive_ops(self):
        hbc.put_file(WII, "sd:/apps/trunc/a.bin", b"a")
        self.fake.truncate = True
        start = len(self.fake.requests)
        for argv in (("rm", "-r", "sd:/apps/trunc"),
                     ("get", "-r", "sd:/apps/trunc", str(self.tmp / "t")),
                     ("sync", "--delete", str(self.tmp), "sd:/apps/trunc")):
            with self.assertRaisesRegex(SystemExit, "truncated"):
                self.cli(*argv)
        # Reads only (the E is the tree delete an older HBC answers with ENOSYS).
        self.assertEqual({op for op, _ in self.fake.requests[start:]}, {"L", "S", "E"})
        self.assertIn("sd:/apps/trunc/a.bin", self.fake.files)
        err = io.StringIO()
        with contextlib.redirect_stdout(io.StringIO()) as out, contextlib.redirect_stderr(err):
            hbc.main(["--wii", WII, "ls", "sd:/apps/trunc"])
        self.assertRegex(out.getvalue(), r"^f 1 \d{4}-\d\d-\d\d \d\d:\d\d a.bin\n$")
        self.assertIn("warning", err.getvalue())

    def test_json_output(self):
        hbc.put_file(WII, "sd:/apps/js/f.bin", b"12345")
        hbc.file_request(WII, "M", "sd:/apps/js/sub")
        self.assertEqual(json.loads(self.cli("--json", "version")), {"version": "1.2.0"})
        text = self.cli("status", "--json")
        self.assertEqual(json.loads(text)["proto"], 2)
        self.assertNotIn(" ", text.strip())
        listing = json.loads(self.cli("--json", "ls", "sd:/apps/js"))
        self.assertEqual([{k: e[k] for k in ("name", "type", "size", "readonly")} for e in listing],
                         [{"name": "sub", "type": "d", "size": 0, "readonly": False},
                          {"name": "f.bin", "type": "f", "size": 5, "readonly": False}])
        self.assertTrue(all(isinstance(e["mtime"], int) for e in listing))

    # ---- mv: op R (HBC 1.10.14) ------------------------------------------------

    def put(self, files):
        self.fake.version = "1.10.15"
        for path, data in files.items():
            hbc.put_file(WII, path, data)

    def test_mv_renames_and_moves(self):
        self.put({"sd:/mvt/a.bin": b"A", "sd:/mvt/dir/x.bin": b"X", "sd:/mvt/dir/sub/y.bin": b"Y"})
        quiet = lambda *a: None
        self.assertEqual(hbc.move(WII, "sd:/mvt/a.bin", "sd:/mvt/b.bin", out=quiet), "sd:/mvt/b.bin")
        self.assertEqual(self.fake.files["sd:/mvt/b.bin"], b"A")
        self.assertNotIn("sd:/mvt/a.bin", self.fake.files)
        # Into a folder: a trailing "/", or a folder that is there.
        self.assertEqual(hbc.move(WII, "sd:/mvt/b.bin", "sd:/mvt/new/", out=quiet), "sd:/mvt/new/b.bin")
        self.assertEqual(hbc.move(WII, "sd:/mvt/new/b.bin", "sd:/mvt/dir", out=quiet),
                         "sd:/mvt/dir/b.bin")
        # A folder moves with everything in it.
        self.assertEqual(hbc.move(WII, "sd:/mvt/dir", "sd:/mvt/moved", out=quiet), "sd:/mvt/moved")
        self.assertEqual(self.fake.files["sd:/mvt/moved/sub/y.bin"], b"Y")
        self.assertFalse([p for p in self.fake.files if p.startswith("sd:/mvt/dir/")])
        with self.assertRaisesRegex(hbc.HBCError, "EINVAL"):
            hbc.move(WII, "sd:/mvt/moved", "sd:/mvt/moved/sub/in", out=quiet)
        hbc.remove_tree(WII, "sd:/mvt", out=quiet)

    def test_mv_replaces_only_when_asked(self):
        self.put({"sd:/mvr/a.bin": b"new", "sd:/mvr/b.bin": b"old", "sd:/mvr/d/keep.bin": b"k"})
        with self.assertRaisesRegex(hbc.HBCError, "EEXIST"):
            hbc.move(WII, "sd:/mvr/a.bin", "sd:/mvr/b.bin", out=lambda *a: None)
        self.assertEqual(self.fake.files["sd:/mvr/b.bin"], b"old")
        out = self.cli("mv", "--replace", "sd:/mvr/a.bin", "sd:/mvr/b.bin")
        self.assertEqual(out.strip(), "sd:/mvr/a.bin -> sd:/mvr/b.bin")
        self.assertEqual(self.fake.files["sd:/mvr/b.bin"], b"new")
        # A folder never replaces a file, even with --replace; and a file "onto"
        # a folder goes into it, as mv does.
        with self.assertRaisesRegex(SystemExit, "ENOTDIR"):
            self.cli("rename", "--replace", "sd:/mvr/d", "sd:/mvr/b.bin")
        self.assertEqual(self.fake.files["sd:/mvr/b.bin"], b"new")
        self.fake.make_dirs("sd:/mvr/e")
        self.assertEqual(hbc.move(WII, "sd:/mvr/b.bin", "sd:/mvr/e", out=lambda *a: None),
                         "sd:/mvr/e/b.bin")
        hbc.remove_tree(WII, "sd:/mvr", out=lambda *a: None)

    def test_mv_between_devices_copies_checks_then_deletes(self):
        self.put({"sd:/mvx/one.bin": os.urandom(70_000), "sd:/mvx/tree/a.bin": b"a" * 5000,
                  "sd:/mvx/tree/deep/b.bin": b"b"})
        self.fake.make_dirs("sd:/mvx/tree/empty")
        one = self.fake.files["sd:/mvx/one.bin"]
        start = len(self.fake.requests)
        self.assertEqual(hbc.move(WII, "sd:/mvx/one.bin", "usb:/mvx/", out=lambda *a: None),
                         "usb:/mvx/one.bin")
        self.assertEqual(self.fake.files["usb:/mvx/one.bin"], one)
        self.assertNotIn("sd:/mvx/one.bin", self.fake.files)
        ops = [op for op, _ in self.fake.requests[start:]]
        self.assertLess(ops.index("C"), ops.index("D"), "checked before the source is deleted")
        hbc.move(WII, "sd:/mvx/tree", "usb:/tree2", out=lambda *a: None)
        self.assertEqual(self.fake.files["usb:/tree2/deep/b.bin"], b"b")
        self.assertIn("usb:/tree2/empty", self.fake.dirs)
        self.assertFalse([p for p in self.fake.files if p.startswith("sd:/mvx/tree")])
        self.assertNotIn("sd:/mvx/tree", self.fake.dirs)
        # An existing destination on the other device is refused there too.
        self.put({"sd:/mvx/c.bin": b"c", "usb:/mvx/c.bin": b"other"})
        with self.assertRaisesRegex(hbc.HBCError, "EEXIST"):
            hbc.move(WII, "sd:/mvx/c.bin", "usb:/mvx/c.bin", out=lambda *a: None)
        self.assertEqual(self.fake.files["sd:/mvx/c.bin"], b"c")

    def test_mv_refusals(self):
        self.fake.version = "1.10.14"
        with self.assertRaisesRegex(hbc.HBCError, "refusing to move"):
            hbc.move(WII, "sd:/apps", "sd:/apps2", out=lambda *a: None)
        with self.assertRaisesRegex(hbc.HBCError, "refusing to move"):
            hbc.move(WII, "usb:/", "sd:/x", out=lambda *a: None)
        with self.assertRaisesRegex(hbc.HBCError, "ENOENT"):
            hbc.move(WII, "sd:/nosuch.bin", "sd:/x.bin", out=lambda *a: None)
        # An HBC before op R: refused before anything is sent. It would answer
        # ENOSYS without reading the destination, and could reset the
        # connection first.
        self.put({"sd:/old.bin": b"o"})
        self.fake.version = "1.10.13"
        start = len(self.fake.requests)
        with self.assertRaisesRegex(hbc.HBCError, r"\(1\.10\.13\) cannot rename or move.*1\.10\.14"):
            hbc.move(WII, "sd:/old.bin", "sd:/new.bin", out=lambda *a: None)
        self.assertEqual(self.fake.requests[start:], [], "nothing sent")
        self.assertIn("sd:/old.bin", self.fake.files)
        # One that claims a new enough version but has no op R still says why.
        self.fake.version = "1.10.14"
        self.fake.no_rename = True
        with self.assertRaisesRegex(hbc.HBCError, "cannot rename or move"):
            hbc.move(WII, "sd:/old.bin", "sd:/new.bin", out=lambda *a: None)

    # ---- attributes: op A, listings, rm (HBC 1.10.15) ------------------------------

    def test_parse_entry_attributes(self):
        e = hbc.parse_entry("f 5 100 rha x.bin")
        self.assertEqual((e["attrs"], e["readonly"], e["hidden"], e["system"], e["archive"]),
                         ("rha", True, True, False, True))
        e = hbc.parse_entry("d 0 100 - dir name")
        self.assertEqual((e["attrs"], e["readonly"], e["name"]), ("", False, "dir name"))
        self.assertTrue(hbc.parse_entry("f 1 1 r old.bin")["readonly"], "HBC 1.10.6-1.10.14")

    def test_attrib_shows_and_changes(self):
        self.fake.version = "1.10.15"
        hbc.put_file(WII, "sd:/att/a.bin", b"a")
        hbc.put_file(WII, "sd:/att/sub/b.bin", b"b")
        self.fake.version = "1.10.15"
        self.assertEqual(self.cli("attrib", "sd:/att/a.bin").strip(), "----  sd:/att/a.bin")
        self.assertEqual(self.cli("attrib", "+rh", "+a", "sd:/att/a.bin").strip(), "rh-a  sd:/att/a.bin")
        self.assertEqual(self.fake.attrs["sd:/att/a.bin"], 0x23)
        self.assertEqual(self.cli("attrib", "-h", "sd:/att/a.bin").strip(), "r--a  sd:/att/a.bin")
        # ls and stat show them; -r is an attribute here, not --recursive.
        self.assertIn(" ra a.bin", self.cli("ls", "sd:/att"))
        self.assertIn(", read-only, archive", self.cli("stat", "sd:/att/a.bin"))
        listing = json.loads(self.cli("--json", "ls", "sd:/att"))
        a = next(e for e in listing if e["name"] == "a.bin")
        self.assertEqual((a["attrs"], a["readonly"], a["archive"], a["hidden"]), ("ra", True, True, False))
        out = self.cli("attrib", "--recursive", "+s", "sd:/att")
        self.assertEqual(sorted(line.split()[1] for line in out.splitlines()),
                         ["sd:/att", "sd:/att/a.bin", "sd:/att/sub", "sd:/att/sub/b.bin"])
        self.assertTrue(all(self.fake.attrs[p] & 4 for p in ("sd:/att", "sd:/att/sub/b.bin")))
        self.cli("attrib", "--recursive", "-rhsa", "sd:/att")
        self.assertFalse(any(self.fake.attrs.values()))
        hbc.remove_tree(WII, "sd:/att", out=lambda *a: None)

    def test_rm_read_only_and_force(self):
        self.fake.version = "1.10.15"
        hbc.put_file(WII, "sd:/ro/a.bin", b"a")
        hbc.put_file(WII, "sd:/ro/sub/b.bin", b"b")
        self.fake.version = "1.10.15"
        self.cli("attrib", "+r", "sd:/ro/a.bin")
        with self.assertRaisesRegex(SystemExit, "EACCES.*read-only.*attrib -r sd:/ro/a.bin"):
            self.cli("rm", "sd:/ro/a.bin")
        self.assertIn("sd:/ro/a.bin", self.fake.files)
        self.cli("rm", "--force", "sd:/ro/a.bin")
        self.assertNotIn("sd:/ro/a.bin", self.fake.files)
        with self.assertRaisesRegex(SystemExit, "ENOTEMPTY"):
            self.cli("rm", "sd:/ro/sub")
        self.cli("attrib", "--recursive", "+r", "sd:/ro")
        with self.assertRaisesRegex(SystemExit, "EACCES"):
            self.cli("rm", "-r", "sd:/ro")
        self.cli("rm", "-r", "--force", "sd:/ro")
        self.assertNotIn("sd:/ro", self.fake.dirs)

    def test_attrib_needs_a_new_enough_wii(self):
        self.fake.version = "1.10.14"
        start = len(self.fake.requests)
        with self.assertRaisesRegex(SystemExit, r"\(1\.10\.14\) cannot show or change attributes.*1\.10\.15"):
            self.cli("attrib", "-r", "sd:/x")
        with self.assertRaisesRegex(SystemExit, "1\\.10\\.15"):
            self.cli("rm", "--force", "sd:/x")
        self.assertEqual(self.fake.requests[start:], [], "nothing sent")

    # ---- the 2026-10-24 audit of mv, attrib and rm --force ---------------------------

    def test_mv_across_refuses_read_only_and_cleans_up(self):
        self.put({"sd:/au/t/a.bin": b"a", "sd:/au/t/b.bin": b"b", "sd:/au/one.bin": b"1"})
        self.fake.attrs["sd:/au/t/b.bin"] = 1
        quiet = lambda *a: None
        start = len(self.fake.requests)
        with self.assertRaisesRegex(hbc.HBCError, "read-only.*nothing was copied"):
            hbc.move(WII, "sd:/au/t", "usb:/au/", out=quiet)
        self.assertFalse([op for op, _ in self.fake.requests[start:] if op in "pPMDR" and op != "R"])
        self.assertIn("sd:/au/t/b.bin", self.fake.files)
        # A copy that fails part way is removed again; the source stays.
        self.fake.attrs.clear()
        self.fake.full = {"usb:/au/t/b.bin"}
        with self.assertRaisesRegex(hbc.HBCError, "ENOSPC.*removed again.*sd:/au/t is kept"):
            hbc.move(WII, "sd:/au/t", "usb:/au/", out=quiet)
        self.assertFalse([p for p in self.fake.files if p.startswith("usb:/au")])
        self.assertNotIn("usb:/au/t", self.fake.dirs)
        self.assertEqual(self.fake.files["sd:/au/t/a.bin"], b"a")
        # A file over the Wii's upload limit is refused before anything moves.
        self.fake.files["sd:/au/big.bin"] = b""
        orig = self.fake.entry
        self.fake.entry = lambda kind, path: (f"f {600 << 20} 0 a big.bin\n" if path == "sd:/au/big.bin"
                                              else orig(kind, path))
        try:
            with self.assertRaisesRegex(hbc.HBCError, "512 MiB"):
                hbc.move(WII, "sd:/au/big.bin", "usb:/au/", out=quiet)
        finally:
            self.fake.entry = orig

    # ---- hbc.py move: off the Wii, checked, then deleted --------------------

    MOVE_FILES = {"sd:/mo/data/one.bin": os.urandom(70_000), "sd:/mo/data/a.txt": b"a" * 100,
                  "sd:/mo/data/sub/deep/b.bin": b"b"}

    def move_setup(self, card_hash=True):
        self.put(self.MOVE_FILES)
        self.fake.make_dirs("sd:/mo/data/empty")
        self.fake.card_hash = card_hash
        self.fake.tree_delete = True
        hbc._proto.clear()   # put() asked for the protocol before card_hash was set
        return self.tmp / "out"

    def move_cli(self, *argv):
        """(exit code, stdout, stderr) of hbc.py move."""
        out, err = io.StringIO(), io.StringIO()
        code = 0
        with contextlib.redirect_stdout(out), contextlib.redirect_stderr(err):
            try:
                hbc.main(["--wii", WII, "move", *argv])
            except SystemExit as exc:
                code = exc.code if isinstance(exc.code, int) else 1
                err.write(str(exc.code))
        return code, out.getvalue(), err.getvalue()

    def ops_since(self, start):
        return [op for op, _ in self.fake.requests[start:]]

    def test_move_folder_checks_the_card_once_then_deletes(self):
        out = self.move_setup()
        start = len(self.fake.requests)
        code, text, err = self.move_cli("sd:/mo/data", str(out))
        self.assertEqual(code, 0, err)
        copy = out / "data"
        for path, data in self.MOVE_FILES.items():
            self.assertEqual((copy / path[len("sd:/mo/data/"):]).read_bytes(), data)
        self.assertTrue((copy / "empty").is_dir())
        self.assertFalse((out / "data.part").exists())
        sums = (out / "data.SHA256SUMS").read_text()
        want = "".join(f"{hashlib.sha256(d).hexdigest()}  {p[len('sd:/mo/data/'):]}\n"
                       for p, d in sorted(self.MOVE_FILES.items(), key=lambda kv: kv[0]))
        self.assertEqual(sums, want)
        self.assertFalse([p for p in self.fake.files if p.startswith("sd:/mo/data")])
        self.assertNotIn("sd:/mo/data", self.fake.dirs)
        ops = self.ops_since(start)
        # Each file crosses the network once; one H checks them all, before the delete.
        self.assertEqual(ops.count("g"), len(self.MOVE_FILES))
        self.assertEqual(ops.count("H"), 1)
        self.assertLess(ops.index("H"), ops.index("E"))
        # The PC path is quoted when it needs it (a TMP with a space).
        self.assertIn(f"undo: hbc.py put -r {hbc.quote_arg(str(copy))} sd:/mo/data", text)
        self.assertIn("op H", text)

    def test_move_a_card_that_differs_deletes_nothing(self):
        out = self.move_setup()
        self.fake.card["sd:/mo/data/a.txt"] = b"a" * 99 + b"b"   # same size, other bytes
        start = len(self.fake.requests)
        code, _, err = self.move_cli("sd:/mo/data", str(out))
        self.assertEqual(code, 1)
        self.assertIn("a.txt: the card holds", err)
        self.assertIn("nothing was deleted on the Wii", err)
        self.assertFalse([op for op in self.ops_since(start) if op in "DE"])
        self.assertEqual(self.remote("sd:/mo/data"), self.MOVE_FILES)
        self.assertTrue((out / "data.part").is_dir())
        self.assertFalse((out / "data").exists())
        self.assertFalse((out / "data.SHA256SUMS").exists())
        # The partial copy blocks a second try until it is looked at.
        code, _, err = self.move_cli("sd:/mo/data", str(out))
        self.assertEqual(code, 1)
        self.assertIn("already there", err)

    def test_move_a_folder_that_changed_deletes_nothing(self):
        out = self.move_setup()
        self.fake.card_extra = ["f 3 00000000 late.txt\n"]
        code, _, err = self.move_cli("sd:/mo/data", str(out))
        self.assertEqual(code, 1)
        self.assertIn("changed on the Wii during the copy: new late.txt", err)
        self.assertEqual(self.remote("sd:/mo/data"), self.MOVE_FILES)

    def test_move_a_truncated_card_hash_asks_file_by_file(self):
        out = self.move_setup()
        self.fake.hash_limit = 1
        start = len(self.fake.requests)
        code, _, err = self.move_cli("sd:/mo/data", str(out))
        self.assertEqual(code, 0, err)
        self.assertEqual(self.ops_since(start).count("H"), len(self.MOVE_FILES))
        self.assertFalse(self.remote("sd:/mo/data"))

    def test_move_without_card_hash_downloads_twice(self):
        out = self.move_setup(card_hash=False)
        self.fake.tree_delete = False   # an older HBC: entry by entry
        start = len(self.fake.requests)
        code, text, err = self.move_cli("sd:/mo/data", str(out))
        self.assertEqual(code, 0, err)
        ops = self.ops_since(start)
        self.assertEqual(ops.count("g"), 2 * len(self.MOVE_FILES))
        self.assertIn("second download", text)
        self.assertFalse(self.remote("sd:/mo/data"))
        self.assertNotIn("sd:/mo/data", self.fake.dirs)

    def test_move_on_an_sd_gecko_falls_back_to_two_downloads(self):
        # Op H answers ENOTSUP for carda:/cardb:; move checks by a second download.
        self.move_setup()
        files = {"carda:/mo/g/one.bin": os.urandom(5000), "carda:/mo/g/sub/b.bin": b"b"}
        self.put(files)
        out = self.tmp / "out"
        start = len(self.fake.requests)
        code, text, err = self.move_cli("carda:/mo/g", str(out))
        self.assertEqual(code, 0, err)
        ops = self.ops_since(start)
        self.assertEqual(ops.count("H"), 1)
        self.assertEqual(ops.count("g"), 2 * len(files))
        self.assertLess(ops.index("H"), ops.index("E"))
        self.assertIn("no card hash for carda:/mo/g (ENOTSUP", text)
        self.assertIn("a second download (SHA-256)", text)
        self.assertEqual((out / "g" / "one.bin").read_bytes(), files["carda:/mo/g/one.bin"])
        self.assertFalse(self.remote("carda:/mo/g"))
        self.assertTrue(self.remote("sd:/mo/data"))   # the SD card's files stay

    def test_move_dry_run_changes_nothing(self):
        out = self.move_setup()
        start = len(self.fake.requests)
        code, text, err = self.move_cli("--dry-run", "sd:/mo/data", str(out))
        self.assertEqual(code, 0, err)
        self.assertIn("would copy 3 files", text)
        self.assertFalse([op for op in self.ops_since(start) if op in "gGHDE"])
        self.assertFalse(out.exists())
        self.assertEqual(self.remote("sd:/mo/data"), self.MOVE_FILES)

    def test_move_one_file(self):
        out = self.move_setup()
        code, text, err = self.move_cli("sd:/mo/data/one.bin", str(out))
        self.assertEqual(code, 0, err)
        self.assertEqual((out / "one.bin").read_bytes(), self.MOVE_FILES["sd:/mo/data/one.bin"])
        digest = hashlib.sha256(self.MOVE_FILES["sd:/mo/data/one.bin"]).hexdigest()
        self.assertEqual((out / "one.bin.SHA256SUMS").read_text(), f"{digest}  one.bin\n")
        self.assertNotIn("sd:/mo/data/one.bin", self.fake.files)
        self.assertIn("sd:/mo/data/a.txt", self.fake.files)
        self.assertIn(f"undo: hbc.py put {hbc.quote_arg(str(out / 'one.bin'))} sd:/mo/data/one.bin",
                      text)

    def test_move_refusals_delete_and_copy_nothing(self):
        out = self.move_setup()
        start = len(self.fake.requests)
        for args, why in ((("sd:/", str(out)), "refusing to move"),
                          (("sd:/apps", str(out)), "refusing to move"),
                          (("sd:/mo/nothing", str(out)), "ENOENT"),
                          (("sd:/mo/data",), "usage")):
            code, _, err = self.move_cli(*args)
            self.assertEqual(code, 1, args)
            self.assertIn(why, err)
        self.fake.attrs["sd:/mo/data/sub/deep/b.bin"] = 1
        code, _, err = self.move_cli("sd:/mo/data", str(out))
        self.assertIn("read-only", err)
        self.fake.attrs.clear()
        (out / "data").mkdir(parents=True)
        code, _, err = self.move_cli("sd:/mo/data", str(out))
        self.assertIn("already there", err)
        self.assertFalse([op for op in self.ops_since(start) if op in "gGHDE"])
        self.assertEqual(self.remote("sd:/mo/data"), self.MOVE_FILES)

    def test_move_a_failed_delete_exits_4_with_the_copy_complete(self):
        out = self.move_setup()
        self.fake.rm_fail_after = 1
        code, _, err = self.move_cli("sd:/mo/data", str(out))
        self.assertEqual(code, 4)
        self.assertIn("complete, checked copy", err)
        self.assertTrue((out / "data" / "one.bin").is_file())
        self.assertTrue((out / "data.SHA256SUMS").is_file())

    def test_move_help(self):
        out = io.StringIO()
        with contextlib.redirect_stdout(out):
            hbc.main(["move", "--help"])
        for word in ("--dry-run", "Exit codes", "hbc.py move sd:/", "put -r"):
            self.assertIn(word, out.getvalue())

    def test_mv_replace_keeps_read_only_and_json(self):
        self.put({"sd:/aj/a.bin": b"a", "sd:/aj/b.bin": b"b"})
        self.fake.attrs["sd:/aj/b.bin"] = 1
        with self.assertRaisesRegex(SystemExit, "EACCES"):
            self.cli("mv", "--replace", "sd:/aj/a.bin", "sd:/aj/b.bin")
        self.assertEqual(self.fake.files["sd:/aj/b.bin"], b"b")
        self.assertEqual(json.loads(self.cli("--json", "mv", "sd:/aj/a.bin", "sd:/aj/c/")),
                         {"from": "sd:/aj/a.bin", "to": "sd:/aj/c/a.bin"})
        with self.assertRaisesRegex(hbc.HBCError, "under 256 bytes"):
            hbc.move(WII, "sd:/aj/c/a.bin", "sd:/" + "x" * 300, out=lambda *a: None)

    def test_attrib_bad_letters_and_json(self):
        self.put({"sd:/ab/a.bin": b"a"})
        for bad in ("+x", "-rq", "+"):
            with self.assertRaisesRegex(SystemExit, "attrib: .*r, h, s, a"):
                self.cli("attrib", bad, "sd:/ab/a.bin")
        self.assertEqual(json.loads(self.cli("--json", "attrib", "+h", "sd:/ab/a.bin")),
                         {"path": "sd:/ab/a.bin", "attrs": "h"})

    def test_rm_force_clears_read_only_only_when_needed(self):
        self.put({"sd:/af/full/x.bin": b"x", "sd:/af/plain.bin": b"p"})
        self.fake.attrs["sd:/af/full"] = 1
        start = len(self.fake.requests)
        self.cli("rm", "--force", "sd:/af/plain.bin")      # not read-only: no op A
        self.assertEqual([op for op, _ in self.fake.requests[start:] if op == "A"], [])
        with self.assertRaisesRegex(SystemExit, "ENOTEMPTY"):
            self.cli("rm", "--force", "sd:/af/full")       # not empty: read-only kept
        self.assertEqual(self.fake.attrs["sd:/af/full"], 1)


class FindGuardTest(unittest.TestCase):
    """With no address set, only read-only commands may use the one Wii a
    find reports; anything that writes must be told which Wii."""
    ONE = [{"address": "10.0.0.3", "agent": False, "name": "Homebrew Channel"}]
    NO_ADDRESS = {k: "" for k in ("HBC_WII", "WII_BENCH_IP", "WIILOAD")}

    def run_main(self, argv, found):
        err = io.StringIO()
        with mock.patch.dict(os.environ, self.NO_ADDRESS),                 mock.patch.object(hbc, "find_wiis", return_value=found),                 mock.patch.object(hbc, "request", side_effect=AssertionError("connected")),                 contextlib.redirect_stderr(err):
            try:
                hbc.main(argv)
            except SystemExit as exc:
                return exc, err.getvalue()
            except AssertionError:
                return "connected", err.getvalue()
        return None, err.getvalue()

    def test_writing_commands_do_not_guess(self):
        for argv in (["rm", "sd:/x"], ["put", "a.txt", "sd:/a.txt"], ["mkdir", "sd:/d"],
                     ["mv", "sd:/a", "sd:/b"], ["sync", ".", "sd:/d"], ["send", "app.dol"]):
            with self.subTest(argv=argv):
                exc, err = self.run_main(argv, self.ONE)
                self.assertIsInstance(exc, SystemExit)
                self.assertIn("pass --wii 10.0.0.3", str(exc))

    def test_log_does_not_guess(self):
        # hbc.py log points the Wii's log at this PC: a write.
        self.assertNotIn("log", hbc.READ_ONLY)
        exc, err = self.run_main(["log"], self.ONE)
        self.assertIsInstance(exc, SystemExit)
        self.assertIn("pass --wii 10.0.0.3", str(exc))

    def test_empty_wii_is_refused(self):
        for argv in (["--wii=", "status"], ["status", "--wii="], ["--wii", " ", "ls", "sd:/"]):
            with self.subTest(argv=argv):
                exc, err = self.run_main(argv, self.ONE)
                self.assertIsInstance(exc, SystemExit)
                self.assertIn("--wii is empty", str(exc))

    def test_read_only_commands_use_the_one_wii(self):
        for cmd in hbc.READ_ONLY:
            self.assertNotIn(cmd, ("rm", "put", "send", "sync", "mv"))
        with mock.patch.dict(os.environ, self.NO_ADDRESS),                 mock.patch.object(hbc, "find_wiis", return_value=self.ONE),                 contextlib.redirect_stderr(io.StringIO()):
            self.assertEqual(hbc.wii_address(None, auto_find=True), "10.0.0.3")

    def test_status_goes_to_the_found_wii(self):
        with mock.patch.dict(os.environ, self.NO_ADDRESS),                 mock.patch.object(hbc, "find_wiis", return_value=self.ONE),                 mock.patch.object(hbc, "request", side_effect=AssertionError("connected")) as req,                 contextlib.redirect_stderr(io.StringIO()):
            with self.assertRaises(AssertionError):
                hbc.main(["status"])
        self.assertEqual(req.call_args[0][0], "10.0.0.3")

    def test_find_timeout_equals_form(self):
        for argv in (["find", "--timeout=0.5"], ["--timeout=0.5", "find"],
                     ["find", "--timeout", "0.5"], ["--timeout", "0.5", "find"]):
            with self.subTest(argv=argv),                     mock.patch.object(hbc, "find_wiis", return_value=FindGuardTest.ONE) as f,                     contextlib.redirect_stdout(io.StringIO()):
                hbc.main(argv)
                f.assert_called_once_with(0.5, None)
        with mock.patch.object(hbc, "find_wiis", return_value=self.ONE) as f,                 contextlib.redirect_stdout(io.StringIO()):
            hbc.main(["find"])
            f.assert_called_once_with(hbc.FIND_TIMEOUT, None)



class NetHangTest(unittest.TestCase):
    def test_net_hang_sends_hbcr(self):
        # One 16-byte header: HBCR, then 'r' or 'w' (devnet.c).
        with mock.patch.object(hbc, "request") as req:
            hbc.set_net_hang("wii", "reload")
            hbc.set_net_hang("wii", "wait")
        self.assertEqual(req.call_args_list[0].args[1], b"HBCRr" + bytes(11))
        self.assertEqual(req.call_args_list[1].args[1], b"HBCRw" + bytes(11))

    def test_net_hang_refuses_other_modes(self):
        with mock.patch.object(hbc, "request") as req, self.assertRaises(SystemExit):
            hbc.set_net_hang("wii", "restart")
        req.assert_not_called()

if __name__ == "__main__":
    unittest.main()
