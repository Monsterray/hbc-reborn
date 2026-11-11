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
        run.poke(0x80700000, "deadbeef")           # write, read back, check
        with run.paused():                         # one stop for everything inside
            r = run.regs()                         # r0..r31, pc, msr, cr, lr, ctr, xer
            run.backtrace("build/app.elf", 12)     # [(pc, name, offset)], from r1
        run.symbols("build/app.elf")               # {name: address}, no stub needed

A target without the features (Dolphin with no gdb=True, a bench Wii) reports these steps as a
SKIP. Every read stops the CPU for the moment it takes and lets it run on, unless it is inside
`with run.paused():`.
"""

from .gdbstub import write_png, yuyv_to_rgb
from .registry import Abort, StepFailed, step

PEEK_MAX = 16 << 20
HEX_INLINE = 256            # bytes recorded as hex in run.json; more also go to a .bin artifact


def _addr(v):
    return int(v, 0) if isinstance(v, str) else int(v)


def _remember(run, addr, data):
    entry = {"addr": f"{addr:08x}", "length": len(data), "hex": data[:HEX_INLINE].hex()}
    if len(data) > HEX_INLINE:
        entry["hex_truncated"] = True
        entry["file"] = run.record.keep(f"peek-{addr:08x}.bin", data)
    run.record.data.setdefault("memory", []).append(entry)
    run.record.save()


@step(needs=("peek",))
def peek(run, addr, length):
    """Read LENGTH bytes of guest memory at ADDR (an int or "0x80001800"); returns the bytes
    and records them as hex (the first 256 bytes; longer reads also go to peek-ADDR.bin)."""
    addr, length = _addr(addr), int(length)
    if not 0 < length <= PEEK_MAX:
        raise Abort(f"peek length {length}: 1 to {PEEK_MAX} bytes")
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


@step(needs=("poke",))
def poke(run, addr, data):
    """Write DATA (bytes, a list of ints, or a hex string "4e800020") to guest memory at ADDR and
    read it back to check it; returns the byte count. Recorded under `pokes` in run.json."""
    addr = _addr(addr)
    if isinstance(data, str):
        try:
            data = bytes.fromhex(data)
        except ValueError:
            raise Abort(f"poke data {data!r} is not a hex string") from None
    elif isinstance(data, (bytes, bytearray)):
        data = bytes(data)
    elif isinstance(data, list) and all(type(v) is int and 0 <= v <= 255 for v in data):
        data = bytes(data)
    else:
        raise Abort(f"poke data must be bytes, a hex string or a list of ints 0-255, "
                         f"not {type(data).__name__} {data!r:.40}")
    if not data:
        raise Abort("poke of no bytes")
    try:
        n = run.target.poke(addr, data)
    except (ValueError, TypeError) as e:
        raise Abort(f"poke: {e}") from e
    run.record.data.setdefault("pokes", []).append(
        {"addr": f"{addr:08x}", "length": n, "hex": data[:HEX_INLINE].hex()})
    run.record.save()
    return n


@step(needs=("regs",))
def regs(run):
    """The CPU registers as a dict of ints (r0..r31, pc, msr, cr, lr, ctr, xer), read at one stop;
    recorded as hex under `regs` in run.json."""
    value = run.target.regs()
    run.record.data.setdefault("regs", []).append({k: f"{v:08x}" for k, v in value.items()})
    run.record.save()
    return value


@step(needs=("regs",))
def paused(run):
    """`with run.paused():` stops the CPU once for the whole block, so several peek, regs and pc
    calls see one frozen moment (each alone stops and resumes the CPU: a stack read in several
    steps sees a moving stack). The CPU runs on at the end of the block."""
    return run.target.paused()


@step(needs=("regs",))
def backtrace(run, elf, depth=16):
    """The call stack at one stop: [(pc, name, offset)], innermost first (name and offset are
    None for an address no function of ELF holds). ELF is the .elf the DOL was made from. Walks
    the PPC EABI stack from r1; recorded under `backtrace` in run.json as "pc name+0xoff"."""
    from .symbols import ElfError
    elf = run.path(elf)
    try:
        frames = run.target.backtrace(str(elf), int(depth))
    except (ElfError, OSError) as e:
        raise Abort(f"backtrace: {e}") from e
    run.record.data["backtrace"] = [
        f"{pc:08x} {name}+0x{off:x}" if name else f"{pc:08x}" for pc, name, off in frames]
    run.record.save()
    return frames


@step()
def symbols(run, elf, sizes=False):
    """{function name: address} of the FUNC symbols in ELF (pure Python; no devkitPro needed).
    With SIZES=True: {name: (address, size)}, the size from the symbol table (0 when it has
    none). Use with peek to read a global function's code, or poke to patch it."""
    from .symbols import ElfError, symbols as read
    try:
        if sizes:
            return {name: (addr, size) for addr, size, name in read(run.path(elf))}
        return {name: addr for addr, _size, name in read(run.path(elf))}
    except (ElfError, OSError) as e:
        raise Abort(f"symbols: {e}") from e


@step(needs=("xfb",))
def xfb(run, addr, width=640, height=480, name=None):
    """Save the framebuffer at ADDR (YUYV, WIDTHxHEIGHT; the app's own XFB address) as NAME
    (default xfb-ADDR.png) in the record; returns the PNG's path. It reads RAM, so it shows a
    framebuffer the CPU drew; a GX copy is in RAM too once the app has made one."""
    addr, width, height = _addr(addr), int(width), int(height)
    if not (0 < width and 0 < height and width * height * 2 <= PEEK_MAX):
        raise Abort(f"xfb {width}x{height}: at most {PEEK_MAX} bytes (width*height*2)")
    data = run.target.peek(addr, width * height * 2)
    name = name or run.record.unique_name(f"xfb-{addr:08x}.png")
    path = run.record.dir / name
    write_png(path, width, height, yuyv_to_rgb(data, width, height))
    run.record.artifact(name, path)
    return path
