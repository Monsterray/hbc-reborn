"""An app can link sdk/hbc_agent: every object of libhbcagent.a (the SRC line of
its Makefile, HBC's own files among them) links whole with an empty main and only
the libraries the README names, so one that calls into HBC fails here instead of
in every app (#74). With libogc 3, and with libogc2 where devkitPPC r41-2 is
installed. Skipped without devkitPPC (it runs in CI's devkitPPC job)."""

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

AGENT = root / "sdk/hbc_agent"
HBC_SRC = root / "channel/channelapp/source"
MACHINE = ["-mrvl", "-mcpu=750", "-meabi", "-mhard-float"]
GCC = hbc.devkit_tool("powerpc-eabi-gcc")


def sources():
    line = re.search(r"(?m)^SRC = (.*)$", (AGENT / "Makefile").read_text()).group(1)
    return [AGENT / s.replace("$(HBC_SRC)", HBC_SRC.as_posix()) for s in line.split()]


def devkitpro():
    """The folder with libogc: $DEVKITPRO, or the one GCC is installed in."""
    for base in (os.environ.get("DEVKITPRO"), GCC and pathlib.Path(GCC).resolve().parents[2]):
        if base and (pathlib.Path(base) / "libogc/lib/wii/libogc.a").exists():
            return pathlib.Path(base)
    return None


@unittest.skipUnless(GCC and devkitpro(), "no devkitPPC with libogc")
class AgentLinkTest(unittest.TestCase):
    def link(self, gcc, ogc):
        ogc, portlibs = devkitpro() / ogc, devkitpro() / "portlibs/ppc"
        with tempfile.TemporaryDirectory() as tmp:
            env = dict(os.environ, TMP=tmp, TEMP=tmp, TMPDIR=tmp)
            main = pathlib.Path(tmp, "main.c")
            main.write_text("int main(void) { return 0; }\n")

            def compile_one(src):
                obj = pathlib.Path(tmp, src.stem + ".o")
                r = subprocess.run(
                    [gcc, "-DGEKKO", *MACHINE, "-O2", "-DDEVSTREAM_SLOTS=2", "-DDEVSTREAM_WORKER_STACK=16384",
                     f"-I{HBC_SRC}", f"-I{root / 'sdk'}", f"-I{ogc / 'include'}", f"-I{portlibs / 'include'}",
                     "-c", str(src), "-o", str(obj)], capture_output=True, text=True, env=env)
                self.assertEqual(r.returncode, 0, r.stderr)
                return str(obj)

            with concurrent.futures.ThreadPoolExecutor(8) as pool:
                objs = list(pool.map(compile_one, [main, *sources()]))
            # Nothing calls the agent here: with sections dropped, nothing would be missing.
            r = subprocess.run(
                [gcc, *MACHINE, *objs, "-Wl,--no-gc-sections",
                 "-Wl,--wrap=malloc,--wrap=calloc,--wrap=realloc,--wrap=memalign",
                 f"-L{ogc / 'lib/wii'}", f"-L{portlibs / 'lib'}",
                 "-lwiiuse", "-lbte", "-lfat", "-lz", "-logc", "-lm", "-o", str(pathlib.Path(tmp, "app.elf"))],
                capture_output=True, text=True, env=env)
            missing = sorted(set(re.findall(r"undefined reference to [`']([^']+)'", r.stderr)))
            self.assertFalse(missing, "libhbcagent.a needs what no app has")
            self.assertEqual(r.returncode, 0, r.stderr)

    def test_libogc(self):
        self.link(GCC, "libogc")

    def test_libogc2(self):
        r41 = os.environ.get("DEVKITPPC_R41") or devkitpro() / "devkitPPC-r41-2"
        gcc = pathlib.Path(r41, "bin", pathlib.Path(GCC).name)
        if not gcc.exists() or not (devkitpro() / "libogc2/lib/wii/libogc.a").exists():
            self.skipTest("no devkitPPC r41-2 with libogc2")
        self.link(str(gcc), "libogc2")


if __name__ == "__main__":
    unittest.main()
