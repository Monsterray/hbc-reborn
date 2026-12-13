"""Build sdk/wiispk on the host and check its WAV reader, resampler, ADPCM
encoder and timer tick: a 44.1 kHz stereo WAV with a 1 kHz tone and a 4.6 kHz
tone (which would fold onto 1.4 kHz at 6 kHz without the low-pass) must come
out as 6 kHz mono with the 1 kHz tone kept, the 4.6 kHz one gone, and the
encoder at least as good as libogc's; and the speaker's decoder, fed what the
tick sent, must end where the encoder did, after odd-length sounds and after a
failed send."""

import math
import os
import pathlib
import struct
import subprocess
import sys
import tempfile
import unittest
import wave

root = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(root / "tests" / "lib"))
import hostcc  # noqa: E402


def write_wav(path, seconds=1.5, rate=44100):
    frames = bytearray()
    for i in range(int(seconds * rate)):
        t = i / rate
        v = 0.4 * math.sin(2 * math.pi * 1000 * t) + 0.4 * math.sin(2 * math.pi * 4600 * t)
        s = int(v * 32767)
        frames += struct.pack("<hh", s, s)
    with wave.open(str(path), "wb") as w:
        w.setnchannels(2)
        w.setsampwidth(2)
        w.setframerate(rate)
        w.writeframes(bytes(frames))


def riff(path, tag, channels, bits, frames, rate=44100, chunks=b"", extensible=False):
    """A WAV file by hand: format tag (1 PCM, 3 float), raw frame bytes, and
    any chunks to put before "fmt "."""
    align = channels * bits // 8
    fmt = struct.pack("<HHIIHH", 0xFFFE if extensible else tag, channels, rate, rate * align, align, bits)
    if extensible:
        fmt += struct.pack("<HHI", 22, bits, 0) + struct.pack("<H", tag) + bytes(14)
    body = b"WAVE" + chunks + b"fmt " + struct.pack("<I", len(fmt)) + fmt
    body += b"data" + struct.pack("<I", len(frames)) + frames
    pathlib.Path(path).write_bytes(b"RIFF" + struct.pack("<I", len(body)) + body)


def tone(seconds=1.0, rate=44100):
    """A 1 kHz tone at 0.8 of full scale, as floats."""
    return [0.8 * math.sin(2 * math.pi * 1000 * i / rate) for i in range(int(seconds * rate))]


@hostcc.requires_cc
class WiiSpkTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        host = root / "tests/host/wiispk_host"
        cls.tmp = tempfile.TemporaryDirectory()
        cls.exe = hostcc.build("wiispk_test", ["-O2", "-Wall", "-Werror", "-D_CRT_SECURE_NO_WARNINGS",
                                               "-Wno-deprecated-declarations", "-Wno-unused-function",
                                               "-I", host / "include", "-I", root / "tests/host/ogc_common",
                                               host / "test.c",
                                               *([] if os.name == "nt" else ["-lm"])])

    @classmethod
    def tearDownClass(cls):
        cls.tmp.cleanup()

    def run_test(self, *args):
        out = subprocess.run([str(self.exe), *map(str, args)], capture_output=True, text=True, timeout=60).stdout
        return {k: float(x) for k, x in (line.split("=") for line in out.split())}

    def test_wav_resample_encode(self):
        wav = pathlib.Path(self.tmp.name, "in.wav")
        write_wav(wav)
        v = self.run_test("wav", wav)
        self.assertAlmostEqual(v["samples"], 9000, delta=60)          # 1.5 s at 6 kHz
        self.assertAlmostEqual(v["peak"], 24576, delta=300)           # scaled to 3/4
        self.assertGreater(v["tone_1000"], 8000)
        # The 4.6 kHz tone, folded to 1.4 kHz, is at least 40 dB under the 1 kHz one.
        self.assertLess(20 * math.log10(v["alias_1400"] / v["tone_1000"]), -40)
        self.assertGreater(v["snr_ours_shiftadd"], 15)
        self.assertGreater(v["snr_ours_ffmpeg"], 15)
        self.assertGreaterEqual(v["snr_ours_shiftadd"], v["snr_libogc_shiftadd"])

    def test_wav_formats(self):
        """Every sample format the reader takes, in a plain and an EXTENSIBLE
        header, mono and stereo, with an odd-sized chunk before "fmt ": each
        comes out as the 16-bit mono file's 1 kHz tone, peak at 3/4 of full
        scale."""
        x = tone()
        ref = None
        enc = {
            8: lambda v: bytes([int(v * 127) + 128]),
            16: lambda v: struct.pack("<h", int(v * 32767)),
            24: lambda v: struct.pack("<i", int(v * 8388607))[:3],
            32: lambda v: struct.pack("<i", int(v * 2147483647)),
            "float": lambda v: struct.pack("<f", v),
        }
        odd_chunk = b"LIST" + struct.pack("<I", 3) + b"abc" + b"\0"
        for fmt, pack in sorted(enc.items(), key=lambda e: e[0] != 16):   # 16-bit mono first: the reference
            for channels in (1, 2):
                for extensible in (False, True):
                    with self.subTest(fmt=fmt, channels=channels, extensible=extensible):
                        tag, bits = (3, 32) if fmt == "float" else (1, fmt)
                        wav = pathlib.Path(self.tmp.name, f"f{fmt}_{channels}_{extensible}.wav")
                        riff(wav, tag, channels, bits, b"".join(pack(v) * channels for v in x),
                             chunks=odd_chunk, extensible=extensible)
                        v = self.run_test("wav", wav)
                        self.assertAlmostEqual(v["samples"], 6000, delta=60)
                        self.assertAlmostEqual(v["peak"], 24576, delta=300)
                        ref = ref or v["tone_1000"]
                        self.assertGreater(ref, 15000)                     # the tone, not noise
                        self.assertAlmostEqual(v["tone_1000"], ref, delta=ref * 0.01)
                        self.assertLess(v["alias_1400"], 50)

    def test_wav_refused(self):
        good = pathlib.Path(self.tmp.name, "good.wav")
        riff(good, 1, 1, 16, bytes(2000))
        data = good.read_bytes()
        for name, body in (("cut in RIFF", data[:10]), ("cut in fmt", data[:30]), ("no data", data[:36]),
                           ("not WAVE", data[:8] + b"AVI " + data[12:])):
            with self.subTest(name):
                bad = pathlib.Path(self.tmp.name, "bad.wav")
                bad.write_bytes(body)
                self.assertEqual(self.run_test("wav", bad), {"error": 22})
        for name, tag, bits in (("ADPCM", 2, 4), ("12-bit", 1, 12), ("64-bit float", 3, 64)):
            with self.subTest(name):
                bad = pathlib.Path(self.tmp.name, "bad.wav")
                riff(bad, tag, 1, bits, bytes(2000))
                self.assertEqual(self.run_test("wav", bad), {"error": 22})
        self.assertEqual(self.run_test("wav", pathlib.Path(self.tmp.name, "missing.wav")), {"error": 2})

    def test_resample(self):
        v = self.run_test("resample")
        for rate in (32000, 3000):            # down and up to 6 kHz, one second of 1 kHz
            self.assertAlmostEqual(v[f"from{rate}_samples"], 6000, delta=20)
            self.assertEqual(v[f"from{rate}_samples"], v[f"from{rate}_old_samples"])
            self.assertAlmostEqual(v[f"from{rate}_tone"], 19660 / math.sqrt(2), delta=300)   # RMS of 0.6 FS
            # The phase found once per output sample picks the taps the per-tap floor did.
            self.assertLessEqual(v[f"from{rate}_max_diff"], 2)

    def test_refusals(self):
        wav = pathlib.Path(self.tmp.name, "ok.wav")
        riff(wav, 1, 1, 16, b"".join(struct.pack("<h", int(x * 32767)) for x in tone(0.2)))
        v = self.run_test("errors", wav)
        for name, err in (("rate0", 22), ("max0", 22), ("maxneg", 22), ("nomem", 12), ("nullpath", 22),
                          ("nullcount", 22), ("resnullcount", 22), ("resnullin", 22)):
            self.assertEqual((v[name + "_null"], v[name + "_errno"]), (1, err), name)
        self.assertEqual(v["stats_null"], 1)          # wiispk_get_stats(chan, NULL) does nothing
        # A frame wider than the reader's 4 KiB buffer reads nothing: EINVAL, not an empty sound.
        wide = pathlib.Path(self.tmp.name, "wide.wav")
        riff(wide, 1, 4096, 16, bytes(4096 * 2 * 8))
        self.assertEqual(self.run_test("wav", wide), {"error": 22})
        # A chunk size past 2 GiB is a negative long: fseek went back onto the same chunk forever.
        huge = pathlib.Path(self.tmp.name, "huge.wav")
        riff(huge, 1, 1, 16, bytes(64), chunks=b"JUNK" + struct.pack("<I", 0xFFFFFFF8))
        self.assertEqual(self.run_test("wav", huge), {"error": 22})
        # A NaN in a float WAV plays as silence instead of reaching a cast.
        nan = pathlib.Path(self.tmp.name, "nan.wav")
        samples = tone()
        samples[20000] = float("nan")
        riff(nan, 3, 1, 32, struct.pack(f"<{len(samples)}f", *samples))
        v = self.run_test("wav", nan)
        self.assertAlmostEqual(v["samples"], 6000, delta=60)
        self.assertAlmostEqual(v["peak"], 24576, delta=300)

    def test_tick_keeps_decoder_in_step(self):
        v = self.run_test("tick")
        # Before WPAD_Init there is nothing to find; a later call finds the remotes.
        self.assertEqual(v["odd_init_early"], -1)
        self.assertEqual(v["odd_found_later"], 1)
        # 101 and 77 samples: 40 + 40 + 21, then 40 + 37; each sound ends on a padding nibble.
        self.assertEqual(v["odd_reports"], 5)
        self.assertEqual(v["odd_in_step"], 1)
        # 120 and 80 samples, the second write refused: 4 reports reach the remote.
        self.assertEqual(v["fail_reports"], 4)
        self.assertEqual(v["fail_sent"], 4)
        self.assertEqual(v["fail_skipped"], 1)
        self.assertEqual(v["fail_in_step"], 1)
        self.assertEqual(v["bad_chan"], 1)          # remotes are 0 to 3
        # The timer stops itself after each sound and the next one starts it,
        # with or without wiispk_init (the HOME overlay may play before it).
        self.assertEqual(v["odd_alarms_started"], 2)
        self.assertEqual(v["fail_alarms_started"], 2)

    def test_alarm(self):
        """With no alarm free the sound is dropped and the next one still plays (1.2.1 left the timer marked on
        with no alarm, so nothing played again); wiispk_shutdown frees the alarm and a later sound makes one."""
        v = self.run_test("alarm")
        self.assertEqual((v["nofree_busy"], v["nofree_timer_on"]), (0, 0))
        self.assertEqual((v["then_busy"], v["then_started"]), (1, 1))
        self.assertEqual((v["shutdown_removed"], v["shutdown_timer"]), (1, 0))
        self.assertEqual((v["again_made"], v["again_started"], v["again_done"]), (2, 2, 1))


if __name__ == "__main__":
    unittest.main()
