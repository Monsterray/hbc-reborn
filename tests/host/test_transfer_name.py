"""Compile the transfer label selector used by HBC and the in-app agent
(tests/host/transfer_name_host)."""

import pathlib
import sys
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "tests" / "lib"))
import hostcc  # noqa: E402


@hostcc.requires_cc
class TransferNameTest(unittest.TestCase):
    def test_app_paths_and_other_transfers(self):
        exe = hostcc.build("transfer_name", ["-std=c99", "-Wall", "-Wextra", "-Werror",
                                             "-I", ROOT / "channel/channelapp/source",
                                             ROOT / "tests/host/transfer_name_host/main.c"])
        hostcc.run(self, [exe])


if __name__ == "__main__":
    unittest.main()
