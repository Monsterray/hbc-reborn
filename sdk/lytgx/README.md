# lytgx: draw the Wii's own layouts with GX

lytgx draws an NW4R layout (BRLYT, read by [wiifmt](../wiifmt/README.md))
the way the Wii Menu does, in a rectangle of your GX frame: the pane tree
with its positions, scales and alpha, pictures and 9-patch windows shaded
by their materials, text in the system font, and the layouts' own
animations (BRLAN). [kbdui](../kbdui/README.md) draws the Wii Menu's
keyboard with it. Public domain.

The art and the font belong to Nintendo: read the user's own copies (HBC's
"Save Wii Menu art" puts them in `sd:/wiimenu`), never ship them.

Version 0.11.1 (`LYTGX_VERSION`), with HBC since 1.16.2: 0.11.1 (HBC 1.16.13) draws and measures a glyph that no width block covers with the font's default widths.

## Quick start

`make -C sdk/wiifmt && make -C sdk/lytgx`, then link `-llytgx -lwiifmt`
before libogc. Open a layout from an archive and draw it:

```c
static uint8_t *arc_data;      // the unpacked archive: GX reads its textures in place
wf_u8 arc;
lg_layout board;
uint32_t size;

// raw, n: sd:/wiimenu/keyboard/sofkeybd.ash read whole (it is ASH0-packed)
wf_packed(raw, n, &size);
arc_data = memalign(32, (size + 31) & ~31u);
wf_unpack(raw, n, arc_data, size);
DCFlushRange(arc_data, (size + 31) & ~31u);
wf_u8_open(&arc, arc_data, size);
lg_open(&board, &arc, "fs_VK_ascii_keytop_a", 0);
lg_set_aspect(&board, lg_console_aspect());     // the TV's shape: 4:3 or 16:9
lg_font *font = lg_font_load(wbf1, wbf1_size);  // sd:/wiimenu/font/wbf1.brfna read whole

// Each frame, in your GX frame (here the whole 640 x 480 EFB):
lg_view v = { 0, 0, 640, 480, 1, lg_screen_width(lg_console_aspect()), 456 };
lg_begin(&v);
lg_draw(&board, font);
// then put your own GX state back
```

## Reference

`lytgx.h` is the whole API.

| File | What |
|---|---|
| `lg_tree.c` | the pane tree, world positions, rectangles, overrides. Plain C99, host-tested |
| `lg_anim.c` | animations (BRLAN) played on a layout. Plain C99, host-tested |
| `lg_gx.c` | drawing, libogc: textures from the archive, glyph sheets from the font |

**Panes and overrides.** `lg_find` a pane by name; `lg_hide`, `lg_text`,
`lg_tint`, `lg_material`, `lg_text_scale`, `lg_place`, `lg_scale`, `lg_shift`,
`lg_text_offset`, `lg_repeat` change it on top of the file, and `lg_reset`
clears the overrides (not a place, a shift or a clip).

```c
lg_hide(&board, "N_VK_grid", 1);              // what a layout carries for other languages
lg_text(&board, "T_key_00", "1");             // a key's label
lg_tint(&board, "P_key_00", 0xC0FFFFFF);      // a focus or pressed look
```

**Hit tests.** Hit rectangles are the `bnd1` panes (`B_key_00`...), never
drawn: `lg_hit(lg_find(&board, "B_key_00"), x, y)` with a point in layout
units (origin in the middle, y down). `lg_pane_rect` gives a pane's
rectangle.

**The view.** `lg_view` is the EFB viewport in pixels and the part of the
layout's plane it shows, centred: `win_w` x `win_h` is 608 x 456 at 4:3, and
`lg_screen_width(a)` (832) x 456 at 16:9. `lg_begin` sets the GX state;
`lg_draw` draws every visible pane, `lg_draw_fill` a picture pane over the
whole window, `lg_fill` a flat rectangle.

**Widescreen.** `lg_set_aspect(&l, a)` once after `lg_open`: at 16:9 the
root is stretched 832 / 608 across, and each pane flagged
`LG_PANE_LOCATION_ADJUST` in the file is scaled back, so it keeps its width
on the TV. The world (`lg_pane_rect`, `lg_hit`, `lg_text_caret`) is then in
the screen's units, x -416..416; divide x by `lg_stretch(a)` to get back to
the file's 608-wide plane. `lg_console_aspect` reads the Wii's TV setting.

**Drawing on top and clipping.** A layout draws in file order, then up to
five panes kept in a list, each with its subtree: `lg_draw_last(&l, name)`
puts one at the newest end (a sixth drops the oldest),
`lg_draw_last_clear` empties it. `lg_clip` keeps a pane and its subtree
inside another pane's rectangle on the edges named, with other edges for
its panes drawn last; a pane may clip itself. `lg_draw` turns a clip into
the GX scissor (whole EFB pixels) and leaves the viewport's scissor set.

```c
lg_clip(&strip, "N_prdc_Texts", "N_prdcTextArea", LG_CLIP_X, LG_CLIP_RIGHT);
lg_clip(&box, "T_2l_TextBox", "T_2l_TextBox", LG_CLIP_ALL, LG_CLIP_ALL);
lg_clip(&strip, "N_prdc_Texts", NULL, 0, 0);   // no clip
```

**Animations.** You keep the clock; lytgx evaluates a frame (60 a second):

```c
lg_anim *a = lg_anim_bind(&board, &arc, "fs_VK_ascii_keytop_a_Focus-IN", "P_key_00");
float frame = (now_ms - start_ms) * 60.0f / 1000.0f;
lg_anim_frame(a, frame < lg_anim_frames(a) ? frame : lg_anim_frames(a));   // past the end holds
lg_anim_free(a);          // the pane keeps the last values until another animation or lg_anim_clear
```

- `only` (here `P_key_00`) is the pane, with its material, to play: the
  Wii's files keep one animation for every key of a board, so a key's own
  animation is the same file bound once per key. NULL plays every entry.
  `lg_anim_bind_as` plays one entry on another pane.
- Applied on top of the file: translate, rotate, scale and size (`RLPA`),
  vertex colours and alpha (`RLVC`), the material's black and white
  (`RLMC`) and visibility (`RLVI`). The overrides stay on top.
- Layouts opened `opaque` ignore the file's alpha, except what an animation
  sets.
- `lg_shift(&l, name, dx, dy, fade)` poses a pane (NULL: the root) on top of
  the file and its animations: moved (y up, as in the file) and its alpha
  times `fade`, its subtree with it.

**Text.** `lg_text_advance` gives the pen's advance over one code point in a
text pane, in the pane's units; `lg_text_layout` lays a whole text out
(every line and code point, into an `lg_text_lines` the caller keeps,
`lg_text_lines_free`); `lg_text_caret` gives a caret's rectangle. All three
are plain C on the font as wiifmt reads it (`lg_font_wf`), so a PC test
measures what a frame draws. Bad UTF-8 bytes draw as U+FFFD.

**Without GX.** `lg_visit(&l, fn, ctx)` calls `fn` for each pane `lg_draw`
would draw, in its order and with its clip, so a PC test sees what a frame
shows (kbdui's `kbdui_scene` is built on it). `lg_count` counts the tree's
work (finds, layouts, allocations, animation lookups) and the drawing's
(panes, quads, glyphs, texture lookups and loads, glyph sheets, time base
ticks), which HBC's keyboard test reports per draw (`cost.lg`).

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
- **Widescreen** is NW4R's location adjust as the Menu sets it. On the
  keyboard the flagged panes are the labels, captions and titles, the
  number box and the toolbar's plates; the key plates are not flagged and
  widen.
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
  unpacked as needed, about 16 at a time.
- **Not done:** texture SRT and pattern animations (`RLTS`, `RLTP`, read by
  wiifmt but not played), the window's 6 and 8 frame modes, masks, palette
  textures, kerning, wrapping. NW4R's TextBox does not wrap either; kbdui
  lays its text box out itself (`ku_wrap.c`) and gives lytgx the rows as
  lines.
