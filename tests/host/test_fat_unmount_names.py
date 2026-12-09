"""Every fatUnmount call in HBC, the SDK and the test apps names its volume with
the colon ("sd:", not "sd"): newlib's FindDevice takes a name without one as
the default device, so fatUnmount("usb") unmounted the SD card's volume and
left the USB drive's registered (issue #29)."""

import pathlib
import re
import unittest

root = pathlib.Path(__file__).resolve().parents[2]

CALL = re.compile(r"\bfatUnmount\s*\(([^;]*?)\)\s*;")
# A bare string literal without a colon, or a device table's bare name.
BAD = re.compile(r'^\s*"[^":]*"\s*$|\.name\s*$')


def calls():
    for folder in ("channel", "sdk", "tests/apps"):
        for path in sorted((root / folder).rglob("*")):
            if path.suffix not in (".c", ".cpp", ".h"):
                continue
            text = path.read_text(encoding="utf-8", errors="replace")
            for m in CALL.finditer(text):
                line = text.count("\n", 0, m.start()) + 1
                yield f"{path.relative_to(root).as_posix()}:{line}", m.group(1)


class FatUnmountNames(unittest.TestCase):
    def test_names_carry_the_colon(self):
        bad = [f"{where}: fatUnmount({arg})" for where, arg in calls() if BAD.search(arg)]
        self.assertEqual(bad, [], 'pass "name:" to fatUnmount')

    def test_the_check_sees_the_old_calls(self):
        for arg in ('"sd"', '"usb"', "devices[i].name", "devices[device_active].name"):
            self.assertTrue(BAD.search(arg), arg)
        for arg in ('"sd:"', "root", 'CARD_VOLUME ":"'):
            self.assertFalse(BAD.search(arg), arg)

    def test_it_finds_calls(self):
        self.assertTrue(any(w.startswith("channel/channelapp/source/appentry.c") for w, _ in calls()))


if __name__ == "__main__":
    unittest.main()
