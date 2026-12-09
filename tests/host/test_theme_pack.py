"""tools/make_theme_pack.py and docs/themes.md: the default theme as a pack has
every picture theme.c can load, at the size it wants; its theme.xml parses and
sets the same defaults as theme.c's theme_init; and docs/themes.md lists every
picture with its size. Builds in memory; writes nothing."""

import io
import pathlib
import re
import struct
import sys
import unittest
import xml.etree.ElementTree as ET
import zipfile

root = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(root / "tests" / "lib"))
import testenv  # noqa: E402,F401  tools/ and every test layer on sys.path
import make_theme_pack as mtp  # noqa: E402

THEME_C = (root / "channel" / "channelapp" / "source" / "theme.c").read_text(encoding="utf-8")
DOC = (root / "docs" / "themes.md").read_text(encoding="utf-8")


def png_size(data):
    """(width, height) from a PNG's IHDR, read here rather than by the tool under test."""
    assert data[:8] == b"\x89PNG\r\n\x1a\n" and data[12:16] == b"IHDR", data[:16]
    return struct.unpack(">II", data[16:24])


def color(node):
    return int.from_bytes(bytes(int(node.find(c).text) for c in
                                ("red", "green", "blue", "alpha")), "big")


class ThemePack(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.pack, cls.problems = mtp.build_theme_zip()
        cls.zip = zipfile.ZipFile(io.BytesIO(cls.pack))
        cls.xml = ET.fromstring(cls.zip.read("theme.xml"))

    def test_pictures(self):
        self.assertEqual(self.problems, [])
        names = set(self.zip.namelist())
        entries = mtp.theme_entries()
        self.assertGreater(len(entries), 30)
        for name, w, h, wide in entries:
            self.assertEqual(png_size(self.zip.read(name + ".png")), (w, h), name)
            if wide:
                self.assertEqual(png_size(self.zip.read(name + "_wide.png")), (wide, h), name + "_wide")
        # HBC refuses a theme zip with folders in it (manage.c).
        self.assertFalse([n for n in names if "/" in n])

    def test_defaults_match_theme_init(self):
        def init(field):
            m = re.search(r"theme\." + re.escape(field) + r" = (0x[0-9a-f]+|\w+);", THEME_C)
            self.assertIsNotNone(m, field)
            return m.group(1)

        for xml_name, c_name in (("badge_new", "badge_new"), ("badge_updated", "badge_updated")):
            node = self.xml.find(xml_name)
            self.assertEqual(color(node.find("fill")), int(init(c_name + ".fill"), 16), xml_name)
            self.assertEqual(color(node.find("text")), int(init(c_name + ".text"), 16), xml_name)
        grad = self.xml.find("progress_gradient")
        self.assertEqual(color(grad.find("upper_left")), int(init("progress.ul"), 16))
        self.assertEqual(color(grad.find("upper_right")), int(init("progress.ur"), 16))
        self.assertEqual(color(grad.find("lower_left")), int(init("progress.ll"), 16))
        self.assertEqual(color(grad.find("lower_right")), int(init("progress.lr"), 16))
        badges = self.xml.find("badges")
        self.assertEqual(init("badges.style"), "TBS_" + badges.find("style").text.upper())
        self.assertEqual(init("badges.corner"), "TBC_" + badges.find("corner").text.upper())
        self.assertEqual(init("badges.glow"), {"yes": "true", "no": "false"}[badges.find("glow").text])
        self.assertEqual(init("badges.inset"), badges.find("inset").text)
        self.assertEqual(self.xml.find("description").text,
                         re.search(r'theme\.description = pstrdup\("([^"]+)"\)', THEME_C).group(1))

    def test_font_sizes_match_font_c(self):
        font_c = (root / "channel" / "channelapp" / "source" / "font.c").read_text(encoding="utf-8")
        sizes = {m.group(1).lower(): int(m.group(2))
                 for m in re.finditer(r"\[FONT_(\w+)\]\s*=\s*\{\s*(\d+),", font_c)}
        got = {f.get("target"): int(f.find("size").text) for f in self.xml.findall("font")}
        self.assertEqual(got, sizes)

    def test_doc_lists_every_picture(self):
        bw, bh = mtp.badge_size()
        rows = [(n, w, h) for n, w, h, _ in mtp.theme_entries()]
        rows += [("badge_new", bw, bh), ("badge_updated", bw, bh)]
        for name, w, h in rows:
            line = next((l for l in DOC.splitlines() if l.startswith("|") and f"`{name}.png`" in l), None)
            self.assertIsNotNone(line, f"docs/themes.md: no row for {name}.png")
            self.assertIn(f"| {w} x {h} |", line, f"docs/themes.md: {name}.png's size")
        for name, _, h, wide in mtp.theme_entries():
            if wide:
                self.assertIn(f"`{name}_wide.png`: {wide} x {h}", DOC)

    def test_badge_names_match_theme_c(self):
        names = re.search(r"theme_badge_fn\[THEME_BADGE_LAST\] = \{\s*([^}]*)\}", THEME_C).group(1)
        self.assertEqual(re.findall(r'"([^"]+)"', names), ["badge_new.png", "badge_updated.png"])


if __name__ == "__main__":
    unittest.main()
