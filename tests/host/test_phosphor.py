"""tools/themes/phosphor.py: every colour builds a theme with every picture
theme.c can load, at its size, plus the two badge pictures; its theme.xml
parses and asks for image badges. Builds in memory; writes nothing. Needs
Pillow (requirements.txt)."""

import io
import pathlib
import sys
import unittest
import xml.etree.ElementTree as ET
import zipfile

root = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(root / "tests" / "lib"))
import testenv  # noqa: E402,F401  tools/ and every test layer on sys.path
import make_theme_pack as mtp  # noqa: E402
from test_theme_pack import png_size  # noqa: E402  the sizes read here, not by the tools

try:
    sys.path.insert(0, str(root / "tools" / "themes"))
    import phosphor  # noqa: E402
except ImportError:  # no Pillow
    phosphor = None


@unittest.skipUnless(phosphor, "needs Pillow")
class Phosphor(unittest.TestCase):
    def test_every_colour(self):
        sizes = {n + ".png": (w, h) for n, w, h, _ in mtp.theme_entries()}
        sizes |= {n + "_wide.png": (ww, h) for n, _, h, ww in mtp.theme_entries() if ww}
        sizes |= dict.fromkeys(("badge_new.png", "badge_updated.png"), mtp.badge_size())
        for slug, (rgb, label) in phosphor.COLORS.items():
            with self.subTest(colour=slug):
                pack, problems = phosphor.build(rgb, label)
                self.assertEqual(problems, [])
                z = zipfile.ZipFile(io.BytesIO(pack))
                self.assertEqual(set(z.namelist()), set(sizes) | {"theme.xml"})
                self.assertEqual({n: png_size(z.read(n)) for n in sizes}, sizes)
                xml = ET.fromstring(z.read("theme.xml"))
                self.assertEqual(xml.find("badges/style").text, "image")
                self.assertIn(label, xml.find("description").text)
                self.assertLessEqual(len(xml.find("description").text), 64)

    def test_any_colour(self):
        pack, problems = phosphor.build((255, 64, 192), "pink")
        self.assertEqual(problems, [])
        self.assertLess(len(pack), 20 * 1024 * 1024)   # MAX_THEME_ZIP_SIZE

    def test_button_text_reads_on_the_plain_button(self):
        # HBC writes a chosen Options button in the "button" font on the
        # plain picture: that font must not be the screen's dark colour.
        p = phosphor.Palette((51, 255, 102))
        xml = ET.fromstring(phosphor.theme_xml(p, "green"))
        font = next(f for f in xml.findall("font") if f.get("target") == "button")
        c = font.find("color")
        rgb = tuple(int(c.find(k).text) for k in ("red", "green", "blue"))
        self.assertGreater(max(rgb), 128, rgb)


if __name__ == "__main__":
    unittest.main()
