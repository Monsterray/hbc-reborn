# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Monty Perrotti (wii-bench)
"""Dolphin's emulated USB Gecko: read what an app prints to it, over TCP.

Moved into the kit from usbloadergx/scripts/gecko_log.py (same author).

Dolphin side (Dolphin source, Source/Core/Core):
  - The device is on when EXI slot B is the USB Gecko: setting Dolphin.Core.SlotB (MAIN_SLOT_B,
    Config/MainSettings.cpp) = 7, the value of EXIDeviceType::Gecko (HW/EXI/EXI_Device.h: Dummy 0,
    MemoryCard 1, MaskROM 2, AD16 3, Microphone 4, Ethernet 5, Baseboard 6, Gecko 7). The kit
    passes `-C Dolphin.Core.SlotB=7`.
  - Dolphin listens on TCP 55020 (0xd6ec, "dolphin gecko") or the next free port up to 55030
    (HW/EXI/EXI_DeviceGecko.cpp, GeckoConnectionWaiter: ten retries). Which port a Dolphin got
    is shown only in its on-screen message, so a reader finds its own by looking for a port
    that was free before it started and is taken after (`free_ports`, `GeckoReader`).
  - It keeps what the app sends until the first client connects, so the reader may start late.
    It serves one client at a time.
  - The app sends through gprintf / USBGeckoOutput (libogc's usbgecko); an app that never
    selects the Gecko prints nothing here.

Library:

    before = free_ports()                      # before Dolphin starts
    ...start Dolphin with SlotB=7...
    g = GeckoReader(before)                    # background thread; connects when the port appears
    new_text = g.read()                        # the lines since the last call
    g.close()                                  # g.raw is every byte received

Script (Dolphin already running with SlotB=7):

    python gecko.py OUTFILE [--seconds 600] [--port 55020]
"""
import argparse
import socket
import sys
import threading
import time

FIRST, LAST = 55020, 55030


def free_ports(host=""):
    """The ports of the Gecko range that nothing listens on now (checked by binding, never by
    connecting: a connection would take the app's buffered output). It binds every address, as
    Dolphin's listener does: on Windows a bind to 127.0.0.1 succeeds beside a listener on
    0.0.0.0 (seen 2026-11-09: Dolphin on 0.0.0.0:55020, and 127.0.0.1:55020 still bound)."""
    free = set()
    for port in range(FIRST, LAST + 1):
        s = socket.socket()
        try:
            s.bind((host, port))
            free.add(port)
        except OSError:
            pass
        finally:
            s.close()
    return free


class GeckoReader:
    """Reads a Dolphin's Gecko stream on a thread. BEFORE is free_ports() from before that
    Dolphin started: the first of those ports that is taken now is the Dolphin's (None: try
    every port of the range, for a Dolphin started earlier). PORT forces one port."""

    def __init__(self, before=None, port=None, cap_bytes=None):
        self.before, self.port, self.cap = before, port, cap_bytes
        self.raw = bytearray()
        self.error, self.capped = None, False
        self._lock = threading.Lock()
        self._pending = ""             # text read, not yet returned by read()
        self._partial = ""             # the unfinished last line
        self._stop = threading.Event()
        self.thread = threading.Thread(target=self._run, daemon=True, name="gecko")
        self.thread.start()

    def _candidates(self):
        if self.port:
            return [self.port]
        if self.before is None:
            return list(range(FIRST, LAST + 1))
        now_free = free_ports()
        return [p for p in sorted(self.before) if p not in now_free]

    def _run(self):
        sock = None
        while sock is None and not self._stop.is_set():
            for port in self._candidates():
                try:
                    sock = socket.create_connection(("127.0.0.1", port), timeout=1)
                    self.port = port
                    break
                except OSError:
                    continue
            if sock is None:
                time.sleep(0.2)
        if sock is None:
            return
        sock.settimeout(0.5)
        with sock:
            while not self._stop.is_set():
                try:
                    data = sock.recv(4096)
                except socket.timeout:
                    continue
                except OSError:
                    break
                if not data:
                    break
                with self._lock:
                    if self.cap is not None and len(self.raw) + len(data) > self.cap:
                        data = data[:max(0, self.cap - len(self.raw))]
                        self.capped = True
                        self._stop.set()
                    self.raw += data
                    self._partial += data.decode("utf-8", "replace").replace("\r\n", "\n").replace("\r", "\n")
                    cut = self._partial.rfind("\n") + 1
                    self._pending += self._partial[:cut]
                    self._partial = self._partial[cut:]

    @property
    def connected(self):
        return self.port is not None and self.thread.is_alive()

    def read(self, prefix="gecko: "):
        """The complete lines received since the last call, each starting with PREFIX."""
        with self._lock:
            text, self._pending = self._pending, ""
        return "".join(prefix + line + "\n" for line in text.splitlines())

    def close(self):
        """Stop reading; an unfinished last line is kept in raw (and returned by read())."""
        self._stop.set()
        self.thread.join(5)
        with self._lock:
            if self._partial:
                self._pending += self._partial + "\n"
                self._partial = ""


def main(argv=None):
    ap = argparse.ArgumentParser(
        prog="gecko.py", description="Save what an app prints to Dolphin's emulated USB Gecko.",
        epilog="Example: python gecko.py gecko.log --seconds 60\n"
               "Dolphin needs -C Dolphin.Core.SlotB=7. With several Dolphins running, give the "
               "--port of the one to read. Exit codes: 0 saved; 1 no listener found.",
        formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("outfile")
    ap.add_argument("--seconds", type=float, default=600.0)
    ap.add_argument("--port", type=int, help=f"{FIRST}-{LAST}; default: the first that answers")
    a = ap.parse_args(argv)
    g = GeckoReader(port=a.port)
    end = time.monotonic() + a.seconds
    while time.monotonic() < end and g.thread.is_alive():
        time.sleep(0.2)
    g.close()
    if g.port is None:
        print(f"gecko: no USB Gecko listener on 127.0.0.1:{FIRST}-{LAST} (is Core.SlotB=7 set?)",
              file=sys.stderr)
        return 1
    with open(a.outfile, "wb") as f:
        f.write(bytes(g.raw))
    print(f"{a.outfile}: {len(g.raw)} bytes from port {g.port}", file=sys.stderr)
    return 0


if __name__ == "__main__":
    sys.exit(main())
