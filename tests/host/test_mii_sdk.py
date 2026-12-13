"""sdk/mii as an app sees it: its two version numbers (MII_VERSION in mii.h,
MIIDRAW_VERSION in miidraw.h) agree with README.md's Version line and
sdk/README.md's table; the README's link line is the one
examples/minimal links with (examples/draw adds only -lfat); and
examples/draw builds all four .c files, which drawing needs on the Wii;
examples/draw and the Quick start give mii_view the TV's aspect (the Wii's
16:9 or 4:3 setting), not the framebuffer's pixel ratio; no doc calls the old drawing plan "sdk/mii 2.0" as if it were the release;
libogc 3's and libogc2's WPAD_Rumble still hold the code the Remote calls find wiiuse's table by (DEVKITPRO)."""

import pathlib
import re
import subprocess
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

    def test_mii_view_gets_the_tv_aspect(self):
        # Issue #50: examples/draw passed the framebuffer's fbWidth /
        # efbHeight (4:3) as mii_view's aspect, which is the shape on the TV,
        # so on a 16:9 Wii the Mii was a third too wide. The example and the
        # README's Quick start (apps copy both) read the Wii's setting and
        # pass no pixel ratio.
        readme = (MII / "README.md").read_text()
        quick = readme[readme.index("## Quick start"):readme.index("## Add it to your app")]
        pixels = re.compile(r"(fbWidth|\bw)\s*/\s*(\(float\)\s*)?[\w>.-]*?(efbHeight|\bh)\b")
        for name, text in (("examples/draw/main.c", (MII / "examples/draw/main.c").read_text()),
                           ("README.md's Quick start", quick)):
            calls = re.findall(r"mii_view\(\s*[^,]+,\s*[^,]+,\s*([^,]+),", text)
            self.assertTrue(calls, name)
            for aspect in calls:
                self.assertNotRegex(aspect, pixels, f"{name}: mii_view's aspect is the TV's, not the pixels'")
            self.assertIn("CONF_GetAspectRatio()", text, name)
            self.assertIn("CONF_ASPECT_16_9", text, name)

    @testenv.needs("DEVKITPRO")
    def test_remote_table_in_both_libogcs(self):
        # mii 2.1.1: the Remote calls find wiiuse's table in WPAD_Rumble's
        # code (mii.c's locate_remotes: an lwz through r13, slwi r3,r3,2,
        # an lwzx), and the docs say libogc 3 and libogc2 both have it. Each
        # installed libwiiuse.a must still have those three words in a row,
        # the lwz relocated against __wpads; a libogc update that changes
        # them would turn every Remote call into MII_E_UNSUPPORTED.
        source = (MII / "mii.c").read_text()
        self.assertIn("op[i + 1] == 0x5463103a", source)
        self.assertIn("(op[i + 2] & 0xfc0007fe) == 0x7c00002e", source)
        dkp = pathlib.Path(testenv.data("DEVKITPRO"))
        objdump = next((p for p in (dkp / "devkitPPC/bin/powerpc-eabi-objdump.exe",
                                    dkp / "devkitPPC/bin/powerpc-eabi-objdump") if p.exists()), None)
        if not objdump:
            self.skipTest("no powerpc-eabi-objdump in DEVKITPRO/devkitPPC")
        libs = [p for p in (dkp / "libogc/lib/wii/libwiiuse.a", dkp / "libogc2/lib/wii/libwiiuse.a") if p.exists()]
        if not libs:
            self.skipTest("no libogc or libogc2 libwiiuse.a in DEVKITPRO")
        for lib in libs:
            with self.subTest(lib=str(lib)):
                out = subprocess.run([str(objdump), "-dr", "--disassemble=WPAD_Rumble", str(lib)],
                                     capture_output=True, text=True, check=True).stdout
                words, relocs = [], {}
                for line in out.splitlines():
                    m = re.match(r"\s*([0-9a-f]+):\s+((?:[0-9a-f]{2} ){4})", line)
                    if m:
                        words.append((int(m.group(1), 16), int(m.group(2).replace(" ", ""), 16)))
                    m = re.match(r"\s*([0-9a-f]+): (R_PPC_\w+)\s+(\S+)", line)
                    if m:
                        relocs[int(m.group(1), 16)] = (m.group(2), m.group(3))
                self.assertTrue(words, f"{lib}: no WPAD_Rumble")
                found = any(op >> 26 == 32 and relocs.get(at, ("", ""))[0] == "R_PPC_EMB_SDA21"
                            and "__wpads" in relocs[at][1] and words[i + 1][1] == 0x5463103A
                            and words[i + 2][1] & 0xFC0007FE == 0x7C00002E
                            for i, (at, op) in enumerate(words[:-2]))
                self.assertTrue(found, f"{lib}: WPAD_Rumble no longer loads __wpads as mii.c looks for it")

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
