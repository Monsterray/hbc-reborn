"""tests/lib/hostcc.py, the host C build helper the other tests use: the same
inputs give the same program without a new build; a change to any file the
compiler read (a header, a .c file another one includes, a header added
ahead of the one in use) gives a new build; a failed build says why; and a
program built with asan=True has a read past a buffer reported (skipped,
with the probe's reason, where AddressSanitizer cannot run)."""
import os
import pathlib
import shutil
import sys
import tempfile
import unittest
from unittest import mock

root = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(root / "tests" / "lib"))
import hostcc  # noqa: E402

MAIN = '#include <stdio.h>\n#include "a.h"\n#include "../lib/part.c"\nint main(void) { printf("%d %d\\n", A, part()); return 0; }\n'
OVERFLOW = ("#include <stdlib.h>\nint main(int argc, char **argv) { volatile char *p = malloc(8);\n"
            "  int r = argc > 1 ? p[8 + argc] : 0; free((void *)p); (void)argv; return r & 0; }\n")
OVERFLOW_CXX = ("int main(int argc, char **) { volatile char *p = new char[8]();\n"
                "  int r = argc > 1 ? p[8 + argc] : 0; delete[] p; return r & 0; }\n")


@hostcc.requires_cc
@unittest.skipIf(hostcc.NO_CACHE, "HBC_TEST_NO_CACHE=1: nothing is kept to look up")
class HostccTest(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory(ignore_cleanup_errors=True)   # Windows: programs just run
        self.addCleanup(tmp.cleanup)
        self.dir = pathlib.Path(tmp.name)
        for p in (mock.patch.dict(os.environ, {"HBC_TEST_BUILD_DIR": str(self.dir / "cache")}),
                  mock.patch.dict(hostcc._built, clear=True)):
            p.start()
            self.addCleanup(p.stop)
        self.write("src/main.c", MAIN)
        self.write("src/a.h", "#define A 1\n")
        self.write("lib/part.c", "static int part(void) { return 10; }\n")
        self.write("inc/.keep", "")

    def write(self, rel, text):
        path = self.dir / rel
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_bytes(text.encode())

    def build(self):
        hostcc._built.clear()   # as a new process would: look it up again
        return hostcc.build("hostcc_check", ["-Wall", "-I", self.dir / "inc", "-I", self.dir / "src",
                                             self.dir / "src/main.c"])

    def output(self, exe):
        return hostcc.run(self, [exe], text=True).stdout.split()

    def test_same_inputs_same_program(self):
        exe = self.build()
        files = sorted(p.name for p in exe.parent.iterdir())
        self.assertEqual(self.build(), exe)
        self.assertEqual(sorted(p.name for p in exe.parent.iterdir()), files, "built again")
        self.assertEqual(self.output(exe), ["1", "10"])

    def test_header_change(self):
        first = self.build()
        self.write("src/a.h", "#define A 2\n")
        self.assertNotEqual(self.build(), first)
        self.assertEqual(self.output(self.build()), ["2", "10"])

    def test_included_c_file_change(self):
        first = self.build()
        self.write("lib/part.c", "static int part(void) { return 20; }\n")
        self.assertNotEqual(self.build(), first)
        self.assertEqual(self.output(self.build()), ["1", "20"])

    def test_header_added_ahead(self):
        # With no a.h beside main.c, #include "a.h" tries -I inc, then -I
        # other. An a.h added to inc wins, though no file read last time changed.
        self.write("other/a.h", "#define A 3\n")
        (self.dir / "src/a.h").unlink()
        args = ["-I", self.dir / "inc", "-I", self.dir / "other", self.dir / "src/main.c"]
        hostcc._built.clear()
        first = hostcc.build("hostcc_check", args)
        self.assertEqual(self.output(first), ["3", "10"])
        self.write("inc/a.h", "#define A 4\n")
        hostcc._built.clear()
        second = hostcc.build("hostcc_check", args)
        self.assertNotEqual(second, first)
        self.assertEqual(self.output(second), ["4", "10"])

    def test_failed_build_says_why(self):
        self.write("src/a.h", "#define A nope\n")
        with self.assertRaisesRegex(hostcc.BuildError, "nope"):
            self.build()

    def test_asan_reports_an_overflow(self):
        """In C, and in C++ (its probe a C++ program): the C++ partner of a C
        compiler with ASan (same folder) must have it too."""
        if hostcc.NO_ASAN:
            self.skipTest("HBC_TEST_NO_ASAN=1")
        cc_dir = pathlib.Path(shutil.which(hostcc.CC) or hostcc.CC).resolve().parent
        for cxx, name, text in ((False, "overflow.c", OVERFLOW), (True, "overflow.cpp", OVERFLOW_CXX)):
            with self.subTest("C++" if cxx else "C"):
                if cxx and not hostcc.CXX:
                    self.skipTest("no host C++ compiler")
                if not hostcc.asan_available(cxx):
                    why = hostcc._compiler(hostcc.CXX if cxx else hostcc.CC, "c++" if cxx else "c")["asan_reason"]
                    partner = cxx and hostcc.asan_available() and \
                        pathlib.Path(shutil.which(hostcc.CXX) or hostcc.CXX).resolve().parent == cc_dir
                    if partner:
                        self.fail(f"the C compiler has AddressSanitizer, its C++ partner not: {why}")
                    self.skipTest(f"no AddressSanitizer: {why}")
                src = hostcc.sources("hostcc_overflow", {name: text})
                exe = hostcc.build("hostcc_overflow", ["-g", "-O0", src / name], asan=True, cxx=cxx)
                hostcc.run(self, [exe])
                with self.assertRaisesRegex(AssertionError, "AddressSanitizer"):
                    hostcc.run(self, [exe, "x"])


if __name__ == "__main__":
    unittest.main()
