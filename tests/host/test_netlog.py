"""The network log header (sdk/hbc_netlog) on a PC, against stub libogc
headers and a scripted fake network (tests/host/netlog_host): the block's
check, fill and validity, the network start-up (waited for, started again
after a failed one for 30 s in all, never with net_init (#63)), sends in
1024-byte pieces with partial sends looped, no-room and out-of-memory results
waited out, a 2 s stall or a hard error ending the log (the rest dropped, the
error kept), the agent's mute switch, a connect that is in progress, refused,
never answered (three 2 s attempts on new sockets) or answered on a later
attempt (#63), the drain at close, and init
again after the stream broke or closed (no recursion, one exit handler,
the old error cleared).

The fake clock moves only when the code waits, so the 2 s and 1.5 s limits
are checked without waiting. Real sockets, IOS's own blocking and the
low-memory block are for tests/dolphin and tests/wii."""

import pathlib
import re
import sys
import unittest

root = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(root / "tests" / "lib"))
import hostcc  # noqa: E402

host = root / "tests/host/netlog_host"

CASES = ["check", "valid_fill", "no_block", "net_retry", "net_gives_up", "net_busy", "net_refused", "chunks", "partial",
         "retry", "stall", "hard_error", "connect",
         "connect_timeout", "connect_retry", "connect_refused", "close", "close_linger", "reinit_after_break",
         "reinit_after_close"]
AGENT_CASES = ["mute", "chunks"]   # built with the agent's hbc_agent_log_muted


@hostcc.requires_cc
class NetlogTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.exe = {name: hostcc.build(f"netlog_{name}", ["-std=c99", "-O1", "-Wall", "-Wextra", "-Werror",
                                                         "-D_CRT_SECURE_NO_WARNINGS", *extra, "-I", host / "include",
                                                         "-I", root / "tests/host/ogc_common", "-I", root / "sdk/hbc_netlog", host / "test.c"])
                   for name, extra in (("plain", []), ("agent", ["-DNETLOG_TEST_AGENT"]))}

    def run_cases(self, build, cases):
        """All the cases in one run, each from the harness's reset; every case twice, after other cases each time
        (the list, then the list backwards), so state reset() misses shows up as a failure."""
        order = cases + cases[::-1]
        r = hostcc.run(self, [self.exe[build], *order], ok=False, capture_output=True, text=True, timeout=30)
        self.assertEqual((r.returncode, r.stdout.splitlines()), (0, [f"ok {c}" for c in order]), f"{build}: {r.stderr}")

    def test_cases(self):
        self.run_cases("plain", CASES)

    def test_with_agent(self):
        self.run_cases("agent", AGENT_CASES)

    def test_reset_names_every_variable(self):
        """Each case starts from reset(): it must set every file-scope variable the header and the harness change
        (a new one left out would carry one case's state into the next)."""
        src = (host / "test.c").read_text()
        body = re.search(r"^static void reset\(void\) \{\n(.*?)^\}", src, re.S | re.M)[1]
        names = []
        for text in ((root / "sdk/hbc_netlog/hbc_netlog.h").read_text(), src):
            text = re.sub(r"/\*.*?\*/|//[^\n]*", "", text, flags=re.S)
            for decl in re.findall(r"^(?:static|volatile) ([^;({]*(?:=\s*\{[^}]*\})?);", text, re.M):
                decl = re.sub(r"=\s*(\{[^}]*\}|[^,]*)", "", decl)   # initialisers
                if decl.startswith("const ") and "*" not in decl:
                    continue
                names += [re.search(r"(\w+)\s*(\[[^\]]*\])?\s*$", d)[1] for d in decl.split(",")]
        self.assertGreaterEqual(len(names), 30, names)
        self.assertEqual([n for n in names if not re.search(rf"\b{n}\b", body)], [])


if __name__ == "__main__":
    unittest.main()
