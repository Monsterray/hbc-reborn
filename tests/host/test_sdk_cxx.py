"""The SDK headers an app includes (sdk/hbc_netlog and sdk/hbc_agent, with and
without their LAYOUT_ONLY, sdk/mboard, sdk/mii (miidraw.h with MII_NO_OGC: the
stubs have no GX), sdk/slotled, sdk/usbguard, sdk/wiifmt, sdk/wiispk) compile
as C++ with warnings as errors, against the host tests' stub libogc headers: a C-only construct (hbc_netlog 2.0.1's _Static_assert) broke every C++ app.
The C++ partner of the C compiler the host tests use (clang++ for clang,
g++ for gcc), or $CXX; skipped without one."""

import os
import pathlib
import shutil
import subprocess
import sys
import tempfile
import unittest

root = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(root / "tests" / "lib"))
import testenv  # noqa: E402,F401  tools/ and every test layer on sys.path
import test_cdblog  # noqa: E402


def find_cxx():
    if os.environ.get("CXX"):
        return os.environ["CXX"]
    cc = pathlib.Path(test_cdblog.CC or "")
    for c, cxx in (("clang", "clang++"), ("gcc", "g++")):
        if c in cc.name:
            partner = shutil.which(str(cc.with_name(cc.name.replace(c, cxx))))
            if partner:
                return partner
    return shutil.which("clang++") or shutil.which("g++")


CXX = find_cxx()
SOURCES = {
    "layout_only": '#define HBC_NETLOG_LAYOUT_ONLY\n#include "hbc_netlog.h"\n',
    "all": "".join(f'#include "{h}"\n' for h in ("hbc_netlog.h", "mboard.h", "slotled.h", "usbguard.h",
                                                  "wiispk.h")),
    "hbc_agent": '#include "hbc_agent.h"\n',
    "hbc_agent_layout_only": '#define HBC_AGENT_LAYOUT_ONLY\n#include "hbc_agent.h"\n',
    "wiifmt": '#include "wiifmt.h"\n',
    "mii": '#include "mii.h"\n',
    "miidraw_no_ogc": '#define _CRT_SECURE_NO_WARNINGS\n#define MII_NO_OGC\n#include "miidraw.h"\n',  # fopen on Windows
}


@unittest.skipUnless(CXX, "no C++ compiler")
class SdkCxxTest(unittest.TestCase):
    def test_headers_compile_as_cxx(self):
        with tempfile.TemporaryDirectory() as tmp:
            for name, text in SOURCES.items():
                with self.subTest(name=name):
                    src = pathlib.Path(tmp, name + ".cpp")
                    src.write_text(text)
                    r = subprocess.run(
                        [CXX, "-fsyntax-only", "-Wall", "-Wextra", "-Werror",
                         *(f"-I{root / d}" for d in ("sdk/hbc_agent", "sdk/hbc_netlog", "sdk/mboard", "sdk/mii", "sdk/slotled",
                                                     "sdk/usbguard", "sdk/wiifmt", "sdk/wiispk",
                                                     "tests/host/netlog_host/include",
                                                     "tests/host/usbguard_host/include")),
                         str(src)],
                        capture_output=True, text=True, env=dict(os.environ, TMP=tmp, TEMP=tmp, TMPDIR=tmp))
                    self.assertEqual(r.returncode, 0, f"{CXX} {name}:\n{r.stderr}")


if __name__ == "__main__":
    unittest.main()
