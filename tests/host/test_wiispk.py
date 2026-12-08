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
import shutil
import struct
import subprocess
import tempfile
import unittest
import wave

root = pathlib.Path(__file__).resolve().parents[2]
CC = os.environ.get("CC") or shutil.which("clang") or shutil.which("gcc") or shutil.which("cc")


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


@unittest.skipUnless(CC, "no C compiler")
class WiiSpkTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        host = root / "tests/host/wiispk_host"
        cls.tmp = tempfile.TemporaryDirectory()
        tmp = cls.tmp.name
        cls.exe = pathlib.Path(tmp, "wiispk_test.exe" if os.name == "nt" else "wiispk_test")
        subprocess.run([CC, "-O2", "-Wall", "-Werror", "-D_CRT_SECURE_NO_WARNINGS",
                        "-Wno-deprecated-declarations", "-Wno-unused-function", "-I", str(host / "include"),
                        str(host / "test.c"), "-o", str(cls.exe)] + ([] if os.name == "nt" else ["-lm"]),
                       check=True, env=dict(os.environ, TMP=tmp, TEMP=tmp, TMPDIR=tmp))

    @classmethod
    def tearDownClass(cls):
        cls.tmp.cleanup()

    def run_test(self, *args):
        out = subprocess.run([str(self.exe), *map(str, args)], capture_output=True, text=True).stdout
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


if __name__ == "__main__":
    unittest.main()
