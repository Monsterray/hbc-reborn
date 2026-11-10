# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Monty Perrotti (wii-bench)
"""Steps of the Dolphin target's `gdb` option: guest memory, the PC and the framebuffer.

Moved into the kit from bootmii-reborn/tools/dolphin/dolphin_rsp.py and dolphin_menu.py (same
author); the protocol client is wiikit.gdbstub. Imported by wiikit.dolphin, so the steps exist
wherever the target does.

    @scenario(targets=("dolphin",), dolphin={"gdb": True})
    def draws_the_menu(run):
        run.boot("build/app.dol")
        run.expect("menu ready")
        run.pc()                                   # where the CPU is now
        run.peek(0x80001800, 16)                   # bytes, recorded as hex in run.json
        run.xfb(0x80c00000, name="menu.png")       # a CPU-drawn framebuffer, as a PNG

A target without the features (Dolphin with no gdb=True, a bench Wii) reports these steps as a
SKIP. Every read stops the CPU for the moment it takes and lets it run on.
"""
from .gdbstub import write_png, yuyv_to_rgb
from .registry import StepFailed, step

PEEK_MAX = 16 << 20
HEX_INLINE = 256            # bytes recorded as hex in run.json; more also go to a .bin artifact


def _addr(v):
    return int(v, 0) if isinstance(v, str) else int(v)


def _remember(run, addr, data):
    entry = {"addr": f"{addr:08x}", "length": len(data), "hex": data[:HEX_INLINE].hex()}
    if len(data) > HEX_INLINE:
        entry["hex_truncated"] = True
        name = f"peek-{addr:08x}.bin"
        (run.record.dir / name).write_bytes(data)
        run.record.artifact(name, run.record.dir / name)
    run.record.data.setdefault("memory", []).append(entry)
    run.record.save()


@step(needs=("peek",))
def peek(run, addr, length):
    """Read LENGTH bytes of guest memory at ADDR (an int or "0x80001800"); returns the bytes
    and records them as hex (the first 256 bytes; longer reads also go to peek-ADDR.bin)."""
    addr, length = _addr(addr), int(length)
    if not 0 < length <= PEEK_MAX:
        raise StepFailed(f"peek length {length}: 1 to {PEEK_MAX} bytes")
    data = run.target.peek(addr, length)
    _remember(run, addr, data)
    return data


@step(needs=("peek",))
def pc(run):
    """The PowerPC program counter now (an int); recorded as `pc` in run.json."""
    value = run.target.pc()
    run.record.data.setdefault("pc", []).append(f"{value:08x}")
    run.record.save()
    return value


@step(needs=("xfb",))
def xfb(run, addr, width=640, height=480, name=None):
    """Save the framebuffer at ADDR (YUYV, WIDTHxHEIGHT; the app's own XFB address) as NAME
    (default xfb-ADDR.png) in the record; returns the PNG's path. It reads RAM, so it shows a
    framebuffer the CPU drew; a GX copy is in RAM too once the app has made one."""
    addr, width, height = _addr(addr), int(width), int(height)
    data = run.target.peek(addr, width * height * 2)
    name = name or f"xfb-{addr:08x}.png"
    path = run.record.dir / name
    write_png(path, width, height, yuyv_to_rgb(data, width, height))
    run.record.artifact(name, path)
    return path
