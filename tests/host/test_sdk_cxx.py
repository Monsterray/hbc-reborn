"""The SDK headers an app includes (sdk/hbc_netlog and sdk/hbc_agent, with and
without their LAYOUT_ONLY, sdk/netjoin, sdk/mboard, sdk/mii (miidraw.h with MII_NO_OGC: the
stubs have no GX), sdk/slotled, sdk/usbguard, sdk/wiifmt, sdk/wiispk, and the
keyboard's sdk/kbd, sdk/lytgx and sdk/kbdui with kbdui_app.h) compile
as C++ with warnings as errors, against the host tests' stub libogc headers: a C-only construct (hbc_netlog 2.0.1's _Static_assert) broke every C++ app.
The C++ partner of the C compiler the host tests use (clang++ for clang,
g++ for gcc), or $CXX; skipped without one."""

import concurrent.futures
import pathlib
import sys
import unittest

root = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(root / "tests" / "lib"))
import testenv  # noqa: E402,F401  tools/ and every test layer on sys.path
import hostcc  # noqa: E402

SOURCES = {
    "layout_only": '#define HBC_NETLOG_LAYOUT_ONLY\n#include "hbc_netlog.h"\n',
    "all": "".join(f'#include "{h}"\n' for h in ("hbc_netlog.h", "netjoin.h", "mboard.h", "slotled.h", "usbguard.h",
                                                  "wiispk.h")),
    "hbc_agent": '#include "hbc_agent.h"\n',
    "hbc_agent_layout_only": '#define HBC_AGENT_LAYOUT_ONLY\n#include "hbc_agent.h"\n',
    "wiifmt": '#include "wiifmt.h"\n',
    "mii": '#include "mii.h"\n',
    "miidraw_no_ogc": '#define _CRT_SECURE_NO_WARNINGS\n#define MII_NO_OGC\n#include "miidraw.h"\n',  # fopen on Windows
    "keyboard": "".join(f'#include "{h}"\n' for h in ("kbd.h", "lytgx.h", "kbdui.h", "kbdui_app.h")),
}


@hostcc.requires_cxx
class SdkCxxTest(unittest.TestCase):
    def test_headers_compile_as_cxx(self):
        src = hostcc.sources("sdk_cxx", {name + ".cpp": text for name, text in SOURCES.items()})
        includes = [f"-I{root / d}" for d in ("sdk/hbc_agent", "sdk/hbc_netlog", "sdk/kbd", "sdk/kbdui",
                                              "sdk/lytgx", "sdk/mboard", "sdk/mii", "sdk/netjoin",
                                              "sdk/slotled", "sdk/usbguard", "sdk/wiifmt", "sdk/wiispk",
                                              "tests/host/netlog_host/include",
                                              "tests/host/usbguard_host/include", "tests/host/ogc_common")]
        with concurrent.futures.ThreadPoolExecutor(len(SOURCES)) as pool:
            builds = {name: pool.submit(hostcc.build, f"sdk_cxx_{name}",
                                        ["-Wall", "-Wextra", "-Werror", *includes, src / (name + ".cpp")],
                                        kind="syntax", cxx=True)
                      for name in SOURCES}
        for name, build in builds.items():
            with self.subTest(name=name):
                build.result()  # a failed build raises with the compiler's messages


if __name__ == "__main__":
    unittest.main()
