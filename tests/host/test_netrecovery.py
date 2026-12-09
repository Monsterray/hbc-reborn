"""Exercise cleanup supervision independently of the wedged worker mutex
(tests/host/netrecovery_host, with a clock it sets)."""
import pathlib
import sys
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "tests" / "lib"))
import hostcc  # noqa: E402

HOST = ROOT / "tests/host/netrecovery_host"


@hostcc.requires_cc
class NetrecoveryTest(unittest.TestCase):
    def test_restart_escalation(self):
        exe = hostcc.build("netrecovery", ["-std=c99", "-Wall", "-Wextra", "-Werror",
                                           "-I", HOST / "include", "-I", ROOT / "tests/host/ogc_common",
                                           "-I", ROOT / "channel/channelapp/source",
                                           HOST / "main.c", ROOT / "channel/channelapp/source/netrecovery.c"])
        hostcc.run(self, [exe])


if __name__ == "__main__":
    unittest.main()
