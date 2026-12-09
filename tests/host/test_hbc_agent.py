"""sdk/hbc_agent's API as an app sees it: one version number
(HBC_AGENT_VERSION_MAJOR/MINOR/PATCH in hbc_agent.h) that README.md's
Version line, sdk/README.md's table and HBCS "agent_version" agree with;
no HBC_AGENT_HAS_* feature macros left (the version replaced them); and the
README's link line is the one examples/minimal links with. And the agent's
libogc-free code (portable.h, portable.c) built on the PC by
tests/host/hbc_agent_host/test.c: the thread list's priorities match
libogc2's own mapping, agent_jcat stops at its buffer's end, and HBCL's
header line fits its 64 bytes with any app name. No reply in sdk/hbc_agent
is built with an unbounded `n += snprintf(`, and the HOME overlay has no
drawing call or ov_ext field that nothing uses."""

import json
import os
import pathlib
import re
import shutil
import subprocess
import sys
import tempfile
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


CC = os.environ.get("CC") or shutil.which("clang") or shutil.which("gcc") or shutil.which("cc")


@unittest.skipUnless(CC, "no C compiler")
class PortableTest(unittest.TestCase):
    """portable.h/.c built on the PC (tests/host/hbc_agent_host/test.c),
    under AddressSanitizer where the compiler has it."""

    @classmethod
    def setUpClass(cls):
        cls.tmp = tempfile.TemporaryDirectory()
        cls.exe = pathlib.Path(cls.tmp.name, "hbc_agent_host")
        env = dict(os.environ, TMP=cls.tmp.name, TEMP=cls.tmp.name, TMPDIR=cls.tmp.name)
        base = [CC, "-std=c99", "-O1", "-g", "-Wall", "-Wextra", "-Werror", "-D_CRT_SECURE_NO_WARNINGS",
                "-I", str(AGENT), str(root / "tests/host/hbc_agent_host/test.c"),
                *map(str, AGENT.glob("portable.c")), "-o", str(cls.exe)]
        asan = subprocess.run(base[:1] + ["-fsanitize=address"] + base[1:], capture_output=True, env=env).returncode == 0
        if not asan or subprocess.run([str(cls.exe)], capture_output=True).returncode != 2:
            subprocess.run(base, check=True, env=env)

    @classmethod
    def tearDownClass(cls):
        cls.tmp.cleanup()

    def run_host(self, name):
        r = subprocess.run([str(self.exe), name], capture_output=True, text=True, timeout=60)
        self.assertNotIn("AddressSanitizer", r.stderr)
        self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
        self.assertIn(f"PASS {name}", r.stdout)

    def test_prio(self):
        """The kept log's thread list shows libogc2's priorities 128-255 as
        libogc2 numbers them (its __lwp_priofromcore), not as -1."""
        self.run_host("prio")

    def test_jcat(self):
        """agent_jcat, which builds HBCS, HBCH and the overlay's JSON, stops
        at size - 1 however much more comes, and writes nothing past it."""
        self.run_host("jcat")

    def test_hbcl(self):
        """HBCL's header line fits its 64 bytes with a 200-character app
        name, so the 4 KiB log after it stays inside the reply."""
        self.run_host("hbcl")

    def test_ring(self):
        """The log ring's two-memcpy write leaves what the byte loop did."""
        self.run_host("ring")

    def test_buttons(self):
        """Reset then Power before either is taken leaves Reset; Power then
        Reset leaves Power: the first press wins, as in the Wii Menu."""
        self.run_host("buttons")

    def test_lend(self):
        """hbc_agent_home_fb() refuses a lent framebuffer that is the one on
        screen, fb0 or fb1, cached or uncached: the overlay would draw over
        the frame it reads and leave its menu in the app's picture."""
        self.run_host("lend")

    def test_stick(self):
        """The GameCube, Classic and Nunchuk sticks move the HOME overlay's
        highlight like the D-pad: one press past the threshold, repeats after
        a delay while held, no chatter at the threshold, nothing from a stick
        held as the overlay opens."""
        self.run_host("stick")

    def test_logcopy(self):
        """The HOME overlay copies the app's output (8 KiB, interrupts off)
        for its Log page only while DEV is open and only after a new write,
        not every frame."""
        self.run_host("logcopy")

    def test_jsonend(self):
        """An HBCS or HBCH reply that does not fit its buffer ends at its last
        whole member with "truncated":true, so it still parses (Q82); one
        that fits is unchanged. Every buffer size from 19 to 159 bytes."""
        r = subprocess.run([str(self.exe), "jsonend"], capture_output=True, text=True, timeout=60)
        self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
        seen = 0
        for line in r.stdout.splitlines():
            if line.startswith("JSON "):
                size, text = line[5:].split(" ", 1)
                reply = json.loads(text)
                self.assertTrue(reply.get("truncated") or "tcp_last_failure" in reply, f"size {size}: {text}")
                seen += 1
        self.assertEqual(seen, 160 - 19)

    def test_menu(self):
        """A slot menu's count is kept to 0-12; a negative one is none. An
        item press (OVA_SLOT_ITEM, slot * 16 + item) reaches only an item
        that slot's menu has: not one past its count, a negative arg or a
        slot past 1."""
        self.run_host("menu")

    def test_console(self):
        """DEV > Info names a vWii a Wii U in Wii mode with AHBPROT closed
        too, by its Wii Menu version (608-610), not only by HW_CHIPREVID
        (Q52); a Wii's or Wii mini's Menu version leaves it a Wii. The
        Console row asks agent_console_vwii, not agent_vwii alone."""
        self.run_host("console")
        self.assertIn('if (agent_console_vwii(agent_vwii(), menu))\n\t\trow(pg, "Console", "Wii U',
                      (AGENT / "info.c").read_text())


class MkfontTest(unittest.TestCase):
    """mkfont.py stops when a glyph's value does not fit its ov_glyph field
    (ov_draw.h: uint8_t w, h, adv; int8_t x, y; uint16_t off) instead of
    writing a number the C initializer wraps."""

    @classmethod
    def setUpClass(cls):
        try:
            sys.path.insert(0, str(AGENT))
            import mkfont
        except ImportError as e:          # Pillow missing
            raise unittest.SkipTest(str(e))
        finally:
            sys.path.remove(str(AGENT))
        cls.mkfont = mkfont

    def test_fields_at_their_limits_pass(self):
        self.mkfont.check_glyph("f", 65, (255, 255, -128, 127, 255, 65535))
        self.mkfont.check_glyph("f", 65, (0, 0, 0, 0, 0, 0))

    def test_a_field_past_its_limit_stops(self):
        for glyph, field in (((0, 0, 0, 0, 0, 65536), "off"), ((256, 0, 0, 0, 0, 0), "w"),
                             ((0, 0, -129, 0, 0, 0), "x"), ((0, 0, 0, 0, 256, 0), "adv")):
            with self.assertRaises(SystemExit) as cm:
                self.mkfont.check_glyph("f", 65, glyph)
            self.assertIn(f": {field} = ", str(cm.exception))

    def test_a_font_past_64_kib_stops(self):
        """Droid at 60 pixels has more than 64 KiB of bits: off would wrap."""
        with self.assertRaises(SystemExit) as cm:
            self.mkfont.render("big", "droid.ttf", 60)
        self.assertIn(": off = ", str(cm.exception))


class SourceTest(unittest.TestCase):
    def test_no_unbounded_appends(self):
        """Every reply built in parts goes through agent_jcat: an
        `n += snprintf(` (or a part returning snprintf's count) runs past the
        buffer once the text no longer fits, as HBCS could with four remotes."""
        for path in AGENT.glob("*.c"):
            text = path.read_text()
            for m in re.finditer(r"\+=\s*v?snprintf\s*\(|return\s+v?snprintf\s*\(", text):
                line = text.count("\n", 0, m.start()) + 1
                self.fail(f"{path.name}:{line}: {m.group(0)}")
        handler = (AGENT / "agent.c").read_text()
        self.assertIn("agent_hbcl_header(reply,", handler)
        # HBCS and HBCH end with agent_json_end: cut, they still parse.
        for name, fn in (("agent.c", "static int status_json("), ("info.c", "s32 agent_info_json(")):
            text = (AGENT / name).read_text()
            body = text[text.index(fn):]
            body = body[:body.index("\n}\n")]
            self.assertIn("return agent_json_end(buf, n, size, mark);", body, name)
            self.assertNotRegex(body, r"agent_jcat\(buf, &n, size,", f"{name}: a part past the marker's room")

    def test_no_monitor_before_init(self):
        """hbc_agent_alive() and hbc_agent_fatal() before hbc_agent_init()
        start no monitor (as hbc_agent.h says): one started then would read
        hang_s before init set it, once, for good.

        A text check: agent.c needs libogc and has no host build, and the
        guard is a state check, not a decision portable.c could take.
        docs/review.md ("Tests and checks the 1.16.5 hbc_agent clean-up
        left") says when it becomes a behaviour test."""
        text = (AGENT / "agent.c").read_text()
        for fn in ("u32 agent_monitor_start(void) {", "void hbc_agent_alive(void) {"):
            first = text[text.index(fn):].split("\n")[1]
            self.assertIn("state != AGENT_RUNNING", first, f"{fn} starts {first.strip()!r}")

    def test_overlay_exit_find_and_close(self):
        """overlay.c (Wii only, so read as text): an Exit whose hbc_leave()
        comes back leaves for HBC (libogc has turned interrupts off by then,
        so the overlay's next frame wait would never end); a Find whose chime
        cannot start says so; closing ends a calibration left running.

        A text check, so it passes for any code with this text: each is a
        call in libogc-bound code (hbc_leave, the speaker, WPAD) with no
        decision portable.c could take. docs/review.md ("Tests and checks the
        1.16.5 hbc_agent clean-up left") says when it becomes a behaviour
        test."""
        text = (AGENT / "overlay.c").read_text()
        do_exit = text[text.index("static void do_exit("):]
        do_exit = do_exit[:do_exit.index("\n}\n")]
        after = do_exit[do_exit.index("hbc_leave("):]
        self.assertIn("agent_leave();", after, "do_exit returns when hbc_leave does")
        find = text[text.index("static void find_start("):]
        find = find[:find.index("\n}\n")]
        self.assertRegex(find, r"if \(!fx_sound\(chan, &chime\)\) \{\s*toast\(")
        home = text[text.index("static s32 home("):]
        home = home[home.index("// Give the app its picture back"):home.index("\n}\n")]
        self.assertIn("cal_run.chan = -1;", home, "a calibration outlives the overlay")

    def test_preview_shot_toast(self):
        """overlay_preview shows the Shot toast the Wii shows: the saved
        file's path alone, as overlay.c's screenshot() names it."""
        fmt = re.search(r'snprintf\(path, size, "([^"]+)"', (AGENT / "overlay.c").read_text()).group(1)
        preview = (root / "tests/host/overlay_preview/preview.c").read_text()
        shown = re.search(r'case OVA_SHOT: snprintf\(ext\.toast, sizeof\(ext\.toast\), "([^"]+)"', preview).group(1)
        self.assertEqual(shown, fmt.replace("%s", "agent_app").replace("%03d", "001"))

    def test_overlay_no_dead_code(self):
        """Every drawing call ov_draw.h declares has a caller in the agent,
        and overlay.c fills every field of ov_ext that ov_ui.c reads (an
        unset `searching` once kept a "Press 1+2..." label that never
        showed)."""
        others = "".join(p.read_text() for p in AGENT.glob("*.c") if p.name != "ov_draw.c")
        for name in re.findall(r"(?m)^\w[\w\s\*]*?\b(ov_\w+)\(", (AGENT / "ov_draw.h").read_text()):
            self.assertTrue(re.search(rf"\b{name}\(", others), f"ov_draw.h: {name} has no caller")
        ui_h = (AGENT / "ov_ui.h").read_text()
        ext = ui_h[ui_h.index("typedef struct {\n\tchar app["):ui_h.index("} ov_ext;")]
        ext = re.sub(r"/\*.*?\*/", "", ext, flags=re.S)
        overlay = (AGENT / "overlay.c").read_text()
        fields = [re.sub(r"[*\s]|\[.*", "", d)
                  for decl in re.findall(r"(?m)^\t(?:const |unsigned )*\w+ (.*);", ext)
                  for d in decl.split(",")]
        self.assertIn("toast", fields)
        for field in fields:
            self.assertTrue(re.search(rf"(->|\.){field}\b", overlay), f"ov_ext.{field} is never set")


if __name__ == "__main__":
    unittest.main()
