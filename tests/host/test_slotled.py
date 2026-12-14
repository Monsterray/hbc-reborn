"""The slot light library (sdk/slotled) on a PC: brightness, the effect
builders and their limits (no step over 65535 ms), the step engine, the
timer's tick() period by period against the step engine (a steady off or
full stops it; a flash over an effect is extended, never cut short, hands
back to the held level and lets the effect run on beneath it), the
SYSCONF patcher and libogc's copy (a 2-byte IPL.IDL only), slotled_init's
results (no pin, no alarm), and that slotled.c uses no register behind
AHBPROT.

Times are what slotled's timer counts on the Wii (4 ms periods), so a
level here is the level the light shows at that moment there."""

import pathlib
import re
import struct
import subprocess
import sys
import tempfile
import unittest

root = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(root / "tests" / "lib"))
import testenv  # noqa: E402,F401  tools/ and every test layer on sys.path
import hostcc  # noqa: E402

E_NO_PIN, E_ARG, E_FORMAT, E_TOO_LONG, E_NO_ALARM = -1, -2, -5, -6, -7


def sysconf(entries):
    """A SYSCONF as the Wii lays it out: "SCv0", the count, the offsets
    (one more than the count: the end), the entries, zero padding and
    "SCed" at the end of 0x4000 bytes."""
    body = b""
    first = 6 + 2 * (len(entries) + 1)
    offsets = []
    for typ, name, value in entries:
        offsets.append(first + len(body))
        head = bytes([typ << 5 | (len(name) - 1)]) + name
        if typ == 2:
            head += bytes([len(value) - 1])
        body += head + value
    offsets.append(first + len(body))
    data = b"SCv0" + struct.pack(">H", len(entries)) + struct.pack(">%dH" % len(offsets), *offsets)
    data += body
    return data + bytes(0x4000 - 4 - len(data)) + b"SCed"


def entries(idl):
    return [(3, b"IPL.LNG", b"\x01"), (2, b"IPL.NIK", b"\x00W\x00i\x00i" + bytes(16)),
            (2, b"IPL.IDL", idl), (5, b"IPL.CB", b"\0\0\0\7")]


@hostcc.requires_cc
class SlotledTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.tmp = tempfile.TemporaryDirectory()
        cls.dir = pathlib.Path(cls.tmp.name)
        cls.exe = hostcc.build("slotled_host", ["-std=c99", "-O2", "-Wall", "-Wextra", "-Werror",
                                                "-Wno-unused-parameter", "-D_CRT_SECURE_NO_WARNINGS",
                                                "-I", root / "tests/host/slotled_host/ogc_stub",
                                                "-I", root / "tests/host/ogc_common",
                                                root / "tests/host/slotled_host/main.c"])

    @classmethod
    def tearDownClass(cls):
        cls.tmp.cleanup()

    def run_host(self, *args):
        return subprocess.run([str(self.exe), *map(str, args)], check=True,
                              capture_output=True, text=True).stdout.split("\n")[:-1]

    def steps(self, *args):
        out = [l for l in self.run_host("steps", *args) if not l.startswith("chars")]
        if out and out[0].startswith("error"):
            return int(out[0].split()[1])
        return [tuple(map(int, l.split())) for l in out]

    def at(self, kind, repeat, start, times):
        out = self.run_host("at", *kind, "--", repeat, start, *times)
        return [tuple(map(int, l.split())) for l in out if not l.startswith("chars")]

    # ---- No AHBPROT --------------------------------------------------------

    def test_needs_no_ahbprot(self):
        # README, "What needs AHBPROT": nothing. slotled.c's code names no
        # Hollywood register behind AHBPROT (0x0d8xxxxx, or 0xcd8xxxxx uncached).
        src = (root / "sdk/slotled/slotled.c").read_text()
        code = re.sub(r"/\*.*?\*/|//[^\n]*", "", src, flags=re.S)
        self.assertEqual(re.findall(r"0x[0c]d8[0-9a-f]{5}", code, re.I), [])

    # ---- Brightness -------------------------------------------------------

    def test_duty_is_level_squared_never_too_short_to_see_or_to_time(self):
        def want(level):
            if level == 0:
                return 0
            us = max(-(-level * level * 4000 // 65025), 20)  # level squared of 4000 us, rounded up
            # Within 100 us of the period's end the off-edge alarm would race
            # the next period: full on instead.
            return 4000 if us > 4000 - 100 else us

        duties = [int(l) for l in self.run_host("duty")]
        self.assertEqual(duties, [want(level) for level in range(256)])
        # The same at a glance: off, the shortest seen, half the level a
        # quarter of the time, full near the end and at the end.
        self.assertEqual([duties[l] for l in (0, 1, 2, 128, 251, 252, 254, 255)],
                         [0, 20, 20, 1008, 3876, 4000, 4000, 4000])

    # ---- Builders ---------------------------------------------------------

    def test_blink(self):
        self.assertEqual(self.steps("blink", 200, 100, 300), [(200, 0, 100), (0, 0, 300)])
        self.assertEqual(self.steps("blink", 200, 100, 0), [(200, 0, 100)])
        self.assertEqual(self.steps("blink", 256, 100, 100), E_ARG)
        self.assertEqual(self.steps("blink", 255, 0, 100), E_ARG)

    def test_a_step_is_at_most_65535_ms(self):
        self.assertEqual(self.steps("blink", 255, 65535, 0), [(255, 0, 65535)])
        self.assertEqual(self.steps("blink", 255, 65536, 0), E_ARG)
        # Two dark steps that would join into one over 65535 ms stay two.
        self.assertEqual(self.steps("blink", 0, 60000, 60000), [(0, 0, 60000), (0, 0, 60000)])
        # ...and a join must not wrap round to a short step.
        self.assertEqual(self.steps("blink", 0, 1, 4294967295), E_ARG)
        # The longest effects slotled.h gives.
        self.assertEqual(self.steps("pulse", 0, 255, 131070), [(255, 1, 65535), (0, 1, 65535)])
        self.assertEqual(self.steps("pulse", 0, 255, 131071), E_ARG)
        self.assertEqual(self.steps("heart", 255, 66135)[-1], (0, 0, 65535))
        self.assertEqual(self.steps("heart", 255, 66136), E_ARG)
        self.assertEqual(self.steps("morse", "E", 255, 9362)[-1], (0, 0, 65534))

    def test_pulse_fades_up_and_down(self):
        self.assertEqual(self.steps("pulse", 10, 250, 2001), [(250, 1, 1000), (10, 1, 1001)])

    def test_heartbeat(self):
        self.assertEqual(self.steps("heart", 255, 1000),
                         [(255, 0, 80), (0, 1, 140), (255, 0, 80), (0, 1, 300), (0, 0, 400)])
        self.assertEqual(len(self.steps("heart", 255, 600)), 4)
        self.assertEqual(self.steps("heart", 255, 599), E_ARG)

    def test_morse_timing(self):
        # SOS: dot 1, dash 3, 1 between marks, 3 between letters, 7 after.
        u = 50
        marks = [1, 1, 1, 3, 3, 3, 1, 1, 1]
        gaps = [1, 1, 3, 1, 1, 3, 1, 1, 7]
        want = []
        for m, g in zip(marks, gaps):
            want += [(255, 0, m * u), (0, 0, g * u)]
        self.assertEqual(self.steps("morse", "sos", 255, u), want)

    def test_morse_words_and_unknown_characters(self):
        out = self.run_host("steps", "morse", "E  E#E", 9, 10)
        self.assertEqual(out[0], "chars 6")
        steps = [tuple(map(int, l.split())) for l in out[1:]]
        # Spaces and '#' are word gaps; several in a row are still one.
        self.assertEqual(steps, [(9, 0, 10), (0, 0, 70), (9, 0, 10), (0, 0, 70),
                                 (9, 0, 10), (0, 0, 70)])

    def test_morse_too_long_or_too_slow(self):
        self.assertEqual(self.steps("morse", "0" * 60, 255, 10), E_TOO_LONG)
        self.assertEqual(self.steps("morse", "E", 255, 9363), E_ARG)   # 7 units over 65535 ms

    # ---- The step engine --------------------------------------------------

    def test_fade_from_the_level_shown_at_start(self):
        # A pulse starts from whatever was showing, not from `lo`.
        got = self.at(("pulse", 0, 200, 1000), 0, 100, [0, 250, 500, 750, 1000, 1500])
        self.assertEqual(got, [(100, 0), (150, 0), (200, 0), (100, 0), (0, 0), (200, 0)])

    def test_repeat_ends_on_the_last_level(self):
        got = self.at(("blink", 255, 100, 100), 3, 0, [0, 99, 100, 599, 600, 10 ** 12])
        self.assertEqual(got, [(255, 0), (255, 0), (0, 0), (0, 0), (0, 1), (0, 1)])

    def test_forever(self):
        got = self.at(("blink", 255, 100, 100), 0, 0, [200 * 10 ** 10, 200 * 10 ** 10 + 100])
        self.assertEqual(got, [(255, 0), (0, 0)])

    def test_zero_length_steps(self):
        self.assertEqual(self.at(("raw", "10,0,0", "20,0,0"), 1, 5, [0, 1]), [(20, 1), (20, 1)])
        self.assertEqual(self.at(("raw", "10,0,0", "20,1,10"), 1, 5, [0, 5]), [(10, 0), (15, 0)])

    # ---- The timer, period by period --------------------------------------

    def tick(self, held, kind, repeat, *script):
        """(level shown, timer stops) for each 4 ms period."""
        out = self.run_host("tick", held, *kind, "--", repeat, *script)
        return [tuple(map(int, l.split())) for l in out if not l.startswith("chars")]

    def test_the_timer_gives_the_step_engines_levels(self):
        # Period k shows slotled_effect_level at 4k ms, from the level held
        # before the effect started.
        for kind, repeat, start in ((("pulse", 0, 200, 1000), 0, 100),
                                    (("pulse", 30, 250, 998), 2, 0),
                                    (("heart", 255, 700), 3, 40),
                                    (("morse", "sos", 200, 9), 1, 255),
                                    (("blink", 255, 3, 2), 0, 0),
                                    (("raw", "10,0,0", "90,1,10", "0,0,0", "200,1,7", "5,0,1"), 4, 77)):
            with self.subTest(kind=kind):
                periods = 700
                want = [l for l, _ in self.at(kind, repeat, start, [4 * k for k in range(periods)])]
                got = [l for l, _ in self.tick(start, kind, repeat, periods)]
                self.assertEqual(got, want)

    def test_a_steady_off_or_full_stops_the_timer(self):
        # A steady 0 or 255 costs nothing: the timer stops once it holds.
        self.assertEqual(self.tick(0, ("raw", "255,0,4"), 1, 3), [(255, 0), (255, 1), (255, 1)])
        self.assertEqual(self.tick(255, ("raw", "0,0,4"), 1, 2), [(0, 0), (0, 1)])
        self.assertEqual(self.tick(0, ("raw", "128,0,4"), 1, 3), [(128, 0)] * 3)
        # A finite blink ends on its last level and stops there.
        self.assertEqual(self.tick(0, ("blink", 255, 4, 4), 2, 5),
                         [(255, 0), (0, 0), (255, 0), (0, 0), (0, 1)])

    def test_a_flash_over_a_held_level_hands_back_to_it(self):
        # The 1.15.13 bug: a full flash over 24 stopped the timer with the
        # pin on. 40 ms is 10 periods of 255, then 24 again, still ticking.
        got = self.tick(0, ("raw", "24,0,4"), 1, 2, "flash", 255, 40, 12)
        self.assertEqual(got[:2], [(24, 0), (24, 0)])
        self.assertEqual(got[2:12], [(255, 0)] * 10)
        self.assertEqual(got[12:], [(24, 0), (24, 0)])

    def test_a_flash_over_off_ends_and_stops(self):
        got = self.tick(0, ("raw", "0,0,4"), 1, 2, "flash", 200, 9, 4)
        # 9 ms is three periods (rounded up), then off and stopped.
        self.assertEqual(got[2:], [(200, 0)] * 3 + [(0, 1)])

    def test_a_flash_is_extended_never_cut_short(self):
        got = self.tick(0, ("raw", "0,0,4"), 1, 2, "flash", 255, 40, 5, "flash", 255, 8, 6)
        self.assertEqual(got[2:], [(255, 0)] * 10 + [(0, 1)])

    def test_the_effect_runs_on_beneath_a_flash(self):
        # A 100 ms on, 100 ms off blink: 25 periods each. A 20 ms flash of 0
        # hides the first 5; the blink's time keeps going under it.
        got = self.tick(0, ("blink", 255, 100, 100), 0, "flash", 0, 20, 30)
        self.assertEqual(got, [(0, 0)] * 5 + [(255, 0)] * 20 + [(0, 0)] * 5)

    # ---- SYSCONF ----------------------------------------------------------

    def patch(self, data, set_to):
        path = self.dir / "SYSCONF"
        path.write_bytes(data)
        old = int(self.run_host("sysconf", path, set_to)[0])
        return old, path.read_bytes()

    def test_reads_and_sets_only_that_byte(self):
        data = sysconf(entries(b"\x01\x02"))         # shutdown mode, Slot illumination
        old, new = self.patch(data, 1)
        self.assertEqual(old, 2)
        want = bytearray(data)
        want[data.index(b"IPL.IDL") + 7 + 1 + 1] = 1
        self.assertEqual(new, bytes(want))

    def test_only_two_bytes(self):
        # The Wii Menu reads IPL.IDL only as 2 bytes and replaces any other
        # size (ReVa on the 4.3U Menu). Before slotled 1.1.3 a 3-byte entry
        # (WiiBrew's) was read and written at its third byte, a value the
        # Menu never reads.
        bad = sysconf(entries(b"\x01\x00\x02"))
        self.assertEqual(self.patch(bad, 1), (E_FORMAT, bad))

    def test_read_only(self):
        data = sysconf(entries(b"\x00\x01"))
        self.assertEqual(self.patch(data, -1), (1, data))

    def test_refuses_what_the_wii_would_not_write(self):
        good = sysconf(entries(b"\x00\x01"))
        for bad in (b"SCv1" + good[4:],                         # magic
                    sysconf(entries(b"\x00\x01")[:2]),          # no IPL.IDL
                    sysconf(entries(b"\x00\x03")),              # value out of range
                    sysconf(entries(b"\x00")),                  # one byte
                    sysconf([(3, b"IPL.IDL", b"\x01")]),        # not an array
                    good[:40]):                                 # offsets past the end
            self.assertEqual(self.patch(bad, 2), (E_FORMAT, bad))

    def test_libogc_copy_only_two_bytes(self):
        # slotled_save_level puts the new byte in libogc's copy too
        # (conf_copy), only into a 2-byte IPL.IDL as in the file. Before
        # slotled 1.2.0 a 3-byte one got it at its third byte.
        self.assertEqual(self.run_host("conf", 1, 1, 2), ["1", "1"])
        self.assertEqual(self.run_host("conf", 1, 1, 0, 2), ["1", "0", "2"])
        self.assertEqual(self.run_host("conf", 1, 2), ["2"])

    # ---- slotled_init -----------------------------------------------------

    def test_init_says_which_it_lacks(self):
        # HW_GPIOB_DIR without the pin: E_NO_PIN. No alarm left for the
        # period or the off edge: E_NO_ALARM (E_NO_PIN before slotled 1.2.0).
        self.assertEqual(self.run_host("init", 2, 0), [str(E_NO_PIN)])
        self.assertEqual(self.run_host("init", 0, 0x20), [str(E_NO_ALARM)])
        self.assertEqual(self.run_host("init", 1, 0x20), [str(E_NO_ALARM)])
        self.assertEqual(self.run_host("init", 2, 0x20), ["0"])


if __name__ == "__main__":
    unittest.main()
