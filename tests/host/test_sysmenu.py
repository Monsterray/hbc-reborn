"""Leaving for the System Menu with Priiloader on the Wii (sdk/hbc_agent/
sysmenu.c) on a PC: which magic word each exit leaves, and that the word lands
where Priiloader's CheckMagicWords() reads it, unaligned and big endian.

An exit to the System Menu must leave "Pune" (Priiloader boots the System
Menu, whatever its autoboot and Return-to settings say); Priiloader's menu
gets "Daco"; a restart or a power-off leaves no word, so an old one cannot
steer the next boot."""

import pathlib
import subprocess
import sys
import tempfile
import unittest

root = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(root / "tests" / "lib"))
import testenv  # noqa: E402,F401  tools/ and every test layer on sys.path
import test_cdblog  # noqa: E402

CC = test_cdblog.CC
SYSTEM_MENU, PRIILOADER_MENU, RESTART, POWER_OFF = range(4)
DACO, PUNE, ABRA = 0x4461636F, 0x50756E65, 0x41627261


@unittest.skipUnless(CC, "no C compiler")
class SysmenuTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.tmp = tempfile.TemporaryDirectory()
        cls.exe = pathlib.Path(cls.tmp.name) / "sysmenu_host"
        subprocess.run([CC, "-std=c99", "-O2", "-Wall", "-Wextra", "-Werror",
                        "-D_CRT_SECURE_NO_WARNINGS", "-DSYSMENU_HOST",
                        "-I", str(root / "sdk/hbc_agent"),
                        str(root / "tests/host/sysmenu_host/main.c"),
                        str(root / "sdk/hbc_agent/sysmenu.c"), "-o", str(cls.exe)], check=True)

    @classmethod
    def tearDownClass(cls):
        cls.tmp.cleanup()

    def run_host(self, *args):
        return subprocess.run([str(self.exe), *map(str, args)], check=True,
                              capture_output=True, text=True).stdout.split("\n")[:-1]

    def leave(self, to):
        return int(self.run_host("leave", to)[0], 16)

    def test_system_menu_leaves_pune(self):
        self.assertEqual(self.leave(SYSTEM_MENU), PUNE)

    def test_priiloader_menu_leaves_daco(self):
        self.assertEqual(self.leave(PRIILOADER_MENU), DACO)

    def test_restart_and_power_off_leave_no_word(self):
        self.assertEqual(self.leave(RESTART), 0)
        self.assertEqual(self.leave(POWER_OFF), 0)

    def test_words_are_priiloaders_ascii(self):
        self.assertEqual(DACO.to_bytes(4, "big"), b"Daco")
        self.assertEqual(PUNE.to_bytes(4, "big"), b"Pune")
        self.assertEqual(ABRA.to_bytes(4, "big"), b"Abra")

    def test_store_writes_both_addresses_big_endian_and_nothing_else(self):
        out = self.run_host("store", "%x" % PUNE)
        self.assertEqual(out, ["8132fffb: 50 75 6e 65", "817feff0: 50 75 6e 65", "nonzero 8"])

    def test_store_none_clears_the_words(self):
        # A word cleared after a store: the image is stored into a zeroed
        # buffer, so only the bytes written show; NONE writes zeros.
        out = self.run_host("store", "0")
        self.assertEqual(out, ["8132fffb: 00 00 00 00", "817feff0: 00 00 00 00", "nonzero 0"])

    def test_priiloader_check_finds_each_word_at_either_address(self):
        for word, name in ((DACO, "daco"), (PUNE, "pune"), (ABRA, "abra")):
            # at both addresses, then at the second only
            self.assertEqual(self.run_host("reads", "%x" % word), [name, name])
        self.assertEqual(self.run_host("reads", "0"), ["none", "none"])


if __name__ == "__main__":
    unittest.main()
