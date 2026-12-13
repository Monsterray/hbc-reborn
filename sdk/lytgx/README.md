# lytgx: draw the Wii's own layouts with GX

lytgx draws an NW4R layout (BRLYT, read by [wiifmt](../wiifmt/README.md))
the way the Wii Menu does, in a rectangle of your GX frame: the pane tree
with its positions, scales and alpha, pictures and 9-patch windows shaded
by their materials, text in the system font, and the layouts' own
animations (BRLAN). [kbdui](../kbdui/README.md) draws the Wii Menu's
keyboard with it. Public domain.

The art and the font belong to Nintendo: read the user's own copies (HBC's
"Save Wii Menu art" puts them in `sd:/wiimenu`), never ship them.

Version 0.11.1 (`LYTGX_VERSION`), with HBC since 1.16.2; the changes of each version are under [Versions](#versions).

## Quick start

`make -C sdk/wiifmt && make -C sdk/lytgx`, then link `-llytgx -lwiifmt`
before libogc. Open a layout from an archive, then draw it in each frame:

```c
#include <malloc.h>
#include <gccore.h>
#include "lytgx.h"

static wf_u8 arc;
static lg_layout board;
static lg_font *font;

// art: sd:/wiimenu/keyboard/sofkeybd.ash read whole (ASH0-packed); wbf1:
// sd:/wiimenu/font/wbf1.brfna read whole, kept in place while the font is used.
// 0 when the board is ready.
int board_open(const void *art, size_t art_size, const void *wbf1, size_t wbf1_size)
{
	uint32_t size;
	uint8_t *data;

	if (wf_packed(art, art_size, &size) != WF_ASH0 || !(data = memalign(32, (size + 31) & ~31u)))
		return -1;
	// GX reads the textures in place: keep data until lg_close, and flush it.
	if (wf_unpack(art, art_size, data, size) <= 0 || wf_u8_open(&arc, data, size) != WF_OK ||
			lg_open(&board, &arc, "fs_VK_ascii_keytop_a", 0) != WF_OK) {
		free(data);
		return -1;
	}
	DCFlushRange(data, (size + 31) & ~31u);
	lg_set_aspect(&board, lg_console_aspect());   // the TV's shape: 4:3 or 16:9
	font = lg_font_load(wbf1, wbf1_size);         // NULL: the board draws without text
	lg_text(&board, "T_key_00", "1");             // a key's label
	return 0;
}

// In your GX frame, here the whole 640 x 480 EFB; put your own GX state back after.
void board_draw(void)
{
	lg_view v = { 0, 0, 640, 480, 1, lg_screen_width(board.aspect), LG_SCREEN_H };

	lg_begin(&v);
	lg_draw(&board, font);
}
```

[`examples/minimal`](examples/minimal/main.c) is the whole app: the Wii
Menu's QWERTY board with its labels set in code, the D-pad moving a key in its
focus pose, and a text console message when `sd:/wiimenu` has no art
(`make -C sdk/lytgx/examples/minimal` builds the two libraries first).

## Reference

In `lytgx.h`'s order. `lg_tree.c` (the tree, overrides, text layout) and
`lg_anim.c` (animations) are plain C99 and host-tested
(`tests/host/test_lytgx.py`); `lg_gx.c` (drawing) needs libogc. Functions
that find a pane by name return 0, or -1 when there is no such pane (a NULL
name included); `lg_open` returns wiifmt's `WF_OK` or a `WF_E_*` code.

### Types and constants

| Name | What |
|---|---|
| `LYTGX_VERSION` | this library's version, `"0.11.1"` |
| `lg_rect` | a rectangle `x, y, w, h` in layout units |
| `lg_pane_anim` | what animations set on a pane: 35 slots (translate, rotate, scale, size, alpha, vertex and material colours), a bit per slot in `set`, `vis` -1/0/1 |
| `lg_pane` | a pane as read (`p`, wiifmt's `wf_pane`) with its animated values, world matrix, alpha and every override |
| `LG_PANE_VISIBLE`, `LG_PANE_INFLUENCED_ALPHA`, `LG_PANE_LOCATION_ADJUST` | the file's pane flags (an `lg_pane`'s `p.flags`); the last keeps a pane's width at 16:9 |
| `lg_aspect`: `LG_ASPECT_4X3`, `LG_ASPECT_16X9` | the console's picture shape |
| `LG_DRAW_LAST` | 5: how many panes `lg_draw_last` keeps |
| `lg_layout` | an open layout: the panes in file order (`pane`, `count`), `aspect`, `stretch` and the caches |

### Opening

| Function | What |
|---|---|
| `lg_open(&l, &arc, name, opaque)` | `arc/blyt/NAME.brlyt` from the archive; `opaque` draws it as if its opening animation had run. The layout reads the archive in place until `lg_close` |
| `lg_close(&l)` | frees everything the layout holds and zeroes it; safe after a failed `lg_open` |
| `lg_relayout(&l)` | lays the tree out again after animations changed it (`lg_draw` does it itself; call it before `lg_pane_rect` or `lg_hit` of an animated pane) |

### Widescreen

| Name | What |
|---|---|
| `LG_SCREEN_W_4X3`, `LG_SCREEN_W_16X9`, `LG_SCREEN_H` | the Wii Menu's projections: 608 or 832 wide, 456 high |
| `lg_screen_width(a)` | the projection's width for an aspect |
| `lg_stretch(a)` | the root pane's X scale for it: 1, or 832 / 608 |
| `lg_set_aspect(&l, a)` | the Wii Menu's widescreen rule for the layout (below); 4:3 from `lg_open` |
| `lg_console_aspect()` | the Wii's TV setting (CONF): 16:9 or 4:3. Needs libogc |

At 16:9 the root is stretched 832 / 608 across, and each pane flagged
`LG_PANE_LOCATION_ADJUST` in the file is scaled back, so it keeps its width
on the TV (the keyboard's labels, captions, number box and toolbar plates;
the key plates widen). The world (`lg_pane_rect`, `lg_hit`, `lg_text_caret`)
is then in the screen's units, x -416..416; divide x by `lg_stretch(a)` to
get back to the file's 608-wide plane.

### Panes, shading and textures

| Name | What |
|---|---|
| `lg_find(&l, name)` | the pane called name (the first, if the file reuses one), or NULL |
| `lg_counts`, `lg_count` | calls counted since the start, every layout's together: the tree's (finds, layouts, texts allocated, animation lookups) and the drawing's (panes, quads, glyphs, texture lookups and loads, glyph sheets, time base ticks). A caller may zero it |
| `lg_material_colours(&l, p, mat, c0, c1)` | material `mat`'s black and white (RGBA 0..255) with pane p's animation over them; 0, or -1 for no such material |
| `lg_material_shade(c0, c1, texel)` | TEV stage 0 for one RGBA texel: `lerp(c0, c1, texel)` |
| `lg_text_colours(p, &top, &bottom)` | a text pane's top and bottom colours (RGBA) with its animation's |
| `LG_WINDOW_PIECES`, `lg_wpiece` | at most 13 pieces of a window: a rectangle, uv for its four corners, its material, `content` or frame |
| `lg_window_pieces(&l, p, out, max)` | a window pane's content and frame pieces in drawing order, in the pane's own space; the count, 0 for a damaged or unsupported window |
| `lg_tex(&l, idx)` | texture idx of the layout's list, looked up in the archive once and kept until `lg_close`; NULL when missing |

### Drawing order and clipping

| Name | What |
|---|---|
| `lg_draw_last(&l, name)` | draws the pane and its subtree after the rest (the newest of up to five; a sixth drops the oldest), so a key that grows covers its neighbours |
| `lg_draw_last_clear(&l)` | empties that list |
| `LG_CLIP_LEFT`, `_RIGHT`, `_TOP`, `_BOTTOM`, `_X`, `_Y`, `_ALL` | the edges `lg_clip` cuts on |
| `lg_clip(&l, name, by, edges, last_edges)` | the pane and its subtree drawn only inside pane `by`'s rectangle on `edges`, its panes drawn last on `last_edges`; `by` NULL removes it |
| `lg_box`, `LG_CLIP_OPEN` | where a pane may show: its sides, an open side at +-`LG_CLIP_OPEN` |
| `lg_visit(&l, fn, ctx)` | `fn` for each pane `lg_draw` would draw, in its order, with its clip (NULL for none); bounding panes too. A PC test sees what a frame shows |
| `lg_pane_rect(p)` | the pane's rectangle in the world (its bounds, if rotated) |
| `lg_hit(p, x, y)` | a point (world units) inside the pane |

```c
lg_clip(&strip, "N_prdc_Texts", "N_prdcTextArea", LG_CLIP_X, LG_CLIP_RIGHT);
lg_clip(&box, "T_2l_TextBox", "T_2l_TextBox", LG_CLIP_ALL, LG_CLIP_ALL);   // a pane may clip itself
lg_clip(&strip, "N_prdc_Texts", NULL, 0, 0);                              // no clip
```

Hit rectangles are the `bnd1` panes (`B_key_00`...), never drawn:
`lg_hit(lg_find(&board, "B_key_00"), x, y)` with a point in layout units
(origin in the middle, y down).

### Overrides

On top of the file and its animations, until `lg_reset`:

| Function | What |
|---|---|
| `lg_hide(&l, name, hidden)` | hides the pane and its children |
| `lg_text(&l, name, utf8)` | a text pane's text (UTF-8, copied; NULL refused) |
| `lg_tint(&l, name, rgba)` | a picture's or window's vertex colours times an RGBA colour; a text's colour; 0 for none |
| `lg_material(&l, name, mat)` | a picture or window drawn with material number `mat`, -1 for its own |
| `lg_text_scale(&l, name, s)` | a text drawn at s times the file's size, 0 for the file's |
| `lg_reset(&l)` | every override above cleared (the moves below, clips, the draw-last list and animated values stay) |

### Moves and poses

Not overrides: `lg_reset` leaves them; set them back or reopen the layout.
Positions are in the parent's frame as the file has it (x right, y UP).

| Function | What |
|---|---|
| `lg_place(&l, name, x, y, w)` | the pane's position, and its width when `w > 0` |
| `lg_scale(&l, name, sx, sy)` | the pane's scale as the file stores it |
| `lg_shift(&l, name, dx, dy, fade)` | the pane (NULL: the root) moved by dx, dy from where the file or an animation puts it, its alpha times `fade`; `(0, 0, 1)` takes it away |
| `lg_text_offset(&l, name, dx, dy)` | a text drawn moved in the pane's own units (y down); the caret moves with it |
| `lg_repeat(&l, name, count, dx, dy)` | the pane and its subtree drawn `count` times, each moved by dx, dy from the one before; hit tests see the first |
| `lg_place_box(&l, name, x, y, w, h)` | `lg_place` with a height when `h > 0` |
| `lg_text_center(&l, name)` | a text's lines centred across its box |

### Text

| Name | What |
|---|---|
| `lg_text_codes(p, out, max)` | the pane's text (its own or the override) as UTF-32: the count, at most max, no terminator. Bad UTF-8 bytes come out as U+FFFD |
| `lg_text_advance(f, p, code)` | how far the pen moves over one code point, in the pane's own units: the glyph's advance at the pane's size plus its character spacing |
| `lg_text_lines` | a text laid out: its code points, the pen before each, lines, scale, line feed and top. The caller keeps it |
| `lg_text_layout(f, p, &t)` | lays text pane p out into t (zero t first; its buffers grow and are kept); 0, or -1 |
| `lg_text_lines_free(&t)` | frees t's buffers and zeroes it |
| `lg_text_caret(&l, f, name, pos, &r)` | where a caret before code point `pos` stands, in the world; 0, or -1 |

`f` is the font as wiifmt reads it (`lg_font_wf` of a loaded one, or a PC
test's `wf_font_open`), so a PC test measures what a frame draws. lytgx draws
lines where the text's `\n`s are and wraps nothing: a caller that wraps
measures with these and puts the `\n`s in.

### Animations

| Name | What |
|---|---|
| `lg_anim` | an animation (`arc/anim/NAME.brlan`) bound to a layout |
| `lg_anim_bind(&l, &arc, name, only)` | binds the file's entries to the panes of their names; `only` keeps one pane's (and its material's), NULL every entry. NULL if missing, damaged or nothing matched |
| `lg_anim_bind_as(&l, &arc, name, entry, pane)` | the entries called `entry` played on pane `pane` (one template for every key) |
| `lg_anim_free(a)` | frees the binding; the panes keep its values. NULL is fine |
| `lg_anim_frames(a)` | its length in frames (60 a second), 0 for NULL |
| `lg_anim_frame(a, frame)` | shows frame `frame` (past the end holds the last values) on its panes |
| `lg_anim_clear(&l)` | every animated value back to the file's |

You keep the clock; lytgx evaluates a frame:

```c
lg_anim *a = lg_anim_bind_as(&board, &arc, "fs_VK_ascii_keytop_a_Focus-IN", "P_key_00", "P_key_12");
float frame = (now_ms - start_ms) * 60.0f / 1000.0f;
lg_anim_frame(a, frame < lg_anim_frames(a) ? frame : lg_anim_frames(a));
lg_anim_free(a);   // when it is done: the pane keeps the last values
```

Played: translate, rotate, scale and size (`RLPA`), vertex colours and alpha
(`RLVC`), the material's black and white (`RLMC`) and visibility (`RLVI`).
The overrides stay on top; layouts opened `opaque` ignore the file's alpha,
except what an animation sets.

### Drawing

| Name | What |
|---|---|
| `lg_font` | the system font, loaded |
| `lg_font_load(file, size)` | `wbf1.brfna` (BRFNA or BRFNT) read in place: keep the file until `lg_font_free`. NULL if it does not read |
| `lg_font_free(f)` | frees the font and its glyph sheets, not the file. NULL is fine |
| `lg_font_wf(f)` | the font as wiifmt reads it, for the text functions |
| `lg_view` | the EFB viewport in pixels (`x, y, w, h`, far depth `z`) and the part of the layout's plane it shows, centred (`win_w` x `win_h`: 608 or `lg_screen_width` by 456) |
| `lg_begin(&v)` | GX state for the layouts (projection, blending, no depth test) before a frame's first draw; put your own state back after |
| `lg_draw(&l, font)` | every visible pane in `lg_visit`'s order, a clip as the GX scissor; font NULL draws no text |
| `lg_draw_fill(&l, name)` | picture pane `name` stretched over the whole window (a background) |
| `lg_fill(r, rgba)` | a flat rectangle in layout units |

## Memory and threads

The caller owns the archive (a `memalign(32)`'d, `DCFlushRange`'d copy of
the unpacked `.ash`) and the font file; both stay in place while the layout
and font are used. A layout, an animation and a font take their own memory
with `malloc`, freed by `lg_close`, `lg_anim_free` and `lg_font_free`.
Nothing locks: use lytgx from the thread that draws with GX.

## Design notes

- **Shading** is the Wii's two TEV stages: `lerp(c0, c1, texture)` times the
  vertex colour times the pane's total alpha. Windows (`wnd1`) with one or
  four frames: the content, the corners from the frame textures (flipped),
  the edges stretched. Text: a gradient from the pane's top and bottom
  colours, the origin and line alignment, `\n`, character and line spacing.
- **Drawing on top** is the Menu's `PaneFifo` (wii-ipl
  `tiNw4rManager.h:147-196`): the panes the pointer came to, so a key that
  grows covers its neighbours and the one left stays over them while it
  shrinks. The drawing order is otherwise the file's whatever an animation
  does (translate Z is not depth). **Clipping** follows the candidate
  strip's `UITextArea::Draw` (`tiCandidateBox.cpp:1153-1192`): the words
  inside the text area, the pointed word inside only its right edge.
  `lg_draw` turns a clip into the GX scissor (whole EFB pixels) and leaves
  the viewport's scissor set.
- **Widescreen** is NW4R's location adjust as the Menu sets it
  (`ipl::layout::Object::initLocationAdjust`).
- **Motion in code.** The Menu's keyboard slides each layout 200 units up
  and fades it in as it opens (`textinput`'s memo states): `lg_shift`. The
  input form's scrolling text (`SetCursor(scale, mfScrollY)` under a scissor
  at the text pane) is `lg_text_offset` plus a pane clipped by itself. A
  letter's ruled body, drawn once per row (`memo::InputForm::drawBody`), is
  `lg_repeat`; `lg_pane_rect` and `lg_hit` see the first copy.
- **Cost.** A texture lookup walks the whole archive (about 0.6 ms on a
  Wii), so `lg_tex` and `lg_anim_bind` look each texture and animation file
  up once per layout: window frames that looked theirs up every frame were
  9.3 of the keyboard's 9.7 ms. Setters lay out only the subtree they
  change, and only the entries bound are evaluated. Glyph sheets are
  unpacked as needed, about 16 at a time. HBC's keyboard test reports
  `lg_count` per draw (`cost.lg`).
- **Not done:** texture SRT and pattern animations (`RLTS`, `RLTP`, read by
  wiifmt but not played), the window's 6 and 8 frame modes, masks, palette
  textures, kerning, wrapping. NW4R's TextBox does not wrap either; kbdui
  lays its text box out itself (`ku_wrap.c`) and gives lytgx the rows as
  lines.

## Versions

| Version | HBC | Changes |
|---|---|---|
| 0.11.1 | 1.16.13 | A glyph that no width block covers draws and measures with the font's default widths; `lytgx.h` says who frees what (`lg_close`, `lg_anim_free`, `lg_font_free`, NULL-safe), what `lg_reset` leaves, and that lytgx is for one thread; `examples/minimal`; the README lists every name and its quick start compiles. |
| 0.3.0 - 0.11.0 | 1.16.4 | `lg_shift`, `lg_text_offset`, `lg_repeat` for the Menu's motion, scrolling text box and letters; one text layout (`lg_text_layout`); `lg_tex` and per-layout animation lookups (the keyboard's draw from 9.7 ms down); relayout only when dirty; `lg_count`. |
| 0.1.0 - 0.2.0 | 1.16.2 | The pane tree, pictures, windows and text drawn with GX; animations; the widescreen rule; `lg_visit`; `lg_draw_last` and `lg_clip`. |

## Licence

Public domain: no conditions. Copy, change and ship it in anything.
