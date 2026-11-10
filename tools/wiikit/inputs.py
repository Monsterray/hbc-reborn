# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Monty Perrotti (wii-bench)
"""Controllers for a Dolphin run: none, a scripted pad, or the host keyboard.

  none      (default without a scenario that presses anything) every emulated controller is
            unbound, so a run never reads the keyboard or mouse of whoever is at the PC.
  script    a DSU (cemuhook) pad served from this process on a free UDP port. Dolphin's
            DSU client feeds it to Wii Remote 1, GameCube pad 1, or both (the Dolphin
            target's `controller` option). run.press/hold/release/stick drive it.
  keyboard  Dolphin's own defaults: Wii Remote 1 and GC pad 1 on the host keyboard. For a
            person playing in a shown window; never for an unattended run.

One button name presses the same DSU button on both controllers:

  name      Wii Remote   GC pad    DSU button
  A         A            A         Cross
  B         B            B         Circle
  1 / X     1            X         Square
  2 / Y     2            Y         Triangle
  Minus/L   -            L         L1
  Plus/R    +            R         R1
  Home      Home         Start     PS        (Start is also accepted)
  Z         -            Z         Options
  Up Down Left Right: the D-pad on both.  run.stick(x, y): the GC main stick and the Wii
  Remote's pointer (IR), -1..1.

The DSU wire format follows hbc-reborn's tools/dsu_pad.py, which drives Dolphin this way in
hbc-reborn's Dolphin tests; Dolphin reads the server list from Config/DSUClient.ini
(DualShockUDPClient.Server.Entries, "name:address:port;").
"""
import socket
import struct
import threading
import time
import zlib

BUTTONS = {
    "A": "Cross", "B": "Circle", "1": "Square", "X": "Square", "2": "Triangle", "Y": "Triangle",
    "Minus": "L1", "L": "L1", "Plus": "R1", "R": "R1", "Home": "PS", "Start": "PS",
    "Z": "Options", "Up": "PadN", "Down": "PadS", "Left": "PadW", "Right": "PadE",
}
PAD = "wiikit"

# Unbound: Device "None/0/Unbound" matches no device; Wii Remote Source 0 = none.
NONE_INI = {
    "GCPadNew.ini": "".join(f"[GCPad{i}]\nDevice = None/0/Unbound\n" for i in range(1, 5)),
    "GCKeyNew.ini": "".join(f"[GCKeyboard{i}]\nDevice = None/0/Unbound\n" for i in range(1, 5)),
    "WiimoteNew.ini": "".join(f"[Wiimote{i}]\nSource = 0\nDevice = None/0/Unbound\n" for i in range(1, 5))
                      + "[BalanceBoard]\nSource = 0\n",
}


def script_ini(port, controller="wiimote"):
    """Config files that put the DSU pad on Wii Remote 1 (emulated), GC pad 1, or both."""
    if controller not in ("wiimote", "gcpad", "both"):
        raise ValueError(f"controller is wiimote, gcpad or both, not {controller!r}")
    dev = f"Device = DSUClient/0/{PAD}\n"
    wiimote = ("[Wiimote1]\nSource = 1\n" + dev +
               "Buttons/A = Cross\nButtons/B = Circle\nButtons/1 = Square\nButtons/2 = Triangle\n"
               "Buttons/- = L1\nButtons/+ = R1\nButtons/Home = PS\n"
               "D-Pad/Up = `Pad N`\nD-Pad/Down = `Pad S`\nD-Pad/Left = `Pad W`\nD-Pad/Right = `Pad E`\n"
               "IR/Up = `Right Y+`\nIR/Down = `Right Y-`\nIR/Left = `Right X-`\nIR/Right = `Right X+`\n"
               + "".join(f"[Wiimote{i}]\nSource = 0\nDevice = None/0/Unbound\n" for i in range(2, 5))
               + "[BalanceBoard]\nSource = 0\n")
    gcpad = ("[GCPad1]\n" + dev +
             "Buttons/A = Cross\nButtons/B = Circle\nButtons/X = Square\nButtons/Y = Triangle\n"
             "Buttons/Z = Options\nButtons/Start = PS\nTriggers/L = L1\nTriggers/R = R1\n"
             "D-Pad/Up = `Pad N`\nD-Pad/Down = `Pad S`\nD-Pad/Left = `Pad W`\nD-Pad/Right = `Pad E`\n"
             "Main Stick/Up = `Right Y+`\nMain Stick/Down = `Right Y-`\n"
             "Main Stick/Left = `Right X-`\nMain Stick/Right = `Right X+`\n"
             + "".join(f"[GCPad{i}]\nDevice = None/0/Unbound\n" for i in range(2, 5)))
    if controller == "gcpad":
        wiimote = NONE_INI["WiimoteNew.ini"]
    elif controller == "wiimote":
        gcpad = NONE_INI["GCPadNew.ini"]
    return {"WiimoteNew.ini": wiimote, "GCPadNew.ini": gcpad, "GCKeyNew.ini": NONE_INI["GCKeyNew.ini"],
            "DSUClient.ini": f"[Server]\nEnabled = True\nEntries = {PAD}:127.0.0.1:{port};\n"}


class DSUPad:
    """A DSU server with one pad, on 127.0.0.1 and a free port, in a background thread."""
    UID = 0x57494B54  # 'WIKT'

    def __init__(self):
        self.sock = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        self.sock.bind(("127.0.0.1", 0))
        self.sock.settimeout(0.01)
        self.port = self.sock.getsockname()[1]
        self.pressed, self.rx, self.ry = set(), 0.0, 0.0
        self.clients, self.counter = {}, 0
        self.lock, self.done = threading.Lock(), threading.Event()
        self.thread = threading.Thread(target=self._serve, daemon=True)
        self.thread.start()

    def close(self):
        self.done.set()
        self.thread.join(1)
        self.sock.close()

    def connected(self):
        with self.lock:
            return any(time.monotonic() - t < 5 for t in self.clients.values())

    def set(self, add=None, remove=None):
        with self.lock:
            if add:
                self.pressed.add(BUTTONS[add])
            if remove:
                self.pressed.discard(BUTTONS[remove])

    def stick(self, x, y):
        with self.lock:
            self.rx, self.ry = max(-1.0, min(1.0, x)), max(-1.0, min(1.0, y))

    def _message(self, mtype, body):
        raw = struct.pack("<4sHHII", b"DSUS", 1001, 4 + len(body), 0, self.UID) + struct.pack("<I", mtype) + body
        return raw[:8] + struct.pack("<I", zlib.crc32(raw) & 0xffffffff) + raw[12:]

    def _data(self):
        self.counter += 1
        with self.lock:
            b, rx, ry = set(self.pressed), self.rx, self.ry
        s1 = (0x08 if "Options" in b else 0) | (0x10 if "PadN" in b else 0) | \
             (0x20 if "PadE" in b else 0) | (0x40 if "PadS" in b else 0) | (0x80 if "PadW" in b else 0)
        s2 = (0x04 if "L1" in b else 0) | (0x08 if "R1" in b else 0) | (0x10 if "Triangle" in b else 0) | \
             (0x20 if "Circle" in b else 0) | (0x40 if "Cross" in b else 0) | (0x80 if "Square" in b else 0)
        analog = lambda n: 255 if n in b else 0  # noqa: E731
        stick = lambda v: max(0, min(255, int(round(128 + v * 127))))  # noqa: E731
        body = struct.pack("<BBBB6sB", 0, 2, 2, 2, bytes([0, 0, 0, 0, 0, 1]), 5)
        body += struct.pack("<BIBBBB", 1, self.counter, s1, s2, 1 if "PS" in b else 0, 0)
        body += struct.pack("<BBBB", 128, 128, stick(rx), 255 - stick(ry))
        body += bytes([analog("PadW"), analog("PadS"), analog("PadE"), analog("PadN"),
                       analog("Square"), analog("Cross"), analog("Circle"), analog("Triangle"),
                       analog("R1"), analog("L1"), 0, 0])
        body += bytes(12)
        body += struct.pack("<Q6f", int(time.time() * 1e6), 0.0, 1.0, 0.0, 0.0, 0.0, 0.0)
        return self._message(0x100002, body)

    def _serve(self):
        next_send = 0.0
        while not self.done.is_set():
            try:
                data, addr = self.sock.recvfrom(1024)
                if len(data) >= 20 and data[:4] == b"DSUC":
                    mtype = struct.unpack_from("<I", data, 16)[0]
                    if mtype == 0x100000:
                        self.sock.sendto(self._message(0x100000, struct.pack("<HH", 1001, 0)), addr)
                    elif mtype == 0x100001:
                        n = struct.unpack_from("<I", data, 20)[0]
                        for pad in data[24:24 + min(n, 4)]:
                            self.sock.sendto(self._message(0x100001, struct.pack(
                                "<BBBB6sBB", pad, 2 if pad == 0 else 0, 2, 2,
                                bytes([0, 0, 0, 0, 0, 1 + pad]), 5, 0)), addr)
                    elif mtype == 0x100002:
                        with self.lock:
                            self.clients[addr] = time.monotonic()
            except socket.timeout:
                pass
            except OSError:            # Windows: an earlier send's "port unreachable"
                if self.done.is_set():
                    return
            now = time.monotonic()
            if now >= next_send:
                next_send = now + 0.008
                with self.lock:
                    live = [a for a, t in self.clients.items() if now - t < 5]
                msg = self._data()
                for a in live:
                    try:
                        self.sock.sendto(msg, a)
                    except OSError:
                        pass
