# wiifmt: the Wii's own file formats, read in place

A small C library for reading the files the Wii Menu and Nintendo's titles
use, so homebrew can draw with the console's own art. Public domain.
Version 0.1.0.

| Format | Functions | What for |
|---|---|---|
| LZ77 0x10 / 0x11 (with or without `LZ77`), Yaz0, Huffman 0x28, ASH0 | `wf_packed`, `wf_unpack` | every packed file; ASH0 is the Wii Menu's `.ash` |
| U8 archives | `wf_u8_open`, `wf_u8_find`, `wf_u8_next` | `.arc`, `.app` contents, unpacked `.ash` |
| TPL and every GX texture format | `wf_tpl_get`, `wf_tex_size`, `wf_tex_rgba` | textures, for GX or decoded to RGBA |
| NW4R fonts, BRFNT and BRFNA | `wf_font_open`, `wf_font_glyph`, `wf_font_width`, `wf_font_cell`, `wf_font_sheet` | the system font ([docs/wii-system-font.md](../../docs/wii-system-font.md)) |
| NW4R layouts, BRLYT | `wf_lyt_open`, `wf_lyt_next`, `wf_lyt_find`, `wf_lyt_material`, `wf_lyt_texture` | the HOME Menu, the keyboard, banners |
| NW4R layout animations, BRLAN | `wf_anim_open`, `wf_anim_entry`, `wf_anim_curve`, `wf_anim_eval`, `wf_anim_texture` | what the Wii Menu plays on its panes: focus, pressed, open, close |
| BRRES with TEX0 and MDL0 | `wf_brres_open`, `wf_brres_find`, `wf_tex0`, `wf_mdl0_*` | models: arrays, shapes, materials, draw order |

## How it works

You load a file into memory; the library reads it there and gives you
pointers into it. Nothing is copied or allocated, except that ASH0 takes
10 KB of tables from `malloc` while it unpacks. Texture data and display
lists are already in the layout GX reads: give them to `GX_InitTexObj` and
`GX_CallDispList` from 32-byte-aligned memory after `DCFlushRange`.
`wf_tex_rgba` decodes any texture to RGBA for software drawing.

Every offset in a file is checked before it is read. A damaged or hostile
file gives a `WF_E_*` error, never a read outside the buffer; the host tests
feed every reader hundreds of cut and scrambled files.

```c
#include "wiifmt.h"

/* The system font, as HBC saves it (HOME > HBC > Save Wii Menu art). */
wf_font font;
int found, glyph, sheet, x, y;

if (wf_font_open(&font, data, size) == WF_OK) {
	glyph = wf_font_glyph(&font, 0xE042, &found);   /* the Wii Remote's A button */
	wf_font_cell(&font, glyph, &sheet, &x, &y);
}
```

```c
/* A texture inside an LZ77-packed archive (file, file_size: loaded by you). */
uint32_t size;
uint8_t *arc;
const uint8_t *tpl;
uint32_t tpl_size;
wf_u8 a;
wf_tex t;

wf_packed(file, file_size, &size);                 /* the unpacked size */
arc = memalign(32, size);
if (wf_unpack(file, file_size, arc, size) >= 0 && wf_u8_open(&a, arc, size) == WF_OK &&
		wf_u8_find(&a, "arc/timg/th_homeBtnImg_a.tpl", &tpl, &tpl_size) == WF_OK &&
		wf_tpl_get(tpl, tpl_size, 0, &t) == WF_OK) {
	/* t.data, t.w, t.h, t.fmt: ready for GX_InitTexObj */
}
```

## Animations (BRLAN)

A BRLAN is one `pai1` section: a frame count (the Wii plays 60 frames a
second), a list of entries (a pane, or a material when its flag is set) and
for each entry its tags, each with its curves:

| Tag | Targets |
|---|---|
| `RLPA` | 0-2 translate, 3-5 rotate, 6-7 scale, 8-9 size |
| `RLVC` | 0-15 vertex colour (four corners of RGBA), 16 the pane's alpha |
| `RLMC` | material colour: 4-7 the black, 8-11 the white, 12-15 the third (RGBA) |
| `RLTS` | texture SRT of map `index`: 0-1 translate, 2 rotate, 3-4 scale |
| `RLTP` | texture pattern of map `index` |
| `RLVI` | visibility |

A curve has Hermite keys (frame, value, slope: type 0x200) or step keys
(frame, 16-bit value: 0x100). Before its first key a curve holds the first
value and after its last the last one; one key is a constant. Colours are
floats from 0 to 255. Every key file of the Wii Menu's keyboard uses only
`RLPA`, `RLVC`, `RLMC` and (in the candidate bar) `RLTS`, all Hermite. The
layouts of that archive keep one animation for every key at once (the
Focus-IN of the QWERTY board names all 44 keys): a player picks the entries
by pane name. `RLTS`, `RLTP` and `RLVI` records are read like the others;
the Menu's files have no `RLTP` or `RLVI`, so those two are untested on real
files. `wf_anim_eval` is a plain cubic Hermite spline between two keys:
`(2t^3-3t^2+1) v0 + (t^3-2t^2+t) dt s0 + (-2t^3+3t^2) v1 + (t^3-t^2) dt s1`.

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

## Building

`make -C sdk/wiifmt` builds `libwiifmt.a` with devkitPPC. The sources are
plain C99 with no libogc, so you can also copy them into a project, for
libogc or libogc2 alike. `tests/host/test_wiifmt.py` builds them on a PC.

## The files

The files belong to Nintendo. Read the user's own copies: HBC's "Save Wii
Menu art" puts them in `sd:/wiimenu`. Never ship them with an app.

## Sources

Written new, from the formats as these describe them:
- GBATEK (LZ77, Huffman) and the Zelda and Mario Kart communities' notes
  (Yaz0, U8, BRRES).
- WiiBrew's pages on U8, TPL and BRLYT.
- BrawlBox's notes on MDL0, as `sdk/mii` already used them for the Mii bodies.
- Garhoogin's ASH tools (MIT) for ASH0.

Each was checked against the Wii's own files: the same bytes and pixels as
our separate Python readers for the HOME Menu, the wrist-strap screen, the
globe and all 7,361 glyphs of the system font.

## Licence

Public domain, like the other SDKs here: use it for anything, no credit
needed.
