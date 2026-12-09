"""Page boundaries and held-key timing for the app picker
(tests/host/browser_nav_host)."""

import pathlib
import sys
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "tests" / "lib"))
import hostcc  # noqa: E402


@hostcc.requires_cc
class BrowserNavigationTest(unittest.TestCase):
    def test_edges_and_repeat(self):
        exe = hostcc.build("browser_nav", ["-std=c99", "-Wall", "-Wextra", "-Werror",
                                           "-I", ROOT / "channel/channelapp/source",
                                           ROOT / "tests/host/browser_nav_host/main.c"])
        hostcc.run(self, [exe])


if __name__ == "__main__":
    unittest.main()
