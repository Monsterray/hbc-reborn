#!/usr/bin/env python3
"""tests/wii/wii_move.py --clean-leftover: an earlier run's folder (token
and seed-1 test data) is removed; a changed byte, an extra or missing file
or folder, or a token that is not one leaves the card untouched."""

import pathlib
import sys
import tempfile
import unittest
import zlib
from unittest import mock

root = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(root / "tests" / "lib"))
import testenv  # noqa: E402,F401
import hbc  # noqa: E402
import wii_move  # noqa: E402

TOP, MARK = wii_move.TOP, wii_move.MARK


class FakeCard:
    """TOP as a flat {rel: bytes} of files plus a set of folders."""

    def __init__(self, data):
        self.dirs, files = hbc.local_tree(str(data))
        self.dirs = {"h"} | {f"h/{d}" for d in self.dirs}
        self.files = {f"h/{rel}": pathlib.Path(p).read_bytes() for rel, p in files.items()}
        self.files[MARK] = b"0123456789abcdef"
        self.removed = False

    def rel(self, remote):
        self.assert_inside(remote)
        return remote[len(TOP) + 1:]

    @staticmethod
    def assert_inside(remote):
        if not remote.startswith(TOP + "/"):
            raise AssertionError(f"{remote} is outside {TOP}")

    def exists(self, wii, remote):
        return remote == TOP and not self.removed

    def tree(self, wii, top):
        assert top == TOP
        return ({d: {"type": "d"} for d in self.dirs},
                {f: {"type": "f", "size": len(b)} for f, b in self.files.items()})

    def get(self, wii, remote, **_):
        return self.files[self.rel(remote)]

    def crc(self, wii, remote, size=0):
        b = self.files[self.rel(remote)]
        return len(b), zlib.crc32(b)

    def remove(self, wii, remote, out=print, force=False):
        assert remote == TOP
        self.removed = True
        return len(self.files) + len(self.dirs)

    def run(self, data):
        with mock.patch.object(hbc, "remote_exists", self.exists), \
             mock.patch.object(hbc, "remote_tree_entries", self.tree), \
             mock.patch.object(hbc, "get_file", self.get), \
             mock.patch.object(hbc, "checksum", self.crc), \
             mock.patch.object(hbc, "remove_tree", self.remove):
            return wii_move.clean_leftover("w", data, out=lambda *_: None)


class CleanLeftover(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.tmp = tempfile.TemporaryDirectory()
        cls.data = pathlib.Path(cls.tmp.name) / "data"
        wii_move.make_data(cls.data, 1)

    @classmethod
    def tearDownClass(cls):
        cls.tmp.cleanup()

    def test_seed1_data_is_81_files(self):
        _, files = hbc.local_tree(str(self.data))
        self.assertEqual(len(files), 81)
        self.assertEqual(sum(pathlib.Path(p).stat().st_size for p in files.values()), 9826251)

    def test_exact_leftover_is_removed(self):
        card = FakeCard(self.data)
        self.assertTrue(card.run(self.data))
        self.assertTrue(card.removed)

    def test_nothing_there(self):
        card = FakeCard(self.data)
        card.removed = True
        self.assertTrue(card.run(self.data))

    def test_anything_else_is_left_alone(self):
        def flip(c):
            b = bytearray(c.files["h/big.bin"])
            b[12345] ^= 1
            c.files["h/big.bin"] = bytes(b)

        changes = {
            "changed byte": flip,
            "shorter file": lambda c: c.files.update({"h/mid/m03.bin": c.files["h/mid/m03.bin"][:-1]}),
            "extra file": lambda c: c.files.update({"h/notes.txt": b"mine"}),
            "extra file at the top": lambda c: c.files.update({"save.bin": b"x"}),
            "missing file": lambda c: c.files.pop("h/small/s1/f25.txt"),
            "extra folder": lambda c: c.dirs.add("h/photos"),
            "missing folder": lambda c: c.dirs.discard("h/empty"),
            "no token": lambda c: c.files.pop(MARK),
            "token not hex": lambda c: c.files.update({MARK: b"0123456789ABCDEF"}),
            "token too long": lambda c: c.files.update({MARK: b"0123456789abcdef0"}),
        }
        for what, change in changes.items():
            with self.subTest(what):
                card = FakeCard(self.data)
                change(card)
                self.assertFalse(card.run(self.data))
                self.assertFalse(card.removed)


if __name__ == "__main__":
    unittest.main()
