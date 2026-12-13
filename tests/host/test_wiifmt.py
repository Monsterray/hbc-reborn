"""The format library (sdk/wiifmt) on files built here, and on damaged ones;
its version and link line agree across wiifmt.h, the READMEs and examples/minimal.

Every reader gets a small file made by this test (no Nintendo files in the
repository): the compressions with encoders written here, U8 archives, TPLs
in every GX format, a font with all three character-map kinds, a layout with
nested panes, an animation, and BRRES files with a TEX0 and an MDL0. Each is
then cut short and has bytes flipped at random: the readers must return an
error or a result, never read outside the buffer (built with AddressSanitizer
where the compiler has it).

Set WIIFMT_SHARED1 (the environment or ~/.wii-tools.env, tests/lib/testenv.py)
to a dump of a Wii's /shared1 to also read its archives,
fonts, layouts and the globe (the reference check against our Python readers
lives with those files, outside the repository), or WIIFMT_FONT to the Wii's
wbf1.brfna alone to check its glyph cells: each starts one texel into its
block, with a blank ring around it."""

import os
import pathlib
import random
import re
import struct
import sys
import tempfile
import unittest

root = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(root / "tests" / "lib"))
import testenv  # noqa: E402,F401
import hostcc  # noqa: E402

SDK = root / "sdk" / "wiifmt"
E_FORMAT, E_SHORT, E_SPACE, E_NOTFOUND = -1, -2, -3, -4

# ---- encoders (simple, greedy; enough to exercise every code path) ----


def matches(data, i, window, max_len):
    best = (0, 0)
    for back in range(1, min(window, i) + 1):
        n = 0
        while n < max_len and i + n < len(data) and data[i + n] == data[i + n - back]:
            n += 1
        if n > best[0]:
            best = (n, back)
    return best


def lz10(data):
    out, i = bytearray([0x10]) + len(data).to_bytes(3, "little"), 0
    while i < len(data):
        flags, chunk = 0, bytearray()
        for k in range(8):
            if i >= len(data):
                break
            n, back = matches(data, i, 0x1000, 18)
            if n >= 3:
                flags |= 0x80 >> k
                chunk += bytes([(n - 3) << 4 | (back - 1) >> 8, (back - 1) & 0xFF])
                i += n
            else:
                chunk.append(data[i])
                i += 1
        out += bytes([flags]) + chunk
    return bytes(out)


def lz11(data):
    out, i = bytearray([0x11]) + len(data).to_bytes(3, "little"), 0
    while i < len(data):
        flags, chunk = 0, bytearray()
        for k in range(8):
            if i >= len(data):
                break
            n, back = matches(data, i, 0x1000, 0x10110)
            b = back - 1
            if n >= 3:
                flags |= 0x80 >> k
                if n <= 0x10:
                    chunk += bytes([(n - 1) << 4 | b >> 8, b & 0xFF])
                elif n <= 0x110:
                    m = n - 0x11
                    chunk += bytes([m >> 4, (m & 0xF) << 4 | b >> 8, b & 0xFF])
                else:
                    m = n - 0x111
                    chunk += bytes([0x10 | m >> 12, (m >> 4) & 0xFF, (m & 0xF) << 4 | b >> 8, b & 0xFF])
                i += n
            else:
                chunk.append(data[i])
                i += 1
        out += bytes([flags]) + chunk
    return bytes(out)


def yaz0(data):
    out, i = bytearray(b"Yaz0" + struct.pack(">I", len(data)) + bytes(8)), 0
    while i < len(data):
        code, chunk = 0, bytearray()
        for k in range(8):
            if i >= len(data):
                break
            n, back = matches(data, i, 0x1000, 0x111)
            b = back - 1
            if n >= 3:
                if n <= 0x11:
                    chunk += bytes([(n - 2) << 4 | b >> 8, b & 0xFF])
                else:
                    chunk += bytes([b >> 8, b & 0xFF, n - 0x12])
                i += n
            else:
                code |= 0x80 >> k
                chunk.append(data[i])
                i += 1
        out += bytes([code]) + chunk
    return bytes(out)


def huff8(data):
    """Huffman 0x28 with a comb-shaped tree: the most frequent byte is "0", the
    next "10", then "110", and so on; the last two share the deepest node.

    The table: byte 0 is (its length / 2) - 1, the root is byte 1. A node byte
    holds the distance to its children (in pairs, from the pair after its own)
    and flags 0x80 / 0x40 (the left / right child is a symbol). In a comb each
    node's children are the very next pair, so every distance is 0, and the
    right child of each pair is the next node."""
    syms = [c for c, _ in sorted(((c, data.count(c)) for c in set(data)), key=lambda x: -x[1])]
    if len(syms) == 1:
        syms.append((syms[0] + 1) & 0xFF)
    table = bytearray([0])
    for i in range(len(syms) - 1):          # node i sits at byte 2i+1; its children at 2i+2, 2i+3
        last = i == len(syms) - 2
        table.append(0x80 | (0x40 if last else 0))
        if not last:
            table.append(syms[i])           # left: a symbol; right: the next node (appended next)
    table += bytes([syms[-2], syms[-1]])
    if len(table) % 4:
        table += bytes(4 - len(table) % 4)
    table[0] = len(table) // 2 - 1
    code = {s: [1] * i + [0] for i, s in enumerate(syms[:-1])}
    code[syms[-1]] = [1] * (len(syms) - 1)
    bits = []
    for c in data:
        bits += code[c]
    while len(bits) % 32:
        bits.append(0)
    words = b"".join(struct.pack("<I", int("".join(map(str, bits[i:i + 32])), 2)) for i in range(0, len(bits), 32))
    return bytes([0x28]) + len(data).to_bytes(3, "little") + bytes(table) + words


class Bits:
    def __init__(self):
        self.bits = []

    def put(self, v, n):
        self.bits += [(v >> (n - 1 - k)) & 1 for k in range(n)]

    def bytes(self):
        b = self.bits + [0] * (-len(self.bits) % 32)
        return b"".join(struct.pack(">I", int("".join(map(str, b[i:i + 32])), 2)) for i in range(0, len(b), 32))


def ash0(data):
    """ASH0 with a balanced 9-bit symbol tree over 512 leaves (8 bits of choice
    give 256 literals; one more level reaches the 256 copy lengths) and a
    balanced 11-bit distance tree over 2048 distances."""
    def tree(bits, width, depth, prefix=0, d=0):
        if d == depth:
            bits.put(0, 1)
            bits.put(prefix, width)
            return
        bits.put(1, 1)
        tree(bits, width, depth, prefix << 1, d + 1)
        tree(bits, width, depth, prefix << 1 | 1, d + 1)
    a, b = Bits(), Bits()
    tree(a, 9, 9)
    tree(b, 11, 11)
    i = 0
    while i < len(data):
        n, back = matches(data, i, 2048, 258)
        if n >= 3:
            a.put(0x100 + n - 3, 9)
            b.put(back - 1, 11)
            i += n
        else:
            a.put(data[i], 9)
            i += 1
    sa = a.bytes()
    return b"ASH0" + struct.pack(">II", len(data), 12 + len(sa)) + sa + b.bytes()


# ---- containers ----


def u8(files):
    """files: {"dir/name": bytes}; folders made from the paths, like the Wii's."""
    tree = {}
    for path, data in files.items():
        node = tree
        parts = path.split("/")
        for p in parts[:-1]:
            node = node.setdefault(p, {})
        node[parts[-1]] = data
    nodes, names = [], bytearray(b"\0")
    blobs = []

    def add(name, value, parent):
        off = len(names)
        names.extend(name.encode() + b"\0")
        i = len(nodes)
        if isinstance(value, dict):
            nodes.append([1, off, parent, 0])
            for k in sorted(value):
                add(k, value[k], i)
            nodes[i][3] = len(nodes)
        else:
            nodes.append([0, off, len(blobs), len(value)])
            blobs.append(value)
    nodes.append([1, 0, 0, 0])
    for k in sorted(tree):
        add(k, tree[k], 0)
    nodes[0][3] = len(nodes)
    head = 0x20 + 12 * len(nodes) + len(names)
    data_at = (head + 0x3F) & ~0x3F
    body, offs = bytearray(), []
    for blob in blobs:
        offs.append(data_at + len(body))
        body += blob + bytes(-len(blob) % 32)
    table = bytearray()
    for kind, name, a, b in nodes:
        if kind == 0:
            a = offs[a]
        table += bytes([kind]) + name.to_bytes(3, "big") + struct.pack(">II", a, b)
    out = struct.pack(">IIII", 0x55AA382D, 0x20, len(table) + len(names), data_at) + bytes(16)
    out += table + names
    return bytes(out + bytes(data_at - len(out)) + body)


def tile(w, h, fmt, texel):
    """GX blocks of fmt from texel(x, y) -> an int (4/8-bit), bytes (16-bit) or (r, g, b, a) (RGBA8)."""
    bw, bh = {0: (8, 8), 8: (8, 8), 1: (8, 4), 2: (8, 4), 9: (8, 4), 6: (4, 4)}.get(fmt, (4, 4))
    out = bytearray()
    for by in range(0, h, bh):
        for bx in range(0, w, bw):
            if fmt in (0, 8):
                for y in range(8):
                    for x in range(0, 8, 2):
                        out.append(texel(bx + x, by + y) << 4 | texel(bx + x + 1, by + y))
            elif fmt in (1, 2, 9):
                out += bytes(texel(bx + x, by + y) for y in range(4) for x in range(8))
            elif fmt == 6:
                px = [texel(bx + k % 4, by + k // 4) for k in range(16)]   # (r, g, b, a)
                out += bytes(v for p in px for v in (p[3], p[0]))
                out += bytes(v for p in px for v in (p[1], p[2]))
            else:
                out += b"".join(texel(bx + x, by + y) for y in range(4) for x in range(4))
    return bytes(out)


def tpl(images):
    """images: [(w, h, fmt, data)] or [(w, h, fmt, data, (palette format, palette bytes))]."""
    head = 12 + 8 * len(images)
    out = bytearray(struct.pack(">III", 0x0020AF30, len(images), 12))
    hdrs, datas = bytearray(), bytearray()
    at_d = (head + 0x30 * len(images) + 31) & ~31
    for i in range(len(images)):
        out += struct.pack(">II", head + 0x30 * i, head + 0x30 * i + 0x24)
    for w, h, fmt, data, *pal in images:
        hdrs += struct.pack(">HHIIIIIIfBBBB", h, w, fmt, at_d + len(datas), 1, 1, 1, 1, 0.0, 0, 0, 0, 0)
        datas += data + bytes(-len(data) % 32)
        pal_fmt, pal_data = pal[0] if pal else (0, b"")
        hdrs += struct.pack(">HBxII", len(pal_data) // 2, 0, pal_fmt, at_d + len(datas))
        datas += pal_data + bytes(-len(pal_data) % 32)
    out += hdrs
    out += bytes(at_d - len(out))
    return bytes(out + datas)


def c5(v):
    return v << 3 | v >> 2


def c6(v):
    return v << 2 | v >> 4


def rgb565(c):
    return c5(c >> 11), c6(c >> 5 & 63), c5(c & 31), 255


def cmpr_colours(c0, c1):
    """A CMPR block's four colours as GX makes them (Dolphin's DecodeDXTBlock, TextureDecoder_Generic.cpp):
    with c0 > c1 the two between are 5/8 + 3/8 blends (DXTBlend), not DXT1's thirds; otherwise colour 3 is the
    average with alpha 0, not DXT1's transparent black."""
    a, b = rgb565(c0)[:3], rgb565(c1)[:3]
    if c0 > c1:
        return [a + (255,), b + (255,), tuple((3 * y + 5 * x) >> 3 for x, y in zip(a, b)) + (255,),
                tuple((3 * x + 5 * y) >> 3 for x, y in zip(a, b)) + (255,)]
    avg = tuple((x + y) // 2 for x, y in zip(a, b))
    return [a + (255,), b + (255,), avg + (255,), avg + (0,)]


def untile_i4(data, w, h):
    """An I4 sheet's texels, tile()'s inverse: t[y][x]."""
    t = [[0] * w for _ in range(h)]
    i = 0
    for by in range(0, h, 8):
        for bx in range(0, w, 8):
            for y in range(8):
                for x in range(0, 8, 2):
                    t[by + y][bx + x], t[by + y][bx + x + 1] = data[i] >> 4, data[i] & 15
                    i += 1
    return t


def font(packed=False):
    """A 2-sheet I4 font, 8x8 cells in a 2x2 grid per 24x24 sheet, laid out as
    NW4R's: each cell in a 9x9 block whose top row and left column are a blank
    gap, so the cell starts one texel in. Glyph g's texels all have value g + 1.
    Maps: 'A'-'D' direct (glyphs 0-3), 'a','c' by table ('b' none), U+E042 -> 4
    and U+3042 -> 7 as pairs."""
    cw, ch, cols, rows, sw, sh, sheets = 8, 8, 2, 2, 24, 24, 2
    sheet_size = sw * sh // 2
    sheet_data = []
    for s in range(sheets):
        def texel(x, y, s=s):
            c, r = x // (cw + 1), y // (ch + 1)
            ink = x % (cw + 1) and y % (ch + 1) and c < cols and r < rows
            return (s * 4 + r * cols + c + 1) & 15 if ink else 0
        sheet_data.append(tile(sw, sh, 0, texel))
    sections = []

    def sec(tag, body):
        body = body + bytes(-len(body) % 4)
        sections.append([tag, body])
    # placeholder offsets filled below
    sec(b"FINF", bytes(24))
    tglp_fixed = struct.pack(">BBBBIHHHHHH", cw, ch, 6, 8, sheet_size, sheets, 0, cols, rows, sw, sh)
    sec(b"TGLP", tglp_fixed + bytes(4))
    sec(b"CWDH", struct.pack(">HHI", 0, 7, 0) + b"".join(struct.pack(">bBB", -1 + g % 3, 6, 7 + g) for g in range(8)))
    cmaps = [struct.pack(">HHHHI", 0x41, 0x44, 0, 0, 0) + struct.pack(">H", 0),
             struct.pack(">HHHHI", 0x61, 0x63, 1, 0, 0) + struct.pack(">HHH", 5, 0xFFFF, 6),
             struct.pack(">HHHHI", 0, 0xFFFF, 2, 0, 0) + struct.pack(">H", 2) + struct.pack(">HHHH", 0x3042, 7, 0xE042, 4)]
    for c in cmaps:
        sec(b"CMAP", c)
    # lay out: header 16, then sections; sheets after the last section
    at, starts = 16, []
    for tag, body in sections:
        starts.append(at)
        at += 8 + len(body)
    sheets_at = (at + 31) & ~31
    data = starts[0] + 8
    fin = struct.pack(">BBHbBBBIII", 1, 10, 3, 0, 5, 6, 1, starts[1] + 8, starts[2] + 8, starts[3] + 8)
    sections[0][1] = fin + struct.pack(">BBBB", 9, 8, 7, 0) + bytes(24 - len(fin) - 4)
    sections[1][1] = tglp_fixed + struct.pack(">I", sheets_at)
    for k in range(3):
        nxt = starts[4 + k] + 8 if k < 2 else 0
        body = bytearray(sections[3 + k][1])
        body[8:12] = struct.pack(">I", nxt)
        sections[3 + k][1] = bytes(body)
    del data
    out = bytearray((b"RFNA" if packed else b"RFNT") + struct.pack(">HHIHH", 0xFEFF, 0x0104, 0, 16, len(sections)))
    for tag, body in sections:
        out += tag + struct.pack(">I", 8 + len(body)) + body
    out += bytes(sheets_at - len(out))
    for s in sheet_data:
        if packed:
            p = huff8(s)
            out += struct.pack(">I", len(p)) + p
        else:
            out += s
    out[8:12] = struct.pack(">I", len(out))
    return bytes(out), sheet_data


def pane(tag, name, extra=b"", flags=1, alpha=255, at=(0.0, 0.0), size=(10.0, 10.0)):
    body = struct.pack(">BBBB", flags, 4, alpha, 0) + name.encode().ljust(16, b"\0") + bytes(8)
    body += struct.pack(">10f", at[0], at[1], 0, 0, 0, 0, 1, 1, size[0], size[1]) + extra
    return tag + struct.pack(">I", 8 + len(body)) + body


def brlyt():
    secs = [b"lyt1" + struct.pack(">IB3xff", 20, 1, 608.0, 456.0)]
    names = [b"a.tpl\0", b"bee.tpl\0"]
    tab, strs = bytearray(), bytearray()
    for n in names:
        tab += struct.pack(">II", 8 * len(names) + len(strs), 0)
        strs += n
    body = struct.pack(">HH", len(names), 0) + tab + strs
    body += bytes(-len(body) % 4)
    secs.append(b"txl1" + struct.pack(">I", 8 + len(body)) + body)
    mat = b"mat_one".ljust(20, b"\0") + struct.pack(">4h4h4h", 0, 0, 0, 0, 300, 255, 128, -5, 1, 2, 3, 4)
    mat += bytes(16) + struct.pack(">I", 1) + struct.pack(">HBB", 1, 1, 2)
    body = struct.pack(">HH", 1, 0) + struct.pack(">I", 16) + mat
    secs.append(b"mat1" + struct.pack(">I", 8 + len(body)) + body)
    pic = struct.pack(">4IHBB", 0xFF0000FF, 0x00FF00FF, 0x0000FFFF, 0xFFFFFFFF, 0, 1, 0) + struct.pack(">8f", 0, 0, 1, 0, 0, 1, 1, 1)
    text = "Hié".encode("utf-16-be") + b"\0\0"
    txt = struct.pack(">HHHHBBxxI", len(text), len(text), 0, 0, 4, 1, 116) + struct.pack(">IIffff", 0x11223344, 0x55667788, 16.0, 18.0, 1.0, 2.0) + text
    secs += [pane(b"pan1", "RootPane"), b"pas1" + struct.pack(">I", 8),
             pane(b"pic1", "P_pic", pic, at=(5.0, -6.0)),
             pane(b"pan1", "N_group"), b"pas1" + struct.pack(">I", 8),
             pane(b"txt1", "T_text", txt), b"pae1" + struct.pack(">I", 8),
             pane(b"bnd1", "B_bound", flags=0), b"pae1" + struct.pack(">I", 8)]
    out = b"RLYT" + struct.pack(">HHIHH", 0xFEFF, 8, 0, 16, len(secs)) + b"".join(secs)
    return out[:8] + struct.pack(">I", len(out)) + out[12:]


def brlan(frames=10):
    """pai1 with two textures, a pane entry (translate X by a Hermite curve
    with a slope, alpha with one key, visibility by step keys) and a
    material entry (white red 255 -> 0 as a Hermite curve)."""
    def curve(index, target, kind, keys):
        if kind == 2:
            data = b"".join(struct.pack(">fff", *k) for k in keys)
        else:
            data = b"".join(struct.pack(">fHH", k[0], k[1], 0) for k in keys)
        return index, target, kind, len(keys), data

    def tag(name, curves):
        head = name + bytes([len(curves), 0, 0, 0])
        at = len(head) + 4 * len(curves)
        offs, body = [], b""
        for index, target, kind, n, data in curves:
            offs.append(at + len(body))
            body += bytes([index, target]) + struct.pack(">HHHI", kind << 8, n, 0, 12) + data
        return head + b"".join(struct.pack(">I", o) for o in offs) + body

    def entry(name, material, tags):
        at = 24 + 4 * len(tags)
        offs, body = [], b""
        for t in tags:
            offs.append(at + len(body))
            body += t
        return (name.encode().ljust(20, b"\0") + bytes([len(tags), material, 0, 0]) +
                b"".join(struct.pack(">I", o) for o in offs) + body)

    pane = entry("P_pic", 0, [
        tag(b"RLPA", [curve(0, 0, 2, [(0.0, 0.0, 0.0), (10.0, 10.0, 0.0)]),
                      curve(0, 1, 2, [(0.0, 0.0, 2.0), (10.0, 0.0, 0.0)])]),
        tag(b"RLVC", [curve(0, 16, 2, [(4.0, 77.0, 0.0)])]),
        tag(b"RLVI", [curve(0, 0, 1, [(0.0, 1), (5.0, 0), (8.0, 1)])])])
    mat = entry("P_pic", 1, [tag(b"RLMC", [curve(0, 8, 2, [(0.0, 255.0, 0.0), (10.0, 0.0, 0.0)])])])
    names = [b"one.tpl\0", b"two.tpl\0"]
    strs = b"".join(names)
    tex_offs = [0, len(names[0])]
    head = struct.pack(">HBxHHI", frames, 1, len(names), 2, 20 + 4 * len(names) + len(strs)) + b"".join(
        struct.pack(">I", o + 4 * len(names)) for o in tex_offs) + strs
    head += bytes(-len(head) % 4)
    tab_at = 8 + len(head)
    first = tab_at + 8
    pai = b"pai1" + struct.pack(">I", 0) + head + struct.pack(">II", first, first + len(pane))
    body = pai + pane + mat
    body = body[:4] + struct.pack(">I", len(body)) + body[8:]
    out = b"RLAN" + struct.pack(">HHIHH", 0xFEFF, 8, 0, 16, 1) + body
    return out[:8] + struct.pack(">I", len(out)) + out[12:]


def index_group(at, items):
    """An index group placed at `at`: items [(name offset, data offset)], from the same base as `at`."""
    return struct.pack(">II", 8 + 16 * (len(items) + 1), len(items)) + bytes(16) + b"".join(
        struct.pack(">HHHHII", 0, 0, 0, 0, name - at, data - at) for name, data in items)


def brres(folders):
    """folders: {folder: [(name, sub-file bytes)]}: header 16 | root 8 | root group | folder groups | names |
    sub-files, 32-aligned."""
    groups = [24 + 8 + 16 * (len(folders) + 1)]
    for entries in folders.values():
        groups.append(groups[-1] + 8 + 16 * (len(entries) + 1))
    names_at, names = groups.pop(), bytearray()

    def name(s):
        names.extend(s.encode() + b"\0")
        return names_at + len(names) - len(s) - 1
    named = [(name(f), [(name(n), sub) for n, sub in entries]) for f, entries in folders.items()]
    at = (names_at + len(names) + 31) & ~31
    body, subs = bytearray(), bytearray()
    for g, (_, entries) in zip(groups, named):
        items = []
        for n, sub in entries:
            items.append((n, at + len(subs)))
            subs += sub + bytes(-len(sub) % 32)
        body += index_group(g, items)
    root = index_group(24, [(n, g) for g, (n, _) in zip(groups, named)])
    out = bytearray(b"bres" + struct.pack(">HHIHH", 0xFEFF, 0, 0, 16, 1)) + b"root" + struct.pack(">I", names_at - 16)
    out += root + body + names
    out += bytes(at - len(out)) + subs
    out[8:12] = struct.pack(">I", len(out))
    return bytes(out)


def tex0(w, h, fmt, data):
    tex = bytearray(b"TEX0" + bytes(0x3C)) + data
    tex[4:8] = struct.pack(">I", len(tex))
    tex[8:12] = struct.pack(">I", 1)
    tex[0x10:0x14] = struct.pack(">I", 0x40)
    tex[0x1C:0x28] = struct.pack(">HHII", w, h, fmt, 1)
    return bytes(tex)


def mdl0(desc_at=None):
    """A version 11 MDL0: one F32 XYZ position array (2 entries), one shape (a 32-byte vertex-format list of
    0x08s, a 32-byte display list of 0x90s), one material with texture "tex_a", DrawOpa pairing them.
    desc_at: make the shape's vertex-format offset point there instead (from the MDL0, mod 2^32)."""
    kinds = (0, 2, 8, 10)                                  # WF_MDL_DEFS, VERTS, MATERIALS, SHAPES
    groups = [0x50 + 40 * k for k in range(4)]
    names_at = groups[-1] + 40
    names = b"DrawOpa\0pos\0shape\0mat\0tex_a\0"
    draw = (names_at + len(names) + 31) & ~31
    verts, shape, mat = draw + 32, draw + 128, draw + 320
    d = bytearray(mat + 0x34 + 0x34)
    d[0:12] = b"MDL0" + struct.pack(">II", len(d), 11)
    for g, k in zip(groups, kinds):
        d[0x10 + 4 * k:0x14 + 4 * k] = struct.pack(">I", g)
    d[names_at:names_at + len(names)] = names
    name = {n: names_at + names.index(n.encode() + b"\0") for n in ("DrawOpa", "pos", "shape", "mat", "tex_a")}
    for g, item in zip(groups, ((name["DrawOpa"], draw), (name["pos"], verts), (name["mat"], mat), (name["shape"], shape))):
        d[g:g + 40] = index_group(g, [item])
    d[draw:draw + 9] = struct.pack(">BHHHBB", 4, 0, 0, 0, 0, 1)
    d[verts + 8:verts + 12] = struct.pack(">I", 0x38)
    d[verts + 0x14:verts + 0x20] = struct.pack(">IIBBH", 1, 4, 0, 12, 2)
    d[verts + 0x38:verts + 0x50] = struct.pack(">6f", 1, 2, 3, 4, 5, 6)
    d[shape + 8:shape + 12] = struct.pack(">i", -1)
    vd = (desc_at - shape - 0x18) & 0xFFFFFFFF if desc_at is not None else 0x60 - 0x18
    d[shape + 0x1C:shape + 0x30] = struct.pack(">IIIII", 32, vd, 0, 32, 0x80 - 0x24)
    d[shape + 0x40:shape + 0x60] = struct.pack(">II12h", 3, 1, 0, -1, -1, -1, *[-1] * 8)
    d[shape + 0x60:shape + 0x80] = b"\x08" * 32
    d[shape + 0x80:shape + 0xA0] = b"\x90" * 32
    d[mat + 0x18:mat + 0x1C] = struct.pack(">I", 2)
    d[mat + 0x2C:mat + 0x34] = struct.pack(">II", 1, 0x34)
    ref = mat + 0x34
    d[ref:ref + 4] = struct.pack(">I", (name["tex_a"] - ref) & 0xFFFFFFFF)
    d[ref + 0x18:ref + 0x20] = struct.pack(">II", 1, 0)
    return bytes(d)


SAMPLE = (b"The Wii's own formats, read in place. " * 40 + bytes(range(256)) * 3 + b"abcabcabcabcabcabc" * 30
          + bytes(300) + os.urandom(0) + b"end")


@hostcc.requires_cc
class WiifmtTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.tmp = tempfile.TemporaryDirectory()
        cls.dir = pathlib.Path(cls.tmp.name)
        # AddressSanitizer catches any read outside a buffer (hostcc says so when it cannot run).
        cls.exe = hostcc.build("wiifmt_host", ["-std=c99", "-O1", "-g", "-Wall", "-Wextra", "-Werror",
                                               "-D_CRT_SECURE_NO_WARNINGS", "-I", SDK,
                                               root / "tests/host/wiifmt_host/main.c", *sorted(SDK.glob("*.c"))],
                               asan=True)

    @classmethod
    def tearDownClass(cls):
        cls.tmp.cleanup()

    def put(self, name, data):
        p = self.dir / name
        p.write_bytes(data)
        return p

    def run_host(self, *args, ok=True):
        return hostcc.run(self, [self.exe, *args], ok=ok, text=True).stdout

    def test_compressions(self):
        for name, enc, kind in (("lz10", lz10, 1), ("lz11", lz11, 2), ("yaz0", yaz0, 3), ("huff8", huff8, 4),
                                ("ash0", ash0, 5), ("lz77magic", lambda d: b"LZ77" + lz10(d), 1),
                                ("lz77magic11", lambda d: b"LZ77" + lz11(d), 2)):   # 0.1.0 took this for raw
            with self.subTest(name):
                packed = self.put(name, enc(SAMPLE))
                out = self.dir / (name + ".out")
                self.assertEqual(self.run_host("unpack", packed, out).split(), [str(kind), str(len(SAMPLE))])
                self.assertEqual(out.read_bytes(), SAMPLE)

    def test_raw_is_copied(self):
        raw = self.put("raw", b"\x55\xaa\x38\x2d plain")
        out = self.dir / "raw.out"
        self.assertEqual(self.run_host("unpack", raw, out).split()[0], "0")
        self.assertEqual(out.read_bytes(), raw.read_bytes())

    def test_u8(self):
        files = {"arc/blyt/a.brlyt": b"RLYT one", "arc/timg/b.tpl": b"x" * 100, "top.txt": b"hi",
                 "arc/timg/c.tpl": b"", "arc/anim/d.brlan": b"RLAN"}
        arc = self.put("a.arc", u8(files))
        listing = self.run_host("u8", arc).splitlines()
        self.assertEqual(listing, ["arc/", "arc/anim/", "4 arc/anim/d.brlan", "arc/blyt/", "8 arc/blyt/a.brlyt",
                                   "arc/timg/", "100 arc/timg/b.tpl", "0 arc/timg/c.tpl", "2 top.txt"])
        out = self.dir / "got"
        self.run_host("u8get", arc, "/ARC/timg/B.tpl", out)
        self.assertEqual(out.read_bytes(), b"x" * 100)
        self.assertIn("error u8get -4", self.run_host("u8get", arc, "arc/none", out, ok=False))
        # an archive packed with LZ77 is opened through it
        packed = self.put("a.lz", lz11(arc.read_bytes()))
        self.assertEqual(self.run_host("u8", packed).splitlines(), listing)

    def test_u8_find_paths(self):
        """wf_u8_find tells files of one name apart by their folders (it compares the folders only for a file of
        the right name since 0.2.0, one walk instead of one per entry)."""
        arc = self.put("same.arc", u8({"x/b.tpl": b"1", "y/b.tpl": b"22", "b.tpl": b"333", "y/z/b.tpl": b"4444"}))
        out = self.dir / "got"
        for path, size in (("x/b.tpl", 1), ("y/b.tpl", 2), ("./b.tpl", 3), ("Y/Z/B.TPL", 4)):
            self.assertEqual(self.run_host("u8get", arc, path, out).strip(), str(size), path)
        for path in ("z/b.tpl", "y/b.tpl/", "x", "y/z", "x/y/b.tpl"):
            self.assertIn(f"error u8get {E_NOTFOUND}", self.run_host("u8get", arc, path, out, ok=False), path)

    def test_u8_too_deep(self):
        """Paths keep 31 folders. A file in a 32nd is never taken for the file of the same name one folder up, and
        listing it is WF_E_SPACE: wiifmt 0.1.0 dropped the 32nd folder from the path, so the deeper "deep" (listed
        first) answered for the shallower one."""
        arc = self.put("deep.arc", u8({"d/" * 32 + "deep": b"1", "d/" * 31 + "deep": b"22"}))
        out = self.dir / "got"
        self.assertEqual(self.run_host("u8get", arc, "d/" * 31 + "deep", out).strip(), "2")
        listing = self.run_host("u8", arc, ok=False).splitlines()
        self.assertEqual(listing[-2:], ["d/" * 32, f"error u8 {E_SPACE}"])

    def test_u8_next_moves_past_errors(self):
        """A loop until WF_E_NOTFOUND, as wiifmt.h says to write it, ends and lists what follows a bad entry:
        up to 0.2.0 wf_u8_next left *node on an entry it could not read, so such a loop never ended."""
        arc = self.put("deep2.arc", u8({"d/" * 32 + "deep": b"1", "d/" * 31 + "deep": b"22", "z": b"333"}))
        listing = self.run_host("u8all", arc).splitlines()
        self.assertIn(f"error {E_SPACE}", listing)
        self.assertIn("2 " + "d/" * 31 + "deep", listing)
        self.assertEqual(listing[-2:], ["3 z", f"end {E_NOTFOUND}"])

    def check_tex(self, name, w, h, fmt, data, want, palette=None):
        path = self.put(name, tpl([(w, h, fmt, data) + ((palette,) if palette else ())]))
        out = self.dir / (name + ".rgba")
        self.assertEqual(self.run_host("tpl", path, 0, out).split(), [str(w), str(h), str(fmt)])
        got = out.read_bytes()
        for y in range(h):
            for x in range(w):
                self.assertEqual(tuple(got[(y * w + x) * 4:(y * w + x) * 4 + 4]), want(x, y), (name, x, y))

    def test_textures(self):
        w, h = 16, 12   # not whole blocks for every format: edges are cut
        self.check_tex("i4", w, h, 0, tile(w, h, 0, lambda x, y: (x + y) & 15),
                       lambda x, y: ((x + y) % 16 * 17,) * 4)
        self.check_tex("i8", w, h, 1, tile(w, h, 1, lambda x, y: x * 16 + y), lambda x, y: (x * 16 + y,) * 4)

        def c5a3(x, y):
            return struct.pack(">H", 0x8000 | x << 10 | y << 5 | 31) if x % 2 else struct.pack(">H", 3 << 12 | x << 8 | y << 4 | 15)

        def w5a3(x, y):
            if x % 2:
                return ((x << 3 | x >> 2), (y << 3 | y >> 2), 255, 255)
            return (x * 17, y * 17, 255, 3 << 5 | 3 << 2 | 3 >> 1)
        self.check_tex("rgb5a3", w, h, 5, tile(w, h, 5, c5a3), w5a3)
        self.check_tex("rgba8", w, h, 6, tile(w, h, 6, lambda x, y: (x, y, x + y, 200)), lambda x, y: (x, y, x + y, 200))
        # IA4: alpha high nibble, intensity low; IA8: alpha first byte, intensity second
        self.check_tex("ia4", w, h, 2, tile(w, h, 2, lambda x, y: x << 4 | y), lambda x, y: (y * 17,) * 3 + (x * 17,))
        self.check_tex("ia8", w, h, 3, tile(w, h, 3, lambda x, y: bytes([200 - x, x * 10 + y])),
                       lambda x, y: (x * 10 + y,) * 3 + (200 - x,))
        self.check_tex("rgb565", w, h, 4, tile(w, h, 4, lambda x, y: struct.pack(">H", x << 11 | y * 4 << 5 | x + y)),
                       lambda x, y: rgb565(x << 11 | y * 4 << 5 | x + y))
        # C4 with an RGB565 palette, C8 with IA8, C14X2 (top two bits not part of the index) with RGB5A3
        pal565 = [0xF800 >> k | k for k in range(16)]
        self.check_tex("c4", w, h, 8, tile(w, h, 8, lambda x, y: (x + y) & 15), lambda x, y: rgb565(pal565[(x + y) & 15]),
                       (1, b"".join(struct.pack(">H", c) for c in pal565)))
        self.check_tex("c8", w, h, 9, tile(w, h, 9, lambda x, y: x * 12 + y), lambda x, y: (x * 12 + y,) * 3 + (255 - x * 12 - y,),
                       (0, b"".join(bytes([255 - k, k]) for k in range(192))))
        self.check_tex("c14x2", w, h, 10, tile(w, h, 10, lambda x, y: struct.pack(">H", 0xC000 | x * 12 + y)),
                       lambda x, y: (0, c5((x * 12 + y) >> 5), c5((x * 12 + y) & 31), 255),
                       (2, b"".join(struct.pack(">H", 0x8000 | k) for k in range(192))))

    def test_cmpr_matches_gx(self):
        """CMPR is not DXT1: the colours between c0 and c1 are 5/8 + 3/8 blends, and with c0 <= c1 colour 3 is the
        average, transparent (Dolphin's DXTBlend). wiifmt 0.1.0 decoded DXT1's thirds and transparent black, which
        GX_LINEAR then smeared into dark fringes. Four sub-blocks, each using all four colours."""
        blocks = [(0xF800, 0x001F), (0x07E0, 0xFFFF), (0x1234, 0x1234), (0xFFDF, 0x0841)]
        rows = (0x1B, 0xE4, 0x1B, 0xE4)        # 0 1 2 3 / 3 2 1 0 / ...
        data = b"".join(struct.pack(">HH4B", c0, c1, *rows) for c0, c1 in blocks)

        def want(x, y):
            cols = cmpr_colours(*blocks[(y // 4) * 2 + x // 4])
            return cols[rows[y % 4] >> (6 - 2 * (x % 4)) & 3]
        self.check_tex("cmpr", 8, 8, 14, data, want)

    def test_texture_too_wide(self):
        """A texture over 1024 texels a side has no GX size: wf_tex_rgba says WF_E_FORMAT. wiifmt 0.1.0 took its size,
        0, as small enough and decoded 2048 texels from 64 bytes."""
        path = self.put("wide.raw", bytes(64))
        self.assertIn(f"error rgba {E_FORMAT}", self.run_host("rgba", path, 2048, 1, 1, self.dir / "wide.rgba", ok=False))

    def test_font(self):
        for packed in (False, True):
            with self.subTest(packed=packed):
                data, sheets = font(packed)
                path = self.put("f.brfn", data)
                lines = self.run_host("font", path, "41", "44", "45", "61", "62", "63", "E042", "3042").splitlines()
                self.assertIn("cell 8 8 sheet 24 24 fmt 0 sheets 2 grid 2 2 baseline 6 line 10 default 3", lines[0])
                got = [ln.split()[:3] for ln in lines[1:]]
                self.assertEqual(got, [["0041", "0", "1"], ["0044", "3", "1"], ["0045", "3", "0"], ["0061", "5", "1"],
                                       ["0062", "3", "0"], ["0063", "6", "1"], ["E042", "4", "1"], ["3042", "7", "1"]])
                # glyph 7: sheet 1, cell (1, 1): its block at (9, 9), the glyph one texel in; widths from CWDH
                self.assertEqual(lines[-1].split()[3:], ["0", "6", "14", "1", "10", "10"])
                for i in range(2):
                    out = self.dir / f"sheet{i}"
                    self.run_host("fontsheet", path, i, out)
                    self.assertEqual(out.read_bytes(), sheets[i])
                self.assertIn("error sheet -4", self.run_host("fontsheet", path, 2, out, ok=False))

    def test_font_sheet_too_small(self):
        """A font whose sheet_size is less than its sheets' GX size is refused (WF_E_FORMAT): GX would read past
        each sheet. wiifmt 0.1.0 opened it."""
        data = bytearray(font()[0])
        tglp = data.index(b"TGLP") + 8
        size = struct.unpack_from(">I", data, tglp + 4)[0]
        struct.pack_into(">I", data, tglp + 4, size - 1)
        self.assertIn(f"error font {E_FORMAT}", self.run_host("font", self.put("small.brfnt", bytes(data)), "41", ok=False))

    def glyph_cells(self, path, codes):
        """wf_font_cell for each code, on the font's sheets: {glyph: (texels of its cell, of the one-texel ring
        around it)}. Nothing outside the cell may be in the ring: GX_LINEAR samples it at the quad's edge."""
        lines = self.run_host("font", path, *codes).splitlines()
        head = lines[0].split()
        cw, ch = int(head[2]), int(head[3])
        sheets, cells = {}, {}
        for ln in lines[1:]:
            g, (s, x0, y0) = int(ln.split()[1]), map(int, ln.split()[6:9])
            if s not in sheets:
                out = self.dir / f"cells{s}"
                w, h, fmt, _ = map(int, self.run_host("fontsheet", path, s, out).split())
                self.assertEqual(fmt, 0, "I4 sheets")
                sheets[s] = untile_i4(out.read_bytes(), w, h)
            t = sheets[s]
            self.assertTrue(x0 >= 1 and y0 >= 1 and x0 + cw <= len(t[0]) and y0 + ch <= len(t), (g, x0, y0))
            ring = [(x, y) for x in range(x0 - 1, x0 + cw + 1) for y in (y0 - 1, y0 + ch)] + \
                   [(x, y) for y in range(y0, y0 + ch) for x in (x0 - 1, x0 + cw)]
            cells[g] = ([t[y][x] for y in range(y0, y0 + ch) for x in range(x0, x0 + cw)],
                        [t[y][x] for x, y in ring if x < len(t[0]) and y < len(t)])
        return cells

    def test_font_cells(self):
        """Every glyph's cell (wf_font_cell's corner, cell_w x cell_h) holds only that glyph's texels, and the
        one-texel ring around it is blank: the cell starts after its block's gap, as NW4R's GetGlyphFromIndex
        (the corner on the gap drew the bottom row of the cell above as specks over the text)."""
        path = self.put("cells.brfn", font()[0])
        cells = self.glyph_cells(path, ["41", "42", "43", "44", "E042", "61", "63", "3042"])
        self.assertEqual(sorted(cells), list(range(8)))
        for g, (inside, ring) in cells.items():
            self.assertEqual(set(inside), {g + 1}, g)
            self.assertEqual(set(ring), {0}, g)

    def test_real_font_cells(self):
        """The same on the Wii's own font: WIIFMT_FONT names wbf1.brfna (or WIIFMT_SHARED1 a /shared1 dump, whose
        00000003.app holds it). In wbf1 't' (glyph 7535) sits right under 'p' (7531), whose descender reaches the
        last row of p's cell."""
        wbf1, shared1 = testenv.data("WIIFMT_FONT"), testenv.data("WIIFMT_SHARED1")
        if not wbf1 and shared1:
            wbf1 = self.dir / "wbf1_cells.brfna"
            self.run_host("u8get", pathlib.Path(shared1) / "00000003.app", "wbf1.brfna", wbf1)
        if not wbf1 or not pathlib.Path(wbf1).is_file():
            self.skipTest("WIIFMT_FONT (or WIIFMT_SHARED1) not set or not there "
                          "(environment or ~/.wii-tools.env, tests/lib/testenv.py)")
        cells = self.glyph_cells(wbf1, [f"{c:X}" for c in range(0x21, 0x7F)])
        for g, (inside, ring) in cells.items():
            self.assertTrue(any(inside), g)
            self.assertEqual(set(ring), {0}, g)
        self.assertTrue(any(cells[7531][0][-30:]), "p's descender reaches its cell's last row")

    def test_layout(self):
        out = self.run_host("lyt", self.put("l.brlyt", brlyt())).splitlines()
        self.assertEqual(out[0], "layout 8 608 456 textures 2 fonts 0 materials 1")
        self.assertEqual(out[1:3], ["texture 0 a.tpl", "texture 1 bee.tpl"])
        self.assertEqual(out[3], "material 0 mat_one 00000000 ffff8000 01020304 maps 1/1/2")
        panes = [ln.split() for ln in out[4:]]
        self.assertEqual([(p[1], p[2], p[3], p[4]) for p in panes],
                         [("0", "0", "-1", "RootPane"), ("1", "1", "0", "P_pic"), ("2", "0", "0", "N_group"),
                          ("3", "2", "2", "T_text"), ("4", "4", "0", "B_bound")])
        self.assertIn("at 5 -6", out[5])
        self.assertTrue(out[7].endswith('font 0 size 18 text "Hi\\u00E9"'), out[7])
        self.assertIn("vis 0", out[8])
        lyt = self.dir / "l.brlyt"
        self.assertEqual(self.run_host("lytfind", lyt, "T_text").strip(), "T_text kind 2 parent 2 depth 2")
        self.assertIn(f"error lytfind {E_NOTFOUND}", self.run_host("lytfind", lyt, "T_tex", ok=False))

    def test_layout_material_offset_wraps(self):
        """A material offset that wraps past 2^32 (mat1 + offset = 0xFFFFFFE0) is damage, not a read 32 bytes
        before the buffer (4 GB past it on a 64-bit PC): wiifmt 0.1.0 added the offset before comparing."""
        lyt = bytearray(brlyt())
        mat1 = lyt.index(b"mat1")
        lyt[mat1 + 12:mat1 + 16] = struct.pack(">I", (0xFFFFFFE0 - mat1) & 0xFFFFFFFF)
        self.assertIn(f"error material {E_SHORT}", self.run_host("lyt", self.put("wrap.brlyt", bytes(lyt)), ok=False))

    def test_layout_last_section_to_the_last_byte(self):
        """A last section (pae1, 8 bytes) that ends on the file's last byte opens; the same file with that
        section one byte longer is refused, WF_E_SHORT: its length runs past the end."""
        lyt = bytearray(brlyt())
        self.assertEqual(lyt[-8:], b"pae1" + struct.pack(">I", 8))
        fits = self.run_host("lyt", self.put("fits.brlyt", bytes(lyt))).splitlines()
        self.assertEqual(fits[0], "layout 8 608 456 textures 2 fonts 0 materials 1")
        lyt[-4:] = struct.pack(">I", 9)
        self.assertEqual(self.run_host("lyt", self.put("long.brlyt", bytes(lyt)), ok=False).strip(),
                         f"error lyt {E_SHORT}")

    def test_animation(self):
        out = self.run_host("anim", self.put("a.brlan", brlan()), 0, 5, 10, 20, -4).splitlines()
        self.assertEqual(out[0], "anim frames 10 loop 1 textures 2 entries 2")
        self.assertEqual(out[1:3], ["texture 0 one.tpl", "texture 1 two.tpl"])
        self.assertEqual(out[3], "entry 0 P_pic material 0 tags 3 curves 4")
        curves = [ln.split() for ln in out[4:8]]
        # translate X: Hermite 0 -> 10 with no slopes, so the middle is 5; clamped outside
        self.assertEqual(curves[0][:9], ["curve", "RLPA", "0", "0", "2", "keys", "2", "at", "0.000"])
        self.assertEqual(curves[0][9:], ["5.000", "10.000", "10.000", "0.000"])
        # translate Y: a start slope of 2 pushes the curve above the straight line
        self.assertEqual([float(x) for x in curves[1][8:]], [0.0, 2.5, 0.0, 0.0, 0.0])
        self.assertEqual(curves[2][8:], ["77.000"] * 5)           # one key: constant
        self.assertEqual(curves[3][:5], ["curve", "RLVI", "0", "0", "1"])
        self.assertEqual(curves[3][8:], ["1.000", "0.000", "1.000", "1.000", "1.000"])   # step keys
        self.assertEqual(out[8], "entry 1 P_pic material 1 tags 1 curves 1")
        self.assertEqual(out[9].split()[8:], ["255.000", "127.500", "0.000", "0.000", "255.000"])

    def test_brres_tex0(self):
        data = tile(8, 4, 1, lambda x, y: x * 30 + y)
        b = self.put("t.brres", brres({"Textures(NW4R)": [("tex_a", tex0(8, 4, 1, data))]}))
        self.assertEqual(self.run_host("brres", b, "Textures(NW4R)").split(), [str(0x40 + len(data)), "tex_a"])
        out = self.dir / "t.rgba"
        self.assertEqual(self.run_host("tex0", b, "tex_a", out).split(), ["8", "4", "1"])
        self.assertEqual(out.read_bytes()[4 * 9:4 * 9 + 4], bytes([31] * 4))   # (1, 1)
        self.assertIn("error tex0 -4", self.run_host("tex0", b, "nope", out, ok=False))

    def test_mdl0(self):
        b = self.put("m.brres", brres({"3DModels(NW4R)": [("model", mdl0())]}))
        self.assertEqual(self.run_host("mdl0", b, "model").splitlines(), [
            "mdl0 version 11", "verts 0 pos count 2 comp 1 type 4 frac 0 stride 12",
            "shape 0 shape bone -1 pos 0 nrm -1 uv0 -1 verts 3 faces 1 dl 32 desc 32 dl0 90 desc0 08",
            "material 0 mat xlu 0 cull 2 textures tex_a", "draw 0 material 0 shape 0 xlu 0"])

    def test_mdl0_offset_wraps(self):
        """A shape's vertex-format offset that wraps past 2^32 points where it wraps to, inside the MDL0, as on
        the Wii's 32-bit addresses: wiifmt 0.1.0 checked the wrapped offset but added the unwrapped one to the
        pointer, 4 GB past the buffer on a 64-bit PC. Here it wraps to 0x0B, the version's low byte."""
        b = self.put("w.brres", brres({"3DModels(NW4R)": [("model", mdl0(desc_at=0x0B))]}))
        self.assertIn("desc0 0b", self.run_host("mdl0", b, "model"))

    def test_damaged_files(self):
        """Every reader on cut and scrambled copies: no crash, no read outside (hostcc.run fails on an ASan report),
        each an error or a result. One wiifmt_host runs them all (its batch mode)."""
        seed = 1
        rnd = random.Random(seed)
        fnt, _ = font(True)
        cases = [("unpack", lz10(SAMPLE)), ("unpack", lz11(SAMPLE)), ("unpack", yaz0(SAMPLE)),
                 ("unpack", huff8(SAMPLE[:200])), ("unpack", ash0(SAMPLE[:300])),
                 ("u8", u8({"a/b": b"12345", "c": b"x"})), ("tpl", tpl([(16, 12, 5, tile(16, 12, 5, lambda x, y: b"\x80\x00"))])),
                 ("font", fnt), ("fontsheet", fnt), ("lyt", brlyt()), ("anim", brlan()),
                 ("tex0", brres({"Textures(NW4R)": [("t", tex0(8, 4, 1, tile(8, 4, 1, lambda x, y: 1)))]})),
                 ("mdl0", brres({"3DModels(NW4R)": [("model", mdl0())]})),
                 ("brres", brres({"3DModels(NW4R)": [("model", mdl0())], "Textures(NW4R)": [("t", tex0(8, 4, 1, bytes(32)))]})),
                 ("u8get", u8({"a/b": b"12345", "a/c/d": b"x", "e": b"y"}))]
        out = self.dir / "bad.out"
        batch, names = [], []
        for cmd, good in cases:
            for k in range(60):
                bad = bytearray(good)
                if k % 3 == 0:
                    bad = bad[:rnd.randrange(len(bad))]
                for _ in range(1 + k % 5):
                    if bad:
                        bad[rnd.randrange(len(bad))] = rnd.randrange(256)
                path = self.put(f"bad{len(batch)}", bytes(bad))
                args = {"unpack": [path, out], "u8": [path], "tpl": [path, 0, out], "font": [path, "41", "E042"],
                        "fontsheet": [path, 1, out], "lyt": [path], "anim": [path, 3, 7.5], "tex0": [path, "t", out],
                        "mdl0": [path, "model"], "brres": [path, "3DModels(NW4R)"], "u8get": [path, "a/c/d", out]}[cmd]
                batch.append("\t".join(map(str, [cmd, *args])) + "\n")
                names.append((cmd, k))
        r = hostcc.run(self, [self.exe, "batch"], input="".join(batch), text=True, errors="replace", timeout=120)
        rcs = [line[5:] for line in r.stdout.splitlines() if line.startswith("==rc ")]
        self.assertEqual(len(rcs), len(batch), f"seed {seed}: a file ended the run")
        for name, rc in zip(names, rcs):
            self.assertIn(rc, ("0", "1"), (seed, name))

    @testenv.needs("LYTGX_MENU_U8")
    def test_real_animations(self):
        arc = testenv.data("LYTGX_MENU_U8")
        names = [ln.split(" ", 1)[1] for ln in self.run_host("u8", arc).splitlines() if ln.endswith(".brlan")]
        self.assertGreater(len(names), 100)
        for n in names[::10]:   # a sample: every one is read by the Wii checks
            f = self.dir / "real.brlan"
            self.run_host("u8get", arc, n, f)
            self.assertIn("entries", self.run_host("anim", f, 0, 3))
        f = self.dir / "focus.brlan"
        self.run_host("u8get", arc, "arc/anim/fs_VK_ascii_keytop_a_Focus-IN.brlan", f)
        out = self.run_host("anim", f, 0, 5).splitlines()
        self.assertEqual(out[0], "anim frames 5 loop 1 textures 0 entries 44")
        i = out.index("entry 5 P_key_00 material 0 tags 1 curves 3")
        self.assertEqual(out[i + 2].split()[8:], ["1.000", "1.500"])        # scale X: 1.0 -> 1.5 over 5 frames
        self.assertTrue(any(ln.startswith("entry") and "P_key_00 material 1" in ln for ln in out))

    @testenv.needs("WIIFMT_SHARED1")
    def test_real_files(self):
        s1 = pathlib.Path(testenv.data("WIIFMT_SHARED1"))
        self.assertIn("HomeButton3/LZ77_homeBtn.arc", self.run_host("u8", s1 / "00000006.app"))
        wbf1 = self.dir / "wbf1.brfna"
        self.run_host("u8get", s1 / "00000003.app", "wbf1.brfna", wbf1)
        self.assertEqual(self.run_host("font", wbf1, "E042").splitlines()[1].split()[:3], ["E042", "3824", "1"])
        earth = self.dir / "earth.brres"
        self.run_host("u8get", s1 / "00000007.app", "earth.brres.LZ", earth)
        model = self.run_host("mdl0", earth, "earth")
        self.assertEqual(model.count("\nshape "), 29)
        self.assertIn("material 0 earth_mat_a1 xlu 0 cull 2 textures earth_a1", model)


class WiifmtDocsTest(unittest.TestCase):
    def test_version_and_link_line(self):
        """WIIFMT_VERSION is README.md's Version line and sdk/README.md's table entry, and examples/minimal links
        with the README's quick-start line (its -I, -L and libraries, in that order)."""
        version = re.search(r'#define WIIFMT_VERSION "([0-9.]+)"', (SDK / "wiifmt.h").read_text()).group(1)
        readme = (SDK / "README.md").read_text(encoding="utf-8")
        self.assertIn(f"Version {version} (`WIIFMT_VERSION`)", readme)
        self.assertIn(f"| [wiifmt](wiifmt/README.md) | {version} |", (root / "sdk/README.md").read_text(encoding="utf-8"))
        make = (SDK / "examples/minimal/Makefile").read_text()
        quick = re.search(r"```make\n(.*?)```", readme, re.S).group(1)
        self.assertIn("-I<hbc-reborn>/sdk/wiifmt", quick)
        self.assertIn("-L<hbc-reborn>/sdk/wiifmt", quick)
        self.assertIn("-I$(WIIFMT)", make)
        self.assertIn("-L$(WIIFMT)", make)
        want = re.search(r"LIBS\s*=\s*(.*)", quick).group(1).split()
        libs = re.search(r"LIBS\s*=\s*(.*)", make).group(1).split()
        self.assertEqual([x for x in libs if x in want], want, "the example links the README's libraries in order")


if __name__ == "__main__":
    unittest.main()
