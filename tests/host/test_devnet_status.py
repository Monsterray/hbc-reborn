"""HBC's own HBCS reply (status_json in channel/channelapp/source/devnet.c)
built on the PC by tests/host/devnet_status_host/test.c, with stand-ins for
what it calls and every optional member present: in every buffer size from
32 bytes to past the whole reply it stays inside its buffer and parses as
JSON; one that does not fit ends at its last whole member with
"truncated":true, keeping the members before it, as the agent's HBCS does
(Q90). What this cannot show: the real members' text on a Wii, which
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


def status_part():
    """devnet.c from its first static to the end of status_json."""
    text = DEVNET.read_text()
    start = text.index("static const char *device_names")
    end = text.index("\n}\n", text.index("static s32 status_json(")) + 3
    return text[start:end]


@unittest.skipUnless(CC, "no C compiler")
class StatusTest(unittest.TestCase):
    def test_every_size_parses(self):
        with tempfile.TemporaryDirectory() as tmp:
            pathlib.Path(tmp, "devnet_status_part.c").write_bytes(status_part().encode())
            exe = pathlib.Path(tmp, "devnet_status.exe" if os.name == "nt" else "devnet_status")
            env = dict(os.environ, TMP=tmp, TEMP=tmp, TMPDIR=tmp)
            base = [CC, "-std=c99", "-O1", "-g", "-Wall", "-Werror", "-Wno-unused-variable",
                    "-Wno-unused-function", "-D_CRT_SECURE_NO_WARNINGS", "-I", tmp, "-I", str(AGENT),
                    str(root / "tests/host/devnet_status_host/test.c"), str(AGENT / "portable.c"),
                    "-o", str(exe)]
            asan = subprocess.run(base[:1] + ["-fsanitize=address"] + base[1:], capture_output=True,
                                  env=env).returncode == 0
            if not asan or subprocess.run([str(exe)], capture_output=True).returncode != 2:
                subprocess.run(base, check=True, env=env)
            run = subprocess.run([str(exe), "status"], capture_output=True, text=True, timeout=60)
        self.assertNotIn("AddressSanitizer", run.stderr)
        self.assertEqual(run.returncode, 0, run.stdout[-2000:] + run.stderr)
        self.assertIn("PASS status", run.stdout)
        replies = []
        for line in run.stdout.splitlines():
            if line.startswith("JSON "):
                size, n, text = line[5:].split(" ", 2)
                try:
                    replies.append((int(size), json.loads(text)))
                except ValueError:
                    self.fail(f"size {size}: not JSON: {text}")
        keys = list(replies[-1][1])
        self.assertNotIn("truncated", keys)
        for name in ("version", "crash", "upload", "app_list", "remotes", "ehci", "calls"):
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
