"""When HBC starts itself again for a network that does not come up: once, and
never without a connection set up (tests/host/netreload_host)."""
import pathlib
import sys
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "tests" / "lib"))
import hostcc  # noqa: E402

HOST = ROOT / "tests/host/netreload_host"


@hostcc.requires_cc
class NetreloadTest(unittest.TestCase):
    def test_reload_once(self):
        exe = hostcc.build("netreload", ["-std=gnu99", "-Wall", "-Wextra", "-Werror",
                                         "-I", ROOT / "tests/host/ogc_common",
                                         "-I", ROOT / "channel/channelapp/source",
                                         HOST / "main.c", ROOT / "channel/channelapp/source/netreload.c"])
        hostcc.run(self, [exe])

    def test_note_is_in_no_other_record(self):
        # The crash block ends where the note begins, and the kept log follows it.
        agent = (ROOT / "sdk/hbc_agent/hbc_agent.h").read_text(encoding="utf-8")
        note = 0x918000F0
        self.assertIn("#define HBC_CRASH_ADDR 0x91800020", agent)
        self.assertIn("#define HBC_LASTLOG_ADDR 0x91800100", agent)
        self.assertIn(f"#define NETRELOAD_ADDR {note:#x}",
                      (ROOT / "channel/channelapp/source/netreload.h").read_text(encoding="utf-8"))
        self.assertIn("_Static_assert(NETRELOAD_ADDR >= HBC_CRASH_ADDR + sizeof(hbc_crash_block)",
                      (ROOT / "channel/channelapp/source/main.c").read_text(encoding="utf-8"))


if __name__ == "__main__":
    unittest.main()
