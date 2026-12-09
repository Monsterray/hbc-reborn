#!/usr/bin/env python3
"""Where the built channel keeps what the hardware reads (needs the ELF from
`make -C channel` and devkitPPC's nm; skipped without them).

The GX FIFO must be in MEM1. Taken from the heap it went to MEM2 once HBC's
.bss grew (1.10.21), and fed from MEM2 the GPU stalled at random on a real
Wii, never in Dolphin (docs/history/1.10.md, 1.10.26).

The small-data base (r13, _SDA_BASE_) must be the start of .sdata. libogc's
ps_guMtxConcat loads its (0, 1) pair with a psq_l, whose displacement is 12
bits; with ld's default base (.sdata + 32 KiB) the -32768 offset of the
first .sdata object was truncated into the W bit and offset 0, and every
matrix concatenation added whatever lay at r13 (1.12.2: the Mii drawn as a
sliver while a particle coordinate sat there). The object it loads, Unit01,
must also stay within 2047 bytes of the base."""

import os
import pathlib
import shutil
import subprocess
import unittest

root = pathlib.Path(__file__).resolve().parents[2]
ELF = root / "channel/channelapp/channelapp_nopax.elf"
FIFO_SIZE = 256 * 1024
MEM1 = (0x80000000, 0x81800000)


def find_nm():
    for base in (os.environ.get("DEVKITPPC"), "/opt/devkitpro/devkitPPC", "C:/devkitPro/devkitPPC"):
        if base:
            nm = pathlib.Path(base) / "bin" / ("powerpc-eabi-nm.exe" if os.name == "nt" else "powerpc-eabi-nm")
            if nm.exists():
                return str(nm)
    return shutil.which("powerpc-eabi-nm")


NM = find_nm()
OBJDUMP = NM and NM.replace("powerpc-eabi-nm", "powerpc-eabi-objdump")


@unittest.skipUnless(ELF.exists() and NM, "build the channel (make -C channel) with devkitPPC first")
class MemoryLayoutTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        """The ELF's symbols (nm -S), section headers and disassembly, each read once."""
        def run(*args):
            return subprocess.run([*args, str(ELF)], capture_output=True, text=True, check=True).stdout

        cls.sym = {}   # name: (address, size or None, kind)
        for line in run(NM, "-S").splitlines():
            p = line.split()
            if len(p) == 4:
                cls.sym[p[3]] = (int(p[0], 16), int(p[1], 16), p[2])
            elif len(p) == 3:
                cls.sym[p[2]] = (int(p[0], 16), None, p[1])
        cls.headers = run(OBJDUMP, "-h")
        cls.dis = run(OBJDUMP, "-d")

    def addr(self, name):
        self.assertIn(name, self.sym)
        return self.sym[name][0]

    def test_gx_fifo_is_static_in_mem1(self):
        sym = self.sym.get("gp_fifo")
        self.assertIsNotNone(sym, "gp_fifo is no longer a static array (a heap FIFO can land in MEM2)")
        addr, size, kind = sym
        self.assertIn(kind.lower(), ("b", "d"), f"gp_fifo is {kind}, not data")
        self.assertEqual(size, FIFO_SIZE)
        self.assertEqual(addr % 32, 0, f"gp_fifo at {addr:#x} is not 32-byte aligned")
        self.assertTrue(MEM1[0] <= addr and addr + size <= MEM1[1], f"gp_fifo at {addr:#x} is not in MEM1")

    def test_crash_screen_misses_hbc(self):
        # libogc's own crash screen clears an XFB at 0x81700000; past that it
        # wipes HBC's stacks and shows nothing, so HBC must draw its own.
        if self.addr("_end") > 0x81700000:
            self.assertIn("hbc_exception_screen", self.sym, "HBC ends past 0x81700000 without its own crash screen")

    def test_crash_screen_hook_is_set_first(self):
        # A fault before the video is up (devnet, zmem, audio) went to
        # libogc's screen and its XFB over HBC's stacks (1.14 audit), so
        # main installs HBC's screen before calling anything but __eabi.
        main = self.dis.split(" <main>:\n", 1)[1].split("\n\n", 1)[0]
        calls = [line.split("<")[-1].rstrip(">") for line in main.splitlines() if "\tbl " in line]
        calls = [c for c in calls if c != "__eabi"]
        self.assertTrue(calls, "no calls in main?")
        self.assertEqual(calls[0], "panic_install_exception_screen")

    def test_arena_starts_right_after_bss(self):
        # newrvl.ld used to reserve 0x24000 bytes (0x20000 + 0x4000) after .bss
        # for __stack_addr and __intrstack, which libogc 3 does not use (its
        # stacks are static, in tuxedo). That is heap HBC can have.
        self.assertNotIn("__stack_addr", self.sym)
        self.assertNotIn("__intrstack_addr", self.sym)
        self.assertEqual(self.addr("__Arena1Lo"), (self.addr("_end") + 31) & -32,
                         "__Arena1Lo is not the 32-byte aligned end of .bss")

    def test_early_panic_handler_is_hbcs(self):
        # libogc's weak __SYS_InstallPanicHandler installs its own screen; a
        # crash before main() (static constructors, crt0) must reach HBC's.
        self.assertEqual(self.sym.get("__SYS_InstallPanicHandler", (0, 0, None))[2], "T",
                         "HBC's strong __SYS_InstallPanicHandler is missing")

    def test_small_data_base_is_the_section_start(self):
        base = self.addr("_SDA_BASE_")
        sdata = [int(line.split()[3], 16) for line in self.headers.splitlines()
                 if len(line.split()) > 3 and line.split()[1] == ".sdata"]
        self.assertEqual(len(sdata), 1, "no .sdata section")
        self.assertEqual(base, sdata[0], "newrvl.ld: _SDA_BASE_ is not .sdata's start")
        # ps_guMtxConcat's psq_l of Unit01 through r13 must hold Unit01's real
        # offset: one past 2047 spills into the W bit (one float, not the pair)
        # or the I field (another GQR's scaling), and ld says nothing.
        unit = self.addr("Unit01") - base
        self.assertTrue(0 <= unit < 2048, f"Unit01 is {unit} bytes past _SDA_BASE_, out of psq_l's reach")
        loads = [line.strip() for line in self.dis.splitlines() if "psq_" in line and "(r13)" in line]
        self.assertTrue(loads, "no psq_l through r13: ps_guMtxConcat not linked?")
        for line in loads:
            offset, w, i = line.split()[-1].replace("(r13)", "").split(",")[1:4]
            self.assertEqual((int(offset), int(w), int(i)), (unit, 0, 0), f"psq through r13 off: {line}")


if __name__ == "__main__":
    unittest.main()
