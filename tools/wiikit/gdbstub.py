# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Monty Perrotti (wii-bench)
"""A small GDB remote-protocol client for Dolphin's GDB stub: stop the CPU, read the PC and guest
memory, save a CPU-drawn framebuffer as a PNG, let the CPU go on.

Moved into the kit from bootmii-reborn/tools/dolphin/dolphin_rsp.py (same author).

Dolphin side (Dolphin source, Source/Core):
  - The stub is on when the setting Dolphin.General.GDBPort is above 0
    (Core/Config/MainSettings.cpp: MAIN_GDB_PORT, "General", "GDBPort", default -1; read in
    Core/Core.cpp, CPUThreadFunc: `GDBStub::Init(gdb_port)`). The kit passes it as
    `-C Dolphin.General.GDBPort=PORT` (target option gdb=True).
  - Init() blocks until a client connects, and the CPU starts stopped: Dolphin boots no
    further until this client says "continue".
  - The stub is compiled into every build (Core/CMakeLists.txt lists PowerPC/GDBStub.cpp
    without a condition); it is off unless the port is set. It is not available while
    RetroAchievements hardcore mode is on (Core.cpp checks IsHardcoreModeActive()).
  - A raw 0x03 byte stops the CPU (PowerPC/GDBStub.cpp, ReadCommand); the stop reply is
    "T05" + "40:<pc>;01:<sp>;" (SendSignal). Dolphin may send it twice, so a client drops the
    copy after a stop. It does not handle "D" (detach): a client must "continue" before it
    leaves, or the CPU stays stopped.
  - "m<addr>,<len>" reads guest memory (virtual addresses; 0x80000000 MEM1, 0x90000000 MEM2). One
    reply holds at most about 4900 bytes (GDB_BFR_MAX is 10000 characters), so reads are
    chunked.

Library:

    gdb = GdbStub(port)          # connects, and lets the CPU run
    pc = gdb.pc()                # stops the CPU, reads, lets it run again
    data = gdb.peek(0x80001800, 16)
    write_png("shot.png", 640, 480, yuyv_to_rgb(gdb.peek(addr, 640 * 480 * 2), 640, 480))
    gdb.close()

Script (Dolphin already running with the stub on; it stops at the entry until this connects):

    python gdbstub.py PORT [--seconds 3] [--xfb 0x80c00000 --png shot.png]
"""
import argparse
import contextlib
import re
import socket
import struct
import sys
import time
import zlib

try:
    from .symbols import lookup, symbols
except ImportError:                     # run as a script: python gdbstub.py PORT
    from symbols import lookup, symbols

REGS = {"pc": 64, "msr": 65, "cr": 66, "lr": 67, "ctr": 68, "xer": 69}   # GDBStub.cpp ReadRegister
CHUNK = 0x1000                         # bytes per "m" request (8192 hex characters < 9996)
STOP = re.compile(r"T[0-9a-f]{2}40:([0-9a-f]{8});")


class GdbError(Exception):
    """The stub did not answer as expected."""


class GdbStub:
    def __init__(self, port, host="127.0.0.1", wait=30.0, timeout=10.0, run=True):
        """Connect (retrying for WAIT seconds: Dolphin opens the port a moment after it starts),
        and with RUN let the CPU go on."""
        self.port, self.timeout, self.buf, self.running = port, timeout, b"", False
        self._holds = 0
        end = time.monotonic() + wait
        while True:
            try:
                self.s = socket.create_connection((host, port), timeout=timeout)
                break
            except OSError as e:
                if time.monotonic() >= end:
                    raise GdbError(f"no GDB stub on {host}:{port} ({e}); Dolphin needs "
                                   f"-C Dolphin.General.GDBPort={port}") from e
                time.sleep(0.2)
        if run:
            self.cont()

    # ---- wire ------------------------------------------------------------------------------
    def _send(self, payload):
        self.s.sendall(b"$%s#%02x" % (payload.encode(), sum(payload.encode()) & 0xFF))

    def _packet(self, timeout=None):
        """The next $...#xx packet's payload (acks the packet; skips '+' and noise)."""
        self.s.settimeout(self.timeout if timeout is None else timeout)
        while True:
            a = self.buf.find(b"$")
            if a >= 0:
                b = self.buf.find(b"#", a)
                if b >= 0 and len(self.buf) >= b + 3:
                    payload = self.buf[a + 1:b].decode(errors="replace")
                    self.buf = self.buf[b + 3:]
                    self.s.sendall(b"+")
                    return payload
            else:
                self.buf = b""
            try:
                data = self.s.recv(65536)
            except socket.timeout:
                raise GdbError("the GDB stub did not answer in time") from None
            if not data:
                raise GdbError("Dolphin closed the GDB connection")
            self.buf += data

    def _drain(self, quiet=0.3):
        """Drop what the stub sends after a stop (it repeats the stop reply)."""
        self.s.settimeout(quiet)
        try:
            while True:
                data = self.s.recv(65536)
                if not data:
                    break
                self.buf += data
        except socket.timeout:
            pass
        self.buf = b""

    def ask(self, payload):
        self._send(payload)
        return self._packet()

    # ---- CPU -------------------------------------------------------------------------------
    def cont(self):
        """Let the CPU run (no reply comes until it stops again)."""
        if not self.running:
            self._send("c")
            self.running = True

    def interrupt(self):
        """Stop the CPU; returns the PC from the stop reply. (gdb's own `interrupt` does not
        reach Dolphin's stub; the raw 0x03 byte does.)"""
        if self.running:
            self.s.sendall(b"\x03")
            self.running = False
            stop = self._packet()
            while not STOP.match(stop):
                stop = self._packet()
            self._drain()
            return int(STOP.match(stop).group(1), 16)
        return self._pc()

    def _pc(self):
        return int(self.ask("p40"), 16)

    # ---- the calls a scenario wants ---------------------------------------------------------
    @contextlib.contextmanager
    def paused(self):
        """Stop the CPU for the whole block: every read inside sees one frozen moment (a stack
        walk needs that). Blocks nest; the CPU runs on when the outermost one ends. Outside a
        block each call stops and resumes the CPU by itself."""
        self._holds += 1
        try:
            if self._holds == 1:
                self._stop_pc = self.interrupt()
            yield self
        finally:
            self._holds -= 1
            if self._holds == 0:
                self.cont()

    def pc(self):
        """The PC, read with the CPU stopped; the CPU runs on afterwards."""
        with self.paused():
            return self._stop_pc            # the CPU is stopped: it is still where it stopped

    def _reg(self, n):
        reply = self.ask(f"p{n:x}")
        if len(reply) != 8 or reply.startswith("E"):
            raise GdbError(f"reading register {n}: stub said {reply[:40]!r}")
        return int(reply, 16)

    def regs(self):
        """{"r0".."r31", "pc", "msr", "cr", "lr", "ctr", "xer"} as ints, read at one stop. Dolphin's
        stub numbers them: 0-31 the GPRs, 64 pc, 65 msr, 66 cr, 67 lr, 68 ctr, 69 xer
        (PowerPC/GDBStub.cpp, ReadRegister). Its "g" packet holds the GPRs only."""
        with self.paused():
            out = {f"r{i}": self._reg(i) for i in range(32)}
            out.update({name: self._reg(n) for name, n in REGS.items()})
        return out

    def peek(self, addr, length):
        """LENGTH bytes of guest memory at ADDR, read with the CPU stopped (it runs on after,
        unless inside `paused()`)."""
        with self.paused():
            out = bytearray()
            while len(out) < length:
                n = min(CHUNK, length - len(out))
                reply = self.ask(f"m{addr + len(out):x},{n:x}")
                if reply.startswith("E") or len(reply) != 2 * n:
                    raise GdbError(f"reading {n} bytes at {addr + len(out):08x}: stub said "
                                   f"{reply[:40]!r}")
                out += bytes.fromhex(reply)
            return bytes(out)

    def poke(self, addr, data):
        """Write DATA (bytes) to guest memory at ADDR, then read it back and check it (a write
        to an address outside RAM answers E00; a write the guest overwrites at once, or a page
        the stub cannot reach, shows in the read-back). Dolphin clears its instruction cache
        after the write, so code can be patched. Returns the number of bytes written."""
        data = bytes(data)
        with self.paused():
            for off in range(0, len(data), CHUNK):
                part = data[off:off + CHUNK]
                reply = self.ask(f"M{addr + off:x},{len(part):x}:{part.hex()}")
                if reply != "OK":
                    raise GdbError(f"writing {len(part)} bytes at {addr + off:08x}: stub said "
                                   f"{reply[:40]!r}")
            back = self.peek(addr, len(data)) if data else b""
        if back != data:
            raise GdbError(f"read-back at {addr:08x} differs: wrote {data[:16].hex()}, "
                           f"read {back[:16].hex()}")
        return len(data)

    def backtrace(self, elf=None, depth=16):
        """Walk the PPC EABI stack at one stop: the frame list [(pc, name_or_None, offset)],
        innermost first. Frame 0 is the PC; frame 1 the LR (the caller of a leaf function, or of
        a function that has not yet saved LR); then each saved LR at 4(sp) of the frame whose
        back chain is at 0(sp), starting from r1. The walk stops at a null or non-ascending back
        chain, an unreadable word, or DEPTH frames. ELF (a path) gives the names."""
        syms = symbols(elf) if elf else []
        with self.paused():
            r = self.regs()
            pcs = [r["pc"]]
            if r["lr"] and r["lr"] != r["pc"]:
                pcs.append(r["lr"])
            sp = r["r1"]
            while len(pcs) < depth:
                try:
                    chain = struct.unpack(">I", self.peek(sp, 4))[0]
                    if not chain or chain <= sp:
                        break
                    sp = chain
                    nxt = struct.unpack(">I", self.peek(sp + 4, 4))[0]
                except (GdbError, struct.error):
                    break
                if not nxt:
                    break
                pcs.append(nxt)
        out = []
        for pc in pcs[:depth]:
            hit = lookup(syms, pc)
            out.append((pc, hit[0] if hit else None, hit[1] if hit else None))
        return out

    def close(self):
        """Disconnect, with the CPU running (the stub has no detach)."""
        try:
            if not self.running:
                self.cont()
        except OSError:
            pass
        try:
            self.s.close()
        except OSError:
            pass


# ---- pictures ----------------------------------------------------------------------------
def yuyv_to_rgb(data, width, height):
    """Wii XFB (YUYV, two pixels per four bytes, limited range BT.601) to RGB bytes; the same
    conversion as hbc.py screen's."""
    if len(data) < width * height * 2:
        raise ValueError(f"{len(data)} bytes is less than a {width}x{height} YUYV frame")
    clamp = [0] * 1024
    for i in range(1024):
        clamp[i] = max(0, min(255, i - 384))           # index = value + 384
    rgb = bytearray(width * height * 3)
    o = 0
    for i in range(0, width * height * 2, 4):
        y0, u, y1, v = data[i] - 16, data[i + 1] - 128, data[i + 2] - 16, data[i + 3] - 128
        rv, g, bu = 1.596 * v, 0.392 * u + 0.813 * v, 2.017 * u
        for y in (y0, y1):
            c = 1.164 * y
            rgb[o] = clamp[int(c + rv) + 384]
            rgb[o + 1] = clamp[int(c - g) + 384]
            rgb[o + 2] = clamp[int(c + bu) + 384]
            o += 3
    return bytes(rgb)


def write_png(path, width, height, rgb):
    """An 8-bit RGB PNG, with no library."""
    def chunk(kind, body):
        c = kind + body
        return struct.pack(">I", len(body)) + c + struct.pack(">I", zlib.crc32(c) & 0xFFFFFFFF)
    rows = b"".join(b"\0" + rgb[y * width * 3:(y + 1) * width * 3] for y in range(height))
    png = (b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", width, height, 8, 2, 0, 0, 0))
           + chunk(b"IDAT", zlib.compress(rows, 6)) + chunk(b"IEND", b""))
    with open(path, "wb") as f:
        f.write(png)


# ---- the script ----------------------------------------------------------------------------
def main(argv=None):
    ap = argparse.ArgumentParser(
        prog="gdbstub.py", description="Stop Dolphin's CPU through its GDB stub after N seconds, "
        "print the PC, and optionally save the framebuffer as a PNG.",
        epilog="Example: python gdbstub.py 2345 --seconds 5 --xfb 0x80c00000 --png shot.png\n"
               "Start Dolphin first with -C Dolphin.General.GDBPort=2345 (it waits at the entry "
               "for this). Exit codes: 0 done; 1 the stub did not answer.",
        formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("port", type=int, help="Dolphin's GDB port")
    ap.add_argument("--seconds", type=float, default=3.0, help="let the CPU run this long first")
    ap.add_argument("--xfb", type=lambda s: int(s, 0), help="address of the framebuffer (YUYV)")
    ap.add_argument("--png", help="save the framebuffer here (with --xfb)")
    ap.add_argument("--width", type=int, default=640)
    ap.add_argument("--height", type=int, default=480)
    a = ap.parse_args(argv)
    if (a.xfb is None) != (a.png is None):
        ap.error("give --xfb and --png together")
    try:
        gdb = GdbStub(a.port)
        time.sleep(a.seconds)
        print(f"pc {gdb.pc():08x}")
        if a.png:
            data = gdb.peek(a.xfb, a.width * a.height * 2)
            write_png(a.png, a.width, a.height, yuyv_to_rgb(data, a.width, a.height))
            print(f"framebuffer at {a.xfb:08x} -> {a.png}")
        gdb.close()
    except GdbError as e:
        print(f"gdbstub: {e}", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
