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
import os
import pathlib
import shutil
import subprocess
import sys
import tempfile
import unittest

root = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(root / "tests" / "lib"))
import testenv  # noqa: E402,F401

CC = os.environ.get("CC") or shutil.which("clang") or shutil.which("gcc") or shutil.which("cc")
DEVNET = root / "channel/channelapp/source/devnet.c"
AGENT = root / "sdk/hbc_agent"


USBMSD = root / "channel/channelapp/source/usbmsd.c"


def part(path, start, end_after):
    """path's text from start to the end of the function that end_after begins."""
    text = path.read_text()
    return text[text.index(start):text.index("\n}\n", text.index(end_after)) + 3]


@unittest.skipUnless(CC, "no C compiler")
class StatusTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.tmp = tempfile.TemporaryDirectory()
        tmp = cls.tmp.name
        pathlib.Path(tmp, "devnet_status_part.c").write_bytes(
            part(DEVNET, "static const char *device_names", "static s32 status_json(").encode())
        pathlib.Path(tmp, "usbmsd_json_part.c").write_bytes(
            part(USBMSD, "int usbmsd_json(", "int usbmsd_json(").encode())
        cls.exe = pathlib.Path(tmp, "devnet_status.exe" if os.name == "nt" else "devnet_status")
        env = dict(os.environ, TMP=tmp, TEMP=tmp, TMPDIR=tmp)
        base = [CC, "-std=c99", "-O1", "-g", "-Wall", "-Werror", "-Wno-unused-variable",
                "-Wno-unused-function", "-D_CRT_SECURE_NO_WARNINGS", "-I", tmp, "-I", str(AGENT),
                str(root / "tests/host/devnet_status_host/test.c"), str(AGENT / "portable.c"),
                "-o", str(cls.exe)]
        asan = subprocess.run(base[:1] + ["-fsanitize=address"] + base[1:], capture_output=True,
                              env=env).returncode == 0
        if not asan or subprocess.run([str(cls.exe)], capture_output=True).returncode != 2:
            subprocess.run(base, check=True, env=env)

    @classmethod
    def tearDownClass(cls):
        cls.tmp.cleanup()

    def replies(self, what):
        run = subprocess.run([str(self.exe), what], capture_output=True, text=True, timeout=60)
        self.assertNotIn("AddressSanitizer", run.stderr)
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
                         [{"vid": "0781", "pid": "5567", "lun": 0, "usb2": True},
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
