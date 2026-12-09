"""sdk/README.md lists every SDK folder: a row in the SDK table with the SDK's
own version (its README's Version line, which names the header macro that
must hold the same version: issue #52), a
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


def readme_version(name):
    """The README's 'Version x.y.z (`MACRO`' line: the version and the macro."""
    text = (root / "sdk" / name / "README.md").read_text(encoding="utf-8")
    m = re.search(r"^Version (\d+\.\d+\.\d+) \(`(\w+)`", text, re.M)
    return m.groups() if m else (None, None)


def header_version(name, macro):
    """The macro's value in the SDK's headers ("x.y.z", or _MAJOR/_MINOR/_PATCH)."""
    text = "".join(h.read_text(encoding="utf-8") for h in (root / "sdk" / name).glob("*.h"))
    if macro.endswith("_MAJOR"):
        parts = [re.search(rf"#define {macro[:-6]}_{p} (\d+)", text) for p in ("MAJOR", "MINOR", "PATCH")]
        return ".".join(p.group(1) for p in parts) if all(parts) else None
    m = re.search(rf'#define {macro} "(\d+\.\d+\.\d+)"', text)
    return m.group(1) if m else None


class SdkCatalog(unittest.TestCase):
    def test_every_sdk_has_a_row(self):
        rows, _, _ = catalog()
        self.assertEqual(sorted(rows), sdks())

    def test_row_readme_and_header_versions_agree(self):
        # Issue #52: kbd had no KBD_VERSION, kbdui and lytgx READMEs no Version line.
        rows, _, _ = catalog()
        for name in sdks():
            with self.subTest(name):
                version, macro = readme_version(name)
                self.assertIsNotNone(version, "README has no 'Version x.y.z (`MACRO`' line")
                self.assertEqual(header_version(name, macro), version, f"{macro} in sdk/{name}/*.h")
                self.assertEqual(rows[name][0].split()[0], version, "sdk/README.md's row")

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
