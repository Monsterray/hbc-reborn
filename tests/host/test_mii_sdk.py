"""sdk/mii as an app sees it: its two version numbers (MII_VERSION in mii.h,
MIIDRAW_VERSION in miidraw.h) agree with README.md's Version line and
sdk/README.md's table; the README's link line is the one
examples/minimal links with (examples/draw adds only -lfat); and
examples/draw builds all four .c files, which drawing needs on the Wii;
no doc calls the old drawing plan "sdk/mii 2.0" as if it were the release."""

import pathlib
import re
import sys
import unittest

root = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(root / "tests" / "lib"))
import testenv  # noqa: E402,F401

MII = root / "sdk/mii"


def version(header, name):
    return re.search(rf'#define {name} "(\d+\.\d+\.\d+)"', (MII / header).read_text()).group(1)


def make_var(path, name):
    return re.search(rf"(?m)^{name} = (.*)$", path.read_text()).group(1).split()


class MiiSdkTest(unittest.TestCase):
    def test_one_version_each(self):
        data, draw = version("mii.h", "MII_VERSION"), version("miidraw.h", "MIIDRAW_VERSION")
        readme = (MII / "README.md").read_text()
        self.assertRegex(readme, rf"(?m)^Version {re.escape(data)} \(`MII_VERSION`, the data part\), drawing\s+"
                                 rf"{re.escape(draw)}\s+\(`MIIDRAW_VERSION`\)", "README.md's Version line")
        self.assertRegex(readme, rf"\| `mii.h`, `mii.c` \(`MII_VERSION`\) \| {re.escape(data)} \|")
        self.assertRegex(readme, rf"\(`MIIDRAW_VERSION`\) \| {re.escape(draw)} \|")
        table = (root / "sdk/README.md").read_text()
        self.assertRegex(table, rf"\| \[mii\]\(mii/README.md\) \| {re.escape(data)} \(drawing {re.escape(draw)}\) \|",
                         "sdk/README.md's table")

    def test_link_line(self):
        readme = (MII / "README.md").read_text()
        line = re.search(r"- Link with\n\n  ```\n  ([^\n]*)\n  ```", readme).group(1).split()
        self.assertEqual(make_var(MII / "examples/minimal/Makefile", "LIBS"), line)
        self.assertEqual(make_var(MII / "examples/draw/Makefile", "LIBS"), ["-lfat", *line])
        self.assertIn("-lm", line)

    def test_draw_example_builds_all_four(self):
        # 2026-12-08 audit A2: without miibody.c and miifx.c a drawing app
        # misses mii_body_world, mii_body_shadow and mii_fx_draw at the link.
        sources = make_var(MII / "examples/draw/Makefile", "SOURCES")
        self.assertEqual(sorted(s.split("/")[-1] for s in sources if s.startswith("$(MII)")),
                         ["mii.c", "miibody.c", "miidraw.c", "miifx.c"])

    def test_old_plan_is_not_the_release(self):
        # 2026-12-08 audit, finding 4: the old drawing plan was called
        # "sdk/mii 2.0" while the 2.0.0 release is a different change. No
        # doc may call the plan "sdk/mii 2.0" as if it were a version.
        plan = (root / "docs/plans/mii-sdk-2.md").read_text()
        self.assertNotRegex(plan.splitlines()[0], r"2\.0")
        self.assertIn("Not the sdk/mii 2.0.0 release", plan)
        for doc in (MII / "README.md", root / "docs/README.md"):
            for link in re.findall(r"\[([^\]]*)\]\([^)]*mii-sdk-2\.md\)[^\n]*", doc.read_text()):
                self.assertNotRegex(link, r"sdk/mii 2\.0$", doc)
            self.assertNotRegex(doc.read_text(), r"the plan for sdk/mii 2\.0", doc)


if __name__ == "__main__":
    unittest.main()
