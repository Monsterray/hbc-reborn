"""HBC's own HBCS reply (status_json in channel/channelapp/source/devnet.c)
built on the PC by tests/host/devnet_status_host/test.c, with stand-ins for
what it calls and every optional member present: in every buffer size from
32 bytes to past the whole reply it stays inside its buffer and parses as
JSON; one that does not fit ends at its last whole member with
"truncated":true, keeping the members before it, as the agent's HBCS does
(Q90). Its "usb_drives" is usbmsd.c's own usbmsd_json, which alone, in every
size from 1 byte, stays inside its buffer too (issue #49). What this cannot show: the real members' text on a Wii, which
tests/dolphin and tests/wii read through hbc.py status."""

import json
import pathlib
import sys
import unittest

root = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(root / "tests" / "lib"))
import testenv  # noqa: E402,F401
import hostcc  # noqa: E402

DEVNET = root / "channel/channelapp/source/devnet.c"
AGENT = root / "sdk/hbc_agent"


USBMSD = root / "channel/channelapp/source/usbmsd.c"


def part(path, start, end_after):
    """path's text from start to the end of the function that end_after begins."""
    text = path.read_text()
    return text[text.index(start):text.index("\n}\n", text.index(end_after)) + 3]


@hostcc.requires_cc
class StatusTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        parts = hostcc.sources("devnet_status", {
            "devnet_status_part.c": part(DEVNET, "static const char *device_names", "static s32 status_json("),
            "usbmsd_json_part.c": part(USBMSD, "int usbmsd_json(", "int usbmsd_json(")})
        cls.exe = hostcc.build("devnet_status", [
            "-std=c99", "-O1", "-g", "-Wall", "-Werror", "-Wno-unused-variable", "-Wno-unused-function",
            "-D_CRT_SECURE_NO_WARNINGS", "-I", parts, "-I", AGENT,
            root / "tests/host/devnet_status_host/test.c", AGENT / "portable.c"], asan=True)

    def replies(self, what):
        run = hostcc.run(self, [self.exe, what], ok=False, text=True)
        self.assertEqual(run.returncode, 0, run.stdout[-2000:] + run.stderr)
        self.assertIn(f"PASS {what}", run.stdout)
        for line in run.stdout.splitlines():
            if line.startswith("JSON "):
                size, n, text = line[5:].split(" ", 2)
                yield int(size), text

    def test_usbmsd_json_every_size(self):
        """usbmsd.c's own usbmsd_json in every size from 1 byte: it stays inside its buffer (its old n += snprintf
        ran past it once cut, issue #49), and the whole part is the two drives' members."""
        texts = list(self.replies("usbmsd"))
        whole = texts[-1][1]
        self.assertEqual(json.loads("{" + whole[1:] + "}")["usb_drives"],
                         [{"vid": "0781", "pid": "5567", "lun": 0, "usb2": True, "write_ms": 1850,
                           "fail": {"op": "write", "code": -10008, "ms": 10003, "sector": 4096}},
                          {"why": "no answer to INQUIRY", "vid": "152d", "pid": "0578", "code": -7022}])
        for size, text in texts:
            self.assertEqual(text, whole[:size - 1], f"size {size}")

    def test_every_size_parses(self):
        replies = []
        for size, text in self.replies("status"):
            try:
                replies.append((size, json.loads(text)))
            except ValueError:
                self.fail(f"size {size}: not JSON: {text}")
        keys = list(replies[-1][1])
        self.assertNotIn("truncated", keys)
        for name in ("version", "crash", "usb_drives", "upload", "app_list", "remotes", "ehci", "calls"):
            self.assertIn(name, keys)
        cut = 0
        for size, reply in replies:
            got = [k for k in reply if k != "truncated"]
            self.assertEqual(got, keys[:len(got)], f"size {size}: not the reply's first members")
            if "truncated" in reply:
                cut += 1
                self.assertIs(reply["truncated"], True)
            else:
                # Uncut, it lacks at most the last two, which drop themselves
                # when they do not fit (usbstart_ehci_json, bootlog_json).
                self.assertGreaterEqual(len(got), len(keys) - 2, f"size {size}: {got[-3:]}")
        self.assertGreater(cut, 100)


if __name__ == "__main__":
    unittest.main()
