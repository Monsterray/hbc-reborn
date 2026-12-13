"""tests/lib/testenv.py's test data: every name a test passes to testenv.data()
or testenv.needs() is in TEST_DATA and in the docstring's table, so
`python tests/lib/testenv.py` lists it and a workstation knows to set it, and
no test reads one from the environment behind testenv's back."""

import pathlib
import re
import sys
import unittest

root = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(root / "tests" / "lib"))
import testenv  # noqa: E402


class TestEnvData(unittest.TestCase):
    def sources(self):
        for layer in ("host", "dolphin", "wii", "lib"):
            for path in sorted((root / "tests" / layer).glob("*.py")):
                yield path, path.read_text(encoding="utf-8")

    def test_every_name_used_is_registered(self):
        table = set(re.findall(r"^\| ([A-Z][A-Z0-9_]+) ", testenv.__doc__, re.M))
        self.assertEqual(table, set(testenv.TEST_DATA), "the docstring's table and TEST_DATA")
        used = {}
        for path, text in self.sources():
            for call in re.finditer(r"testenv\.(?:data|needs)\(([^)]*)\)", text):
                for name in re.findall(r'"([A-Z][A-Z0-9_]+)"', call.group(1)):
                    used.setdefault(name, path.name)
        missing = {n: f for n, f in used.items() if n not in testenv.TEST_DATA}
        self.assertFalse(missing, "names used but not in testenv.TEST_DATA")

    def test_no_test_data_from_the_environment(self):
        # The Mii tests once read MII_REAL_* with os.environ, so they skipped
        # on a workstation that named them in ~/.wii-tools.env. DEVKITPRO is
        # the toolchain's own variable too, read directly by the build helpers.
        for path, text in self.sources():
            if path.name == "testenv.py":
                continue
            for name in set(testenv.TEST_DATA) - {"DEVKITPRO"}:
                m = re.search(rf"environ(?:\.get)?[(\[]\s*['\"]{name}['\"]", text)
                self.assertIsNone(m, f"{path.name} reads {name} from the environment: use testenv.data")


if __name__ == "__main__":
    unittest.main()
