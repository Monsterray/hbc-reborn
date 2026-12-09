"""Run the actual network wait against a busy/failed IOS and timed requests
(tests/host/netinit_host, with a fake clock)."""
import pathlib
import sys
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "tests" / "lib"))
import hostcc  # noqa: E402

HOST = ROOT / "tests/host/netinit_host"


@hostcc.requires_cc
class NetinitTest(unittest.TestCase):
    def test_deadline_and_cancellation(self):
        exe = hostcc.build("netinit", ["-std=gnu99", "-Wall", "-Wextra", "-Werror",
                                       "-I", HOST / "include", "-I", ROOT / "tests/host/ogc_common",
                                       "-I", ROOT / "channel/channelapp/source",
                                       HOST / "main.c", ROOT / "channel/channelapp/source/netinit.c"])
        hostcc.run(self, [exe])


if __name__ == "__main__":
    unittest.main()
