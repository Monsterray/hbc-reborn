"""sdk/hbc_agent's API as an app sees it: one version number
(HBC_AGENT_VERSION_MAJOR/MINOR/PATCH in hbc_agent.h) that README.md's
Version line, sdk/README.md's table and HBCS "agent_version" agree with;
no HBC_AGENT_HAS_* feature macros left (the version replaced them); and the
README's link line is the one examples/minimal links with."""

import pathlib
import re
import sys
import unittest

root = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(root / "tests" / "lib"))
import testenv  # noqa: E402,F401

AGENT = root / "sdk/hbc_agent"


def header_version():
    text = (AGENT / "hbc_agent.h").read_text()
    return ".".join(re.search(rf"#define HBC_AGENT_VERSION_{p} (\d+)", text).group(1)
                    for p in ("MAJOR", "MINOR", "PATCH"))


class VersionTest(unittest.TestCase):
    def test_one_version(self):
        v = header_version()
        readme = (AGENT / "README.md").read_text()
        self.assertRegex(readme, rf"(?m)^Version {re.escape(v)} ", "README.md's Version line")
        table = (root / "sdk/README.md").read_text()
        self.assertRegex(table, rf"\| \[hbc_agent\]\(hbc_agent/README.md\) \| {re.escape(v)} \|",
                         "sdk/README.md's table")
        self.assertIn('\\"agent_version\\":\\"%d.%d.%d\\"', (AGENT / "agent.c").read_text())

    def test_no_feature_macros(self):
        for path in [*AGENT.glob("*.[ch]"), AGENT / "README.md", root / "docs/devnet.md",
                     *root.glob("tests/apps/*/main.c"), *root.glob("channel/channelapp/source/*.c")]:
            used = re.search(r"#\s*(define|ifn?def)\s+HBC_AGENT_HAS_|defined\s*\(\s*HBC_AGENT_HAS_",
                             path.read_text(errors="replace"))
            self.assertIsNone(used, f"{path}: {used and used.group(0)}")

    def test_link_line(self):
        readme = (AGENT / "README.md").read_text()
        line = re.search(r"```\n(-L<hbc-reborn>/sdk/hbc_agent [^\n]*)\n```", readme).group(1)
        libs = " ".join(w for w in line.split() if w.startswith("-l"))
        make = (AGENT / "examples/minimal/Makefile").read_text()
        self.assertEqual(re.search(r"(?m)^LIBS = (.*)$", make).group(1).strip(), libs)
        self.assertIn("-lm", libs.split())


if __name__ == "__main__":
    unittest.main()
