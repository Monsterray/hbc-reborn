"""Compile the pattern matcher and protected-path check of HBCF op E
(tests/host/devfile_rm_host)."""

import pathlib
import sys
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "tests" / "lib"))
import hostcc  # noqa: E402


@hostcc.requires_cc
class DevfileRmTest(unittest.TestCase):
    def test_glob_and_protected_paths(self):
        exe = hostcc.build("devfile_rm", ["-std=c99", "-Wall", "-Werror", "-I", ROOT / "channel/channelapp/source",
                                          ROOT / "tests/host/devfile_rm_host/main.c"])
        hostcc.run(self, [exe])


if __name__ == "__main__":
    unittest.main()
