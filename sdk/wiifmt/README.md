# wiifmt: the Wii's own file formats, read in place

wiifmt reads the files the Wii Menu and Nintendo's titles use, so homebrew
can draw with the console's own art: packed files, U8 archives, textures,
fonts, layouts, layout animations and models. You load a file; wiifmt
reads it where it is and gives you pointers into it, ready for GX.

Plain C99 with no libogc, so it also builds and is tested on a PC. Public
domain. It changes nothing on the Wii: it only reads buffers you give it.
Version 0.2.1 (`WIIFMT_VERSION`), since HBC 1.16.2; the history is in
[Versions](#versions).

## Quick start

Build the library (`make -C sdk/wiifmt`), then link it:

```make
CFLAGS  += -I<hbc-reborn>/sdk/wiifmt
LDFLAGS += -L<hbc-reborn>/sdk/wiifmt
LIBS     = -lwiifmt -logc
```

Or copy the `.c` files and `wiifmt.h` into your project. sdk/lytgx and
sdk/kbdui use it: link it after them (`-lkbdui -llytgx -lkbd -lwiifmt`).

```c
#include <malloc.h>                                /* memalign */
#include "wiifmt.h"

/* A texture in the Wii Menu's keyboard archive. file, file_size: the archive,
 * loaded by you from HBC's "Save Wii Menu art": sd:/wiimenu/keyboard/sofkeybd.ash.
 * The texture points into the unpacked archive: keep it while t is in use. */
int keyboard_texture(const void *file, size_t file_size, wf_tex *t)
{
    uint32_t size;
    uint8_t *arc;
    const uint8_t *tpl;
    uint32_t tpl_size;
    wf_u8 a;

    wf_packed(file, file_size, &size);             /* ASH0: the unpacked size */
    arc = memalign(32, size);
    if (arc && wf_unpack(file, file_size, arc, size) >= 0 && wf_u8_open(&a, arc, size) == WF_OK &&
            wf_u8_find(&a, "arc/timg/some_texture.tpl", &tpl, &tpl_size) == WF_OK &&
            wf_tpl_get(tpl, tpl_size, 0, t) == WF_OK)
        return 1;                                  /* t->data, t->w, t->h, t->fmt: for
                                                      GX_InitTexObj, after DCFlushRange */
    free(arc);
    return 0;
}
```

[`examples/minimal`](examples/minimal/main.c) is a whole app with a text
console (`make -C sdk/wiifmt/examples/minimal`; it links the library with
the lines above, plus `-lfat` for the SD card and `-lwiiuse -lbte -lm` for
the Wii Remote). It prints the system font's A-button glyph and the keyboard
archive's files from the copies HBC saved.

### What needs AHBPROT

Nothing: wiifmt touches no hardware. Reading the Menu's files from the NAND
is the app's business (HBC copies them to the SD card for you).

## Reference

In `wiifmt.h`'s order. Calls return 0 or more on success and a negative
`WF_E_*` code on failure:

| Code | Meaning |
| --- | --- |
| `WF_E_FORMAT` (-1) | Not this format, or a field out of range. |
| `WF_E_SHORT` (-2) | The data ends before the format says it does, or an offset points outside it. |
| `WF_E_SPACE` (-3) | The output buffer is too small. |
| `WF_E_NOTFOUND` (-4) | No entry with that name or index. |
| `WF_E_MEMORY` (-5) | `malloc` failed (ASH0 only). |

### Compression

| Name | What it does |
| --- | --- |
| `wf_packed(d, n, &size)` | What `d` is packed with (`WF_RAW`, `WF_LZ10`, `WF_LZ11`, `WF_YAZ0`, `WF_HUF8`, `WF_ASH0`) and its unpacked size (0 for raw). LZ77 0x10 and 0x11 with or without the `LZ77` magic, Yaz0, Huffman 0x28 (8-bit symbols), ASH0 (the Wii Menu's `.ash`). The raw LZ and Huffman headers have no magic: those are a guess from the type byte and a size at most 64 times the packed one. |
| `wf_unpack(d, n, out, out_size)` | Unpacks into `out` (at least `size` bytes): the bytes written. A raw file is copied (`WF_E_SPACE` if `out` is smaller). |
| `wf_unpack_as(how, ...)` | The same, told the packing. |

ASH0 takes 18,432 bytes of tables from `malloc` while it unpacks; nothing
else allocates.

### U8 archives

| Name | What it does |
| --- | --- |
| `wf_u8_open(&a, d, n)` | Checks the header and node table. |
| `wf_u8_find(&a, path, &data, &size)` | A file by path (`"arc/blyt/x.brlyt"`; case ignored, a leading `/` or `./` too). One walk of the nodes. |
| `wf_u8_next(&a, &node, &entry)` | Every entry in order, folders before their contents: start with `node = 1`, call until `WF_E_NOTFOUND`. Another error is about that entry only, and `node` has moved past it: `WF_E_SPACE`, its path is over 255 characters or 31 folders (`wf_u8_find` skips such files); `WF_E_SHORT`, its name or data is damaged. |

### Textures

Formats are GX's: `WF_I4` 0, `WF_I8` 1, `WF_IA4` 2, `WF_IA8` 3, `WF_RGB565` 4,
`WF_RGB5A3` 5, `WF_RGBA8` 6, `WF_C4` 8, `WF_C8` 9, `WF_C14X2` 10, `WF_CMPR` 14.
A `wf_tex` holds the size, format, data (GX layout), mipmap levels, wrap and
filter modes and, for C4/C8/C14X2 in a TPL, the palette.

| Name | What it does |
| --- | --- |
| `wf_tex_size(w, h, fmt)` | Bytes of one level, blocks rounded up; 0 for an unknown format or a side outside 1-1024. |
| `wf_tex_rgba(&t, out, out_size)` | Level 0 as RGBA8888, rows top down (`w * h * 4` bytes). I4 and I8 give the intensity in all four bytes, to work as a picture or a mask. CMPR as GX decodes it (below). `WF_E_FORMAT` also for a C4/C8/C14X2 texture with no palette. |
| `wf_tpl_count(d, n)` | Images in a TPL. |
| `wf_tpl_get(d, n, i, &t)` | Image `i` (from 0) of a TPL, with its palette for C4/C8/C14X2. `WF_E_NOTFOUND` past the last. |

### Fonts (BRFNT, BRFNA)

| Name | What it does |
| --- | --- |
| `wf_font_open(&f, d, n)` | Reads the metrics and the sheet layout. `WF_E_FORMAT` if a sheet's `sheet_size` is less than GX's size for it. |
| `wf_font_glyph(&f, code, &found)` | The glyph for a character (Unicode when `encoding` is 1), or the default glyph with `found = 0`. |
| `wf_font_width(&f, glyph, &w)` | Left bearing, inked width and advance. `WF_E_NOTFOUND` when no width block holds the glyph; `w` then has the font's default widths. |
| `wf_font_cell(&f, glyph, &sheet, &x, &y)` | The glyph's sheet and the top-left texel of its `cell_w` x `cell_h` cell, one texel into its block as NW4R's `GetGlyphFromIndex`. |
| `wf_font_sheet(&f, i, &sheet, out, out_size)` | Sheet `i` for GX: a pointer into a BRFNT (`out` unused, may be NULL), or a BRFNA's sheet unpacked into `out` (`sheet_size` bytes). |

[docs/wii-system-font.md](../../docs/wii-system-font.md) describes the
Wii's system font.

### Layouts (BRLYT)

| Name | What it does |
| --- | --- |
| `wf_lyt_open(&l, d, n)` | Finds the sections: the screen size, texture and font names, materials, the first pane. |
| `wf_lyt_texture(&l, i)`, `wf_lyt_font(&l, i)` | Name `i` (`"name.tpl"`, `"name.brfnt"`), or NULL. |
| `wf_lyt_material(&l, i, &m)` | Material `i`: its TEV colours, texture maps with wrap modes, texture SRTs. |
| `wf_lyt_next(&l, &cursor, &pane)` | Every pane in file order, parents first, with its parent's index: start with `cursor.at = 0`, call until `WF_E_NOTFOUND` (the end) or another error (damage: stop there). Groups are skipped; 32 levels of parents are kept. |
| `wf_lyt_find(&l, name, &pane)` | The first pane of that name (case counts). |

### Layout animations (BRLAN)

| Name | What it does |
| --- | --- |
| `wf_anim_open(&a, d, n)` | Reads the `pai1` section: frames (60 a second), loop, textures, entries. |
| `wf_anim_texture(&a, i)` | Texture name `i` (for `RLTP`), or NULL. |
| `wf_anim_entry(&a, i, &e)` | Entry `i`: a pane, or a material when `e.material` is set; its tag and curve counts. |
| `wf_anim_curve(&a, &e, i, &c)` | Curve `i` of an entry, over all its tags: the tag, map index, target, key type and keys. |
| `wf_anim_eval(&c, frame)` | The curve's value at `frame` (0 for a curve with no keys). |

| Tag | Targets |
| --- | --- |
| `RLPA` | 0-2 translate, 3-5 rotate, 6-7 scale, 8-9 size |
| `RLVC` | 0-15 vertex colour (four corners of RGBA), 16 the pane's alpha |
| `RLMC` | material colour: 4-7 the black, 8-11 the white, 12-15 the third (RGBA) |
| `RLTS` | texture SRT of map `index`: 0-1 translate, 2 rotate, 3-4 scale |
| `RLTP` | texture pattern of map `index` |
| `RLVI` | visibility |

Keys are Hermite (frame, value, slope: `WF_KEY_HERMITE`) or step (frame,
16-bit value: `WF_KEY_STEP`). Colours are floats from 0 to 255.

```c
wf_anim a;
wf_anim_ent e;
wf_anim_crv c;
int i, k;

if (wf_anim_open(&a, file, size) == WF_OK)
    for (i = 0; wf_anim_entry(&a, i, &e) == WF_OK; ++i)          /* e.name: the pane */
        for (k = 0; wf_anim_curve(&a, &e, k, &c) == WF_OK; ++k)  /* c.tag, c.target */
            value = wf_anim_eval(&c, 3.0f);                      /* at frame 3 */
```

### BRRES and MDL0

| Name | What it does |
| --- | --- |
| `wf_brres_open(&b, d, n)` | Checks the header and root. |
| `wf_brres_find(&b, folder, name, &sec, &size)` | Entry `name` of `folder` (`"3DModels(NW4R)"`, `"Textures(NW4R)"`, ...); damaged entries are passed over. |
| `wf_brres_count(&b, folder)`, `wf_brres_entry(&b, folder, i, ...)` | Entries of a folder (0 if there is none, `WF_E_SHORT` if its index is damaged) and entry `i`. |
| `wf_tex0(sec, size, &t)` | A TEX0 section as a `wf_tex`, with wrap and filter `GX_REPEAT` and `GX_LINEAR` (the model's material has the real ones). |
| `wf_mdl0_open(&m, sec, size)` | An MDL0 section, versions 8-11. |
| `wf_mdl0_count(&m, kind)` | Entries of a group (`WF_MDL_VERTS`, `WF_MDL_SHAPES`, ...): 0 if it has none, `WF_E_SHORT` if its index is damaged. |
| `wf_mdl0_read_array(&m, kind, i, &a)` | Positions, normals, colours or UVs: data for `GX_SetArray`, count, GX component and type, fraction bits, stride, bounds. |
| `wf_mdl0_read_shape(&m, i, &s)` | A shape: its display list (for `GX_CallDispList`), its vertex-format commands, the arrays it uses, its bone. |
| `wf_mdl0_read_material(&m, i, &mat)` | Texture names and wrap modes, cull mode, translucent or not. |
| `wf_mdl0_draw(&m, &i, &material, &shape, &xlu)` | The draws in order (DrawOpa, then DrawXlu): start with `i = 0`, call until `WF_E_NOTFOUND`. |

### What it changes on the Wii

Nothing. wiifmt reads the buffers it is given and writes only to the
output buffers passed to `wf_unpack`, `wf_tex_rgba` and `wf_font_sheet`.

## Design notes

### In place

Texture data and display lists are already in the layout GX reads, so
wiifmt hands back pointers into your buffer. Load files 32-byte aligned and
`DCFlushRange` them before GX reads. `wf_tex_rgba` is for software drawing
and for the PC.

The handles (`wf_u8`, `wf_lyt`, `wf_font`, ...) and every pointer and name
they hand back point into the buffer you passed, so keep it, unchanged,
while you use them. wiifmt keeps no global state: any thread may call it,
as long as two threads do not write the same handle or output buffer.

### Damaged files

Every offset is checked against the buffer before it is read, in 32-bit
arithmetic: an offset that wraps past 2^32 is checked as it wraps and used
as it wraps (a BRLYT material offset that wrapped read before the buffer
up to 0.1.0, and an MDL0 shape offset 4 GB past it on a 64-bit PC). A
damaged or hostile file gives a `WF_E_*` code, never a read outside.
`tests/host/test_wiifmt.py` builds every format, then cuts and scrambles
each file hundreds of times (unpacking, U8 listing and lookup, TPL, fonts,
BRLYT, BRLAN, TEX0, BRRES and MDL0), under AddressSanitizer where the
compiler has it.

### CMPR is not DXT1

GX's CMPR blocks look like DXT1 but decode differently: with `c0 > c1` the
two colours between are 5/8 + 3/8 blends, not thirds, and with `c0 <= c1`
colour 3 is the average of the two with alpha 0, not transparent black.
wiifmt follows Dolphin's `DecodeDXTBlock` (`DXTBlend`); DXT1's black
showed as dark fringes under `GX_LINEAR`.

### U8 lookups

A U8 node records only its parent's range, so `wf_u8_next` rebuilds the
open folders from node 1 on each call to keep the iterator to one number.
`wf_u8_find` instead walks once with the folders on a stack and compares
the path only for a file of the right name: on a PC, a 900-file archive
shaped like the keyboard's took 150-170 µs per find in 0.1.0 and 13-14 µs
in 0.2.0 (clang -O2; not yet measured on a Wii).

### Animations

Before its first key a curve holds the first value, after its last the
last; one key is a constant. Between two Hermite keys `wf_anim_eval` is the
plain cubic `(2t^3-3t^2+1) v0 + (t^3-2t^2+t) dt s0 + (-2t^3+3t^2) v1 +
(t^3-t^2) dt s1`. The keyboard archive's layouts keep one animation for
every key at once (the QWERTY board's Focus-IN names all 44 keys): a player
picks the entries by pane name. Its files use only `RLPA`, `RLVC`, `RLMC`
and (in the candidate bar) `RLTS`, all Hermite.

### Limits

- Huffman 0x24 (4-bit symbols) is not read: no Wii file found uses it.
- `RLTP` and `RLVI` animation records are read like the others, but the
  Wii Menu's files have none, so they are tested only on built files.
- U8 paths keep 255 characters and 31 folders; BRLYT panes keep 32 levels
  of parents.
- Each `.c` file has its own small byte-order helpers, so a project can
  copy only the formats it needs (with `wiifmt.h`), for libogc or libogc2
  alike.

### Files and tests

| File | What |
| --- | --- |
| `wiifmt.h` | the API |
| `wf_unpack.c`, `wf_u8.c`, `wf_tex.c`, `wf_font.c`, `wf_lyt.c`, `wf_anim.c`, `wf_brres.c` | one format each; each opens with its layout |
| `Makefile` | `libwiifmt.a` |
| `examples/minimal` | the smallest app |

- `tests/host/test_wiifmt.py` (with `wiifmt_host/main.c`) builds files of
  every format in Python and checks the readers against reference formulas
  (GBATEK's compressions, Dolphin's texel expansion and CMPR, NW4R's
  Hermite), then feeds them damaged copies. Set `WIIFMT_SHARED1` to a dump
  of a Wii's `/shared1`, or `WIIFMT_FONT` to its `wbf1.brfna`, to also read
  the Wii's own files (the environment or `~/.wii-tools.env`, see
  `tests/lib/testenv.py`).

### Sources

Written new, from the formats as these describe them:
- GBATEK (LZ77, Huffman) and the Zelda and Mario Kart communities' notes
  (Yaz0, U8, BRRES).
- WiiBrew's pages on U8, TPL and BRLYT.
- BrawlBox's notes on MDL0, as `sdk/mii` already used them for the Mii bodies.
- Garhoogin's ASH tools (MIT) for ASH0.
- Dolphin's texture decoder for CMPR.

Each was checked against the Wii's own files: the same bytes and pixels as
our separate Python readers for the HOME Menu, the wrist-strap screen, the
globe and all 7,361 glyphs of the system font.

### The files

The files belong to Nintendo. Read the user's own copies: HBC's "Save Wii
Menu art" puts them in `sd:/wiimenu`. Never ship them with an app.

## Versions

| Version | HBC | Changes |
| --- | --- | --- |
| 0.2.1 | 1.16.13 | `wf_u8_next` moves past an entry it cannot read, so a loop until `WF_E_NOTFOUND` ends (it stayed on that entry for ever); `wf_mdl0_count` says `WF_E_SHORT` for a damaged index, as `wf_brres_count` does (it was -1); every function's results in the header |
| 0.2.0 | 1.16.5 | Refuses three damaged-file cases that read outside the buffer, decodes CMPR as GX does, unpacks "LZ77" with type 0x11, finds a U8 file in one walk and never under a path missing a folder; this README and `examples/minimal` |
| 0.1.0 | 1.16.2 | First version |

## Licence

Public domain, like the other SDKs here: use it for anything, no credit
needed. The other SDKs and their licences are listed in the
[SDK catalog](../README.md).
