"""Exercise the transfer line's progress circle renderer with the host C
compiler: tests/host/transfer_arc_host checks it against the circle worked
out pixel by pixel once, and renders every circle the tests read in one run."""

import os
import pathlib
import sys
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "tests" / "lib"))
import hostcc  # noqa: E402

SIZE = 24
# (filled, start) of every circle a test reads.
FRAMES = [(0, 0), (1, 0), (64, 0), (128, 0), (192, 0), (255, 0), (256, 0), (999, 0), (64, 64), (64, 320)]


@hostcc.requires_cc
class TransferArcTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.exe = hostcc.build("transfer_arc", ["-std=c99", "-Wall", "-Wextra", "-Werror",
                                                "-I", ROOT / "channel/channelapp/source",
                                                ROOT / "tests/host/transfer_arc_host/main.c",
                                                *([] if os.name == "nt" else ["-lm"])])

    def render(self, filled, start=0):
        if not hasattr(self, "frames"):
            r = hostcc.run(self, [self.exe, *(str(n) for f in FRAMES for n in f)])
            self.assertEqual(len(r.stdout), len(FRAMES) * SIZE * SIZE)
            type(self).frames = {f: r.stdout[i * SIZE * SIZE:(i + 1) * SIZE * SIZE]
                                 for i, f in enumerate(FRAMES)}
        self.assertIn((filled, start), self.frames, "add it to FRAMES")
        return self.frames[filled, start]

    def test_renderer_matches_the_circle_worked_out_pixel_by_pixel(self):
        r = hostcc.run(self, [self.exe, "check"], ok=False, text=True)
        self.assertEqual((r.returncode, r.stdout, r.stderr), (0, "", ""))

    def test_empty_track_and_full_circle(self):
        empty, full = self.render(0), self.render(256)
        self.assertEqual(max(empty), 48)
        self.assertEqual(max(full), 255)
        for pixels in (empty, full):
            self.assertEqual(pixels[12 * SIZE + 12], 0)  # hollow centre
            self.assertEqual(pixels[0], 0)
            self.assertTrue(any(0 < value < max(pixels) for value in pixels))
        self.assertEqual(self.render(999), full)

    def test_circle_has_equal_width_and_height(self):
        for fill in (0, 256):
            pixels = self.render(fill)
            for y in range(SIZE):
                for x in range(SIZE):
                    self.assertEqual(pixels[y * SIZE + x], pixels[x * SIZE + y])

    def test_clockwise_progress_from_the_top(self):
        quarter = self.render(64)
        self.assertEqual(quarter[3 * SIZE + 12], 255)
        self.assertEqual(quarter[11 * SIZE + 20], 255)
        self.assertEqual(quarter[20 * SIZE + 12], 48)
        self.assertEqual(quarter[12 * SIZE + 3], 48)
        frames = [self.render(fill) for fill in (0, 1, 64, 128, 192, 255, 256)]
        for before, after in zip(frames, frames[1:]):
            self.assertTrue(all(a <= b for a, b in zip(before, after)))

    def test_indeterminate_arc_rotates_and_wraps(self):
        rotated = self.render(64, 64)
        self.assertEqual(rotated[3 * SIZE + 12], 48)
        self.assertEqual(rotated[12 * SIZE + 20], 255)
        self.assertEqual(rotated[20 * SIZE + 12], 255)
        self.assertEqual(rotated, self.render(64, 320))


if __name__ == "__main__":
    unittest.main()
