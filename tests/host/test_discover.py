"""Compile discover_is_query (channel/channelapp/source/discover.h) on the
host (tests/host/discover_host): HBC and the agent answer only a 16-byte
HBCU query with byte 4 zero, and never a datagram from port 4299, which is
another console's reply. Two Wiis that answered replies kept answering each
other (1.14 audit)."""

import pathlib
import sys
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "tests" / "lib"))
import hostcc  # noqa: E402

HOST = ROOT / "tests/host/discover_host"


@hostcc.requires_cc
class DiscoverTest(unittest.TestCase):
    def test_only_queries_are_answered(self):
        exe = hostcc.build("discover", ["-std=c99", "-Wall", "-Werror", "-I", HOST / "include",
                                        "-I", ROOT / "tests/host/ogc_common", "-I", ROOT / "channel/channelapp/source", HOST / "main.c"])
        hostcc.run(self, [exe])


if __name__ == "__main__":
    unittest.main()
