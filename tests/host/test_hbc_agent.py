"""sdk/hbc_agent's API as an app sees it: one version number
(HBC_AGENT_VERSION_MAJOR/MINOR/PATCH in hbc_agent.h) that README.md's
Version line, sdk/README.md's table and HBCS "agent_version" agree with;
no HBC_AGENT_HAS_* feature macros left (the version replaced them); and the
README's link line is the one examples/minimal links with. And the agent's
libogc-free code (portable.h, portable.c) built on the PC by
tests/host/hbc_agent_host/test.c: the thread list's priorities match
libogc2's own mapping, agent_jcat stops at its buffer's end, and HBCL's
header line fits its 64 bytes with any app name. And agent.c, overlay.c,
sysmenu.c and info.c built on the PC against a libogc stub by
tests/host/hbc_agent_host/ogc_test.c, with the Wii's memory mapped at its
real addresses: HBCS and HBCH parse in every buffer size; DEV > Info's
Console row; no monitor before init; the agent's thread starts no
network while the app leaves, and starts it again after a lost address; hbc_agent_home() draws into its own
framebuffers, from MEM2 too, and its -EBUSY and -ENODEV; an Exit whose reset comes back
leaves through the way out; a Find whose chime fails says so; closing ends
a calibration; poll() sets every ov_ext field; and what a pointer costs the
overlay (P1/P2, counted). No reply in sdk/hbc_agent is built with an
unbounded `n += snprintf(`, and ov_draw.h has no drawing call nothing
uses."""

import json
import pathlib
import re
import subprocess
import sys
import unittest

root = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(root / "tests" / "lib"))
import testenv  # noqa: E402,F401
import hostcc  # noqa: E402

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


@hostcc.requires_cc
class PortableTest(unittest.TestCase):
    """portable.h/.c built on the PC (tests/host/hbc_agent_host/test.c),
    under AddressSanitizer where the compiler has it."""

    @classmethod
    def setUpClass(cls):
        cls.exe = hostcc.build("hbc_agent_host", ["-std=c99", "-O1", "-g", "-Wall", "-Wextra", "-Werror",
                                                  "-D_CRT_SECURE_NO_WARNINGS", "-I", AGENT,
                                                  root / "tests/host/hbc_agent_host/test.c", AGENT / "portable.c"],
                               asan=True)

    def run_host(self, name):
        r = hostcc.run(self, [self.exe, name], text=True)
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
        r = hostcc.run(self, [self.exe, "jsonend"], text=True)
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


def ext_fields():
    """The fields of ov_ext (ov_ui.h), in order."""
    ui_h = (AGENT / "ov_ui.h").read_text()
    ext = ui_h[ui_h.index("typedef struct {\n\tchar app["):ui_h.index("} ov_ext;")]
    ext = re.sub(r"/\*.*?\*/", "", ext, flags=re.S)
    return [re.sub(r"[*\s]|\[.*", "", d)
            for decl in re.findall(r"(?m)^\t(?:const |unsigned )*\w+ (.*);", ext)
            for d in decl.split(",")]


def build_ogc_host():
    """Build tests/host/hbc_agent_host/ogc_test.c with agent.c, overlay.c,
    sysmenu.c, ov_ui.c, ov_draw.c and portable.c against the libogc stub;
    return the program's path. No AddressSanitizer: the harness maps the
    Wii's memory at 0x80000000-0xd3ffffff, where ASan keeps its shadow."""
    host = root / "tests/host/hbc_agent_host"
    gen = hostcc.sources("ogc_test", {"ext_fields.h": "#define EXT_FIELDS(F) "
                                      + " ".join(f"F({f})" for f in ext_fields()) + "\n"})
    return hostcc.build("ogc_test", [
        "-std=gnu11", "-O1", "-g", "-Wall", "-Wextra", "-Werror", "-Wno-unused-parameter",
        "-Wno-unused-function", "-Wno-pointer-to-int-cast", "-Wno-int-to-pointer-cast",
        "-Wno-missing-field-initializers",
        "-D_CRT_SECURE_NO_WARNINGS", "-I", host / "ogc", "-I", host, "-I", AGENT,
        "-I", root / "channel/channelapp/source", "-I", gen,
        *(host / f for f in ("ogc_test.c", "ogc_stub.c", "wiimem.c", "agent_tu.c", "overlay_tu.c", "draw_tu.c", "info_tu.c")),
        *(AGENT / f for f in ("ov_ui.c", "portable.c", "sysmenu.c")),
        *([] if sys.platform == "win32" else ["-lm"])])


@hostcc.requires_cc
@unittest.skipIf(sys.platform == "darwin", "macOS keeps the low 4 GiB unmapped: no Wii memory map")
class OgcHostTest(unittest.TestCase):
    """agent.c, overlay.c and sysmenu.c built on the PC against a small libogc
    stub (tests/host/hbc_agent_host/ogc_test.c), with the Wii's MEM1 and MEM2
    mapped at their real addresses: each scenario drives the real code."""

    @classmethod
    def setUpClass(cls):
        cls.exe = build_ogc_host()

    def run_host(self, name):
        r = subprocess.run([str(self.exe), name], capture_output=True, text=True, timeout=60)
        if r.returncode == 3 and r.stdout.startswith("SKIP"):
            self.skipTest(r.stdout.strip())
        self.assertNotIn("FAIL:", r.stdout, r.stdout + r.stderr)
        self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
        self.assertIn(f"PASS {name}", r.stdout)
        return r.stdout

    def test_monitor(self):
        """hbc_agent_alive() and hbc_agent_fatal() before hbc_agent_init()
        start no monitor (as hbc_agent.h says): one started then would read
        hang_s before init set it, once, for good. A fatal then still writes
        the crash block and exits; after init, alive starts the monitor once."""
        self.run_host("monitor")

    def test_network(self):
        """The agent's thread run against a scripted network: it listens on
        every address; starts no join once the app is leaving (exit(), the
        agent's own exit, net_deinit() a few seconds before exit()); starts
        again 5 s after a net_deinit() in an app that goes on, and after a
        lost address (netjoin_lost())."""
        self.run_host("network")

    def test_status(self):
        """HBCS (agent.c's status_json, with overlay.c's members) in every
        buffer size from 1 byte to past the whole reply: nothing written past
        the buffer; below AGENT_JSON_TAIL (19) an empty string; above, JSON
        that holds the whole reply's first members in order, and
        "truncated":true exactly when members are missing (Q82)."""
        whole = self.every_size("status", vary={"time"})
        keys = list(whole)
        self.assertEqual((keys[:3], keys[-1]), (["agent", "version", "agent_version"], "tcp_last_failure"))
        self.assertEqual((whole["app"], whole["app_version"], whole["last"]["bytes"]), ("status ?app?", "1.2", 1234))

    def test_info(self):
        """HBCH (info.c's agent_info_json) in every buffer size, as
        test_status: whole pages only, "truncated":true when one is missing,
        and a quote or backslash in a value made an apostrophe or slash."""
        whole = self.every_size("info")
        self.assertEqual(list(whole), ["System", "Video", "Storage", "USB", "Network"])
        self.assertEqual(whole["System"]["Console"], "Wii RVL-001('x/)")

    def test_storage(self):
        """DEV > Info's drive rows (info.c): a small drive in MB, not "0.0
        GB"; HBC mounts each drive before it reads, and says what is on one it
        cannot; an app's own are only the ones it mounted."""
        got = [line[8:] for line in self.run_host("storage").splitlines() if line.startswith("STORAGE ")]
        self.assertEqual(got, [
            "app, none | Not mounted by the app | Not mounted by the app | (no row)",
            "app, two | SDXC, 125.1 GB, 1000.0 MB free | 49.0 MB, 0.0 MB free | (no row)",
            "HBC | SDXC, 125.1 GB, 1000.0 MB free | 49.0 MB, 0.0 MB free | No FAT: MBR types 07 (NTFS/exFAT)",
            "error | " + " | ".join(["Mounted, size unknown (error 5)"] * 3),
            "HBC, none | None | None | (no row)"])

    def test_console(self):
        """DEV > Info's Console row (info.c's System page) names a vWii a Wii
        U in Wii mode by HW_CHIPREVID, or with AHBPROT closed (chip unread) by
        its Wii Menu's version, 608-610 (Q52); other Menu versions, the Wii
        mini's and an unread one (0) leave it a Wii."""
        got = [line[8:] for line in self.run_host("console").splitlines() if line.startswith("CONSOLE ")]
        named = {481: "4.2U", 512: "4.3J", 513: "4.3U", 514: "4.3E", 518: "4.3K", 608: "4.3J (vWii)",
                 609: "4.3U (vWii)", 610: "4.3E (vWii)", 4609: "4.3U (Wii mini)", 4610: "4.3E (Wii mini)"}
        want = []
        for chip in (0, 1):
            for menu in (0, 481, 512, 513, 514, 518, 607, 608, 609, 610, 611, 4609, 4610):
                console = "Wii U, in Wii mode " if chip or 608 <= menu <= 610 else "Wii "
                row = "(no row)" if not menu else f"{named[menu]} (v{menu})" if menu in named else f"v{menu}"
                want.append(f"{chip} {menu} | {console}RVL-001(USA) | {row}")
        self.assertEqual(got, want)

    def every_size(self, name, vary=()):
        """The scenario's "JSON size text" lines, from size 1 up: below 19
        (AGENT_JSON_TAIL) empty; then JSON whose members are the whole
        reply's first ones, equal to them (but those in vary). It is cut,
        with "truncated":true, exactly when the whole would not leave the
        marker's room (agent_json_end: n < size - 19 - 1), so every reply
        missing a member says so. Returns the whole."""
        replies = [(int(size), text) for size, text in
                   (line[5:].split(" ", 1) for line in self.run_host(name).splitlines() if line.startswith("JSON "))]
        self.assertEqual([s for s, _ in replies], list(range(1, len(replies) + 1)))
        whole = json.loads(replies[-1][1])
        self.assertNotIn("truncated", whole)
        n = len(replies[-1][1])
        for size, text in replies:
            if size < 19:
                self.assertEqual(text, "", f"size {size}")
                continue
            reply = json.loads(text)
            cut = reply.pop("truncated", False)
            self.assertEqual(list(reply), list(whole)[:len(reply)], f"size {size}: not the whole's first members")
            for k in reply.keys() - set(vary):
                self.assertEqual(reply[k], whole[k], f"size {size}: {k}")
            self.assertIs(cut, size <= n + 20, f"size {size}: {text}")
        return whole

    def test_own(self):
        """hbc_agent_home() draws into framebuffers of its own wherever the
        heap gives them (the VI scans MEM2 too), not over the app's frame,
        which it leaves as it was; it opens nothing with no framebuffer on
        screen (-EBUSY) or after hbc_agent_stop() (-ENODEV); and
        hbc_agent_push_keys(NULL) presses nothing."""
        self.run_host("own")

    def test_exit(self):
        """An Exit to the System Menu, Restart or Power off whose hbc_leave()
        comes back (libogc's reset returned) leaves for HBC through the way
        out with Priiloader's word cleared: libogc has turned interrupts off
        by then, so the overlay's next frame wait would never end."""
        self.run_host("exit")

    def test_find(self):
        """A Find whose chime cannot start (wiispk_play fails) says so in a
        toast and leaves no Find running; one that starts runs, no toast."""
        self.run_host("find")

    def test_calclose(self):
        """Closing the HOME overlay ends a calibration left running, so it
        does not go on at the next open."""
        self.run_host("calclose")

    def test_overlay_never_waits_for_an_address(self):
        """libogc's net_gethostip() sleeps 5 x 100 ms while the Wii has no
        address, and poll() runs every frame: the overlay asks agent_ip()."""
        for name in ("overlay.c", "info.c"):
            self.assertNotIn("net_gethostip(", (AGENT / name).read_text(encoding="utf-8"), name)

    def test_ext(self):
        """overlay.c's poll() sets every field of ov_ext (ov_ui.h) that ov_ui.c
        reads: an unset `searching` once kept a "Press 1+2..." label that
        never showed. Every byte poisoned, one frame, no field left poison."""
        self.run_host("ext")

    def test_cost(self):
        """The shape of P1 and P2 (docs/review.md, "HOME overlay speed with a
        pointer on screen"), counted: a settled overlay with no pointer draws
        nothing; with a remote pointing, IR jitter redraws every frame, each a
        full dim copy of the frozen frame and ov_sprite_at's 135x135 square
        around the hand. The time on a Wii is an attended step."""
        self.run_host("cost")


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

    def test_preview_shot_toast(self):
        """overlay_preview shows the Shot toast the Wii shows: the saved
        file's path alone, as overlay.c's screenshot() names it."""
        fmt = re.search(r'snprintf\(path, size, "([^"]+)"', (AGENT / "overlay.c").read_text()).group(1)
        preview = (root / "tests/host/overlay_preview/preview.c").read_text()
        shown = re.search(r'case OVA_SHOT: snprintf\(ext\.toast, sizeof\(ext\.toast\), "([^"]+)"', preview).group(1)
        self.assertEqual(shown, fmt.replace("%s", "agent_app").replace("%03d", "001"))

    def test_ov_draw_no_dead_code(self):
        """Every drawing call ov_draw.h declares has a caller in the agent.
        A text check on purpose: "no caller" is a property of the source, not
        of anything the code does (OgcHostTest.test_ext checks ov_ext's fields
        by running poll())."""
        others = "".join(p.read_text() for p in AGENT.glob("*.c") if p.name != "ov_draw.c")
        for name in re.findall(r"(?m)^\w[\w\s\*]*?\b(ov_\w+)\(", (AGENT / "ov_draw.h").read_text()):
            self.assertTrue(re.search(rf"\b{name}\(", others), f"ov_draw.h: {name} has no caller")


if __name__ == "__main__":
    unittest.main()
