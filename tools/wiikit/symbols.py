# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Monty Perrotti (wii-bench)
"""Function names from an ELF's symbol table, in pure Python (no devkitPro needed).

    syms = symbols("build/app.elf")          # [(addr, size, name), ...] sorted by address
    lookup(syms, 0x80003124)                 # ("main", 0x24), or None
    addr2line("build/app.elf", [0x80003124]) # {addr: "main at src/main.c:42"}; {} without the tool

Reads ELF32, big or little endian (a Wii ELF is big endian): the .symtab section, symbols of type
FUNC only. addr2line is an optional extra: it needs powerpc-eabi-addr2line from the devkitPPC
that wii_paths finds ($DEVKITPRO), and returns {} when there is none.
"""
import bisect
import pathlib
import struct
import subprocess

STT_FUNC = 2


class ElfError(Exception):
    """Not an ELF32 file with a symbol table."""


def symbols(elf):
    """[(addr, size, name)] of the FUNC symbols in ELF's .symtab, sorted by address."""
    data = pathlib.Path(elf).read_bytes()
    try:
        return _symbols(elf, data)
    except (struct.error, IndexError, ValueError, OverflowError) as e:
        raise ElfError(f"{elf}: truncated or malformed ELF ({e})")


def _symbols(elf, data):
    if data[:4] != b"\x7fELF" or len(data) < 52 or data[4] != 1:
        raise ElfError(f"{elf}: not an ELF32 file")
    e = ">" if data[5] == 2 else "<"
    shoff, = struct.unpack_from(e + "I", data, 32)
    shentsize, shnum = struct.unpack_from(e + "HH", data, 46)
    if not shoff or not shnum:
        raise ElfError(f"{elf}: no section table")
    sections = [struct.unpack_from(e + "IIIIIIIIII", data, shoff + i * shentsize)
                for i in range(shnum)]
    out = []
    for sh in sections:
        # (name, type, flags, addr, offset, size, link, info, addralign, entsize)
        if sh[1] != 2:                                  # SHT_SYMTAB
            continue
        strtab = sections[sh[6]]
        names = data[strtab[4]:strtab[4] + strtab[5]]
        for off in range(sh[4], sh[4] + sh[5] - 15, 16):
            st_name, value, size, info, _other, _shndx = struct.unpack_from(e + "IIIBBH", data, off)
            if info & 0xF != STT_FUNC or not value:
                continue
            end = names.find(b"\0", st_name)
            out.append((value, size, names[st_name:end if end >= 0 else None].decode(errors="replace")))
    if not out and not any(sh[1] == 2 for sh in sections):
        raise ElfError(f"{elf}: no symbol table (stripped?)")
    out.sort()
    return out


def lookup(syms, addr):
    """(name, offset) of the function holding ADDR, or None. A symbol with a size holds ADDR only
    inside it; a symbol with size 0 holds everything up to the next symbol."""
    i = bisect.bisect_right([s[0] for s in syms], addr) - 1
    if i < 0:
        return None
    start, size, name = syms[i]
    if size and addr >= start + size:
        return None
    return name, addr - start


def addr2line(elf, addrs):
    """{addr: "function at file:line"} from devkitPPC's addr2line, or {} when it is not found or
    fails. Optional: symbols() and lookup() need nothing."""
    try:
        import wii_paths
        exe = wii_paths.devkitpro() / "devkitPPC" / "bin" / "powerpc-eabi-addr2line"
        if not exe.is_file() and not exe.with_suffix(".exe").is_file():
            return {}
        r = subprocess.run([str(exe), "-f", "-C", "-e", str(elf)] + [f"0x{a:08x}" for a in addrs],
                           capture_output=True, text=True, timeout=60)
    except Exception:           # wii_paths missing or NotFound, no exe, timeout
        return {}
    lines = r.stdout.splitlines()
    if r.returncode or len(lines) != 2 * len(addrs):
        return {}
    return {a: f"{lines[2 * i]} at {lines[2 * i + 1]}" for i, a in enumerate(addrs)}
