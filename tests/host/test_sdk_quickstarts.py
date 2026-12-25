"""The SDK READMEs' quick starts compile as written: each "## Quick start"
C block of every SDK in CHECKED (all twelve under sdk/), put together in
order (a block of bare statements goes inside a function of its own),
through devkitPPC's gcc -fsyntax-only against libogc's headers, with -Wall
-Werror (unused names allowed). Skipped without devkitPPC (it runs in CI's
devkitPPC job)."""

import concurrent.futures
import os
import pathlib
import re
import subprocess
import sys
import tempfile
import unittest

root = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(root / "tests" / "lib"))
import testenv  # noqa: E402,F401  tools/ and every test layer on sys.path
import hbc  # noqa: E402

CHECKED = ("hbc_agent", "hbc_netlog", "kbd", "kbdui", "lytgx", "mboard", "mii", "netjoin", "slotled",
           "usbguard", "wiifmt", "wiispk")
GCC = hbc.devkit_tool("powerpc-eabi-gcc")
# A definition at the left margin: a type and a name, then "(" ... ")" and "{"
# on the same line or the next.
FUNCTION = re.compile(r"(?m)^[A-Za-z_][\w \t*]*\b\w+\([^;{}]*\)\s*\{")


def blocks(readme):
    """The C blocks of the README's "## Quick start" section, in order."""
    section = re.search(r"(?ms)^## Quick start\n(.*?)(?=^## )", readme.read_text()).group(1)
    return re.findall(r"(?ms)^```c\n(.*?)^```", section)


def translation_unit(readme):
    """The quick start's blocks as one C file: #include lines first, blocks with
    a function definition as they are, other blocks inside a function each."""
    includes, body = [], []
    for i, block in enumerate(blocks(readme)):
        lines = block.splitlines()
        includes += [line for line in lines if line.startswith("#include")]
        rest = "\n".join(line for line in lines if not line.startswith("#include"))
        if FUNCTION.search(rest):
            body.append(rest)
        elif rest.strip():
            body.append(f"void quick_start_{i}(void)\n{{\n{rest}\n}}")
    return "\n".join(includes) + "\n\n" + "\n\n".join(body) + "\n"


def libogc_include():
    for base in (os.environ.get("DEVKITPRO"), str(pathlib.Path(GCC).resolve().parents[2])):
        if base and (pathlib.Path(base) / "libogc/include/gccore.h").exists():
            return pathlib.Path(base) / "libogc/include"
    return None


class QuickStartTextTest(unittest.TestCase):
    def test_every_sdk_checked(self):
        self.assertEqual(sorted(CHECKED), sorted(p.parent.name for p in (root / "sdk").glob("*/README.md")),
                         "CHECKED names every sdk/ folder (sdk/README.md, Adding an SDK)")

    def test_each_checked_sdk_has_a_quick_start(self):
        for sdk in CHECKED:
            with self.subTest(sdk=sdk):
                self.assertTrue(blocks(root / "sdk" / sdk / "README.md"))

    def test_statements_are_wrapped(self):
        with tempfile.TemporaryDirectory() as tmp:
            readme = pathlib.Path(tmp, "README.md")
            readme.write_text("## Quick start\n\n```c\n#include <a.h>\nint x = f();\n```\n\n"
                              "```c\nint g(void)\n{\n    return 0;\n}\n```\n\n## Next\n")
            self.assertEqual(translation_unit(readme),
                             "#include <a.h>\n\nvoid quick_start_0(void)\n{\nint x = f();\n}\n\n"
                             "int g(void)\n{\n    return 0;\n}\n")


@unittest.skipUnless(GCC and libogc_include(), "no devkitPPC with libogc")
class QuickStartCompileTest(unittest.TestCase):
    def test_quick_starts_compile(self):
        include = libogc_include()
        with tempfile.TemporaryDirectory() as tmp:
            def check(sdk):
                src = pathlib.Path(tmp, sdk + "_quick_start.c")
                src.write_text(translation_unit(root / "sdk" / sdk / "README.md"))
                return subprocess.run(
                    [GCC, "-fsyntax-only", "-DGEKKO", "-mrvl", "-mcpu=750", "-meabi", "-mhard-float",
                     "-Wall", "-Wno-unused", "-Werror",
                     *(f"-I{root / 'sdk' / d}" for d in CHECKED), f"-I{include}", str(src)],
                    capture_output=True, text=True, env=dict(os.environ, TMP=tmp, TEMP=tmp, TMPDIR=tmp))

            with concurrent.futures.ThreadPoolExecutor(len(CHECKED)) as pool:
                runs = list(pool.map(check, CHECKED))
        for sdk, r in zip(CHECKED, runs):
            with self.subTest(sdk=sdk):
                self.assertEqual(r.returncode, 0, f"{sdk}'s quick start:\n{r.stderr}")


if __name__ == "__main__":
    unittest.main()
