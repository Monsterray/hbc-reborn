"""sdk/README.md lists every SDK folder: a row in the SDK table with the SDK's
own version (its header's <NAME>_VERSION, else its README's Version line), a
row of the What needs AHBPROT table, and the
Licences list under the licence its row names (issue #46: sdk/kbd was in none
of them)."""

import pathlib
import re
import unittest

root = pathlib.Path(__file__).resolve().parents[2]
CATALOG = root / "sdk/README.md"
LICENCES = {"Public domain": "Public domain", "zlib": "zlib", "**GPL v2+**": "GPL v2+"}


def sdks():
    return sorted(p.parent.name for p in (root / "sdk").glob("*/README.md"))


def catalog():
    text = CATALOG.read_text(encoding="utf-8")
    rows = {m.group(1): [c.strip() for c in m.group(2).split("|")]
            for m in re.finditer(r"^\| \[(\w+)\]\(\1/README\.md\) \|(.*)\|$", text, re.M)}
    ahb = text[text.index("### What needs AHBPROT"):text.index("## Using one")]
    ahb_names = set()
    for line in ahb.splitlines():
        if line.startswith("| ") and not line.startswith(("| SDK", "| ---")):
            ahb_names.update(n.strip() for n in line.split("|")[1].split(","))
    lic = text[text.index("## Licences"):]
    lists = {m.group(1): set(re.findall(r"`(\w+)`", m.group(2)))
             for m in re.finditer(r"^- \*\*([^*]+)\*\* \(([^)]*)\)", lic, re.M)}
    return rows, ahb_names, lists


def sdk_version(name):
    """The header's <NAME>_VERSION string, else the README's Version line."""
    header = root / "sdk" / name / f"{name}.h"
    if header.exists():
        m = re.search(rf'#define {name.upper()}_VERSION "(\d+\.\d+\.\d+)"', header.read_text(encoding="utf-8"))
        if m:
            return m.group(1)
    text = " ".join((root / "sdk" / name / "README.md").read_text(encoding="utf-8").split())
    m = re.search(r"Version (\d+\.\d+\.\d+)", text)
    return m.group(1) if m else None


class SdkCatalog(unittest.TestCase):
    def test_every_sdk_has_a_row(self):
        rows, _, _ = catalog()
        self.assertEqual(sorted(rows), sdks())

    def test_row_version_is_the_sdks_own(self):
        rows, _, _ = catalog()
        for name in sdks():
            with self.subTest(name):
                self.assertEqual(rows[name][0].split()[0], sdk_version(name))

    def test_every_sdk_in_the_ahbprot_table(self):
        _, ahb, _ = catalog()
        self.assertEqual(sorted(ahb), sdks())

    def test_every_sdk_in_its_licence_list(self):
        rows, _, lists = catalog()
        for name in sdks():
            with self.subTest(name):
                self.assertIn(name, lists[LICENCES[rows[name][2]]])


if __name__ == "__main__":
    unittest.main()
