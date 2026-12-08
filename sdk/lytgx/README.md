# lytgx: draw the Wii's own layouts with GX

`sdk/wiifmt` reads an NW4R layout (BRLYT); lytgx draws it the way the Wii
Menu does, in a rectangle of your frame: the pane tree with its positions,
scales and alpha, pictures and 9-patch windows shaded by their materials,
and text in the system font. HBC's keyboard test (HOME > HBC > Keyboard
test) uses it with the Wii Menu's own software keyboard layouts
(`sofkeybd.ash`).

Public domain, like the other SDK libraries. The art and the font belong to
Nintendo: read the user's own copies (HBC's "Save Wii Menu art" puts them in
`sd:/wiimenu`), never ship them.

| File | What |
|---|---|
| `lytgx.h` | the whole API |
| `lg_tree.c` | pane tree, world positions, rectangles, overrides. Pure C99, host-tested |
| `lg_anim.c` | animations (BRLAN) played on a layout. Pure C99, host-tested |
| `lg_gx.c` | drawing, libogc. Textures from the archive, glyph sheets from the font |

## Use

```c
wf_u8 arc;                       // the unpacked sofkeybd.ash, in memalign(32)'d, flushed memory
lg_layout bg, board;
lg_open(&bg, &arc, "fs_VK_bg_a", 0);
lg_open(&board, &arc, "fs_VK_ascii_keytop_a", 0);
lg_font *font = lg_font_load(wbf1, wbf1_size);

lg_hide(&board, "N_VK_grid", 1);              // what a layout carries for other languages
lg_text(&board, "T_key_00", "1");             // the key's label
lg_tint(&board, "P_key_00", 0xC0FFFFFF);      // a focus or pressed look

lg_view v = { r->x, r->y, r->w, r->h, r->z_far, 608, 456 };
lg_begin(&v);
lg_draw_fill(&bg, "BC_white");
lg_draw(&board, font);
// then put your own GX state back
```

Hit rectangles are the `bnd1` panes (`B_key_00`...): they are never drawn;
`lg_find` then `lg_hit(pane, x, y)` with a point in layout units (origin in
the middle, y down).

`lg_visit(&board, fn, ctx)` calls `fn` for each pane `lg_draw` would draw,
in its order and with its clip, without GX: a PC test sees what a frame
shows (sdk/kbdui's `kbdui_scene` is built on it).

## Drawing on top, and clipping

The Wii Menu draws a layout in file order, then up to five panes it keeps in
a list (`PaneFifo`, wii-ipl `tiNw4rManager.h:147-196`), each with its
subtree: the panes the pointer came to, so a key that grows covers its
neighbours and the one left before stays over them while it shrinks.

```c
lg_draw_last(&board, "P_key_11");    // to the newest end; a sixth drops the oldest
lg_draw_last_clear(&board);          // all back in file order (lg_reset keeps the list)
```

A pane in the list is drawn with its parents' position, scale and alpha,
when it and its parents are shown.

`lg_clip` keeps a pane and its subtree inside another pane's rectangle, on
the edges you name, with other edges for its panes drawn last. The Menu's
candidate strip (`UITextArea::Draw`, `tiCandidateBox.cpp:1153-1192`) is the
model: the words inside the text area across, the pointed word, drawn last,
inside only its right edge. A pane may clip itself (kbdui's text box: the
text pane cut by its own rectangle).

```c
lg_clip(&strip, "N_prdc_Texts", "N_prdcTextArea", LG_CLIP_X, LG_CLIP_RIGHT);
lg_clip(&strip, "N_prdc_Texts", NULL, 0, 0);   // no clip
lg_clip(&box, "T_2l_TextBox", "T_2l_TextBox", LG_CLIP_ALL, LG_CLIP_ALL);
```

`lg_draw` turns a clip into the GX scissor (whole EFB pixels inside the
viewport) and leaves the viewport's scissor set after. Clips nest; like
`lg_place`, `lg_reset` does not undo one.

## Widescreen

The Wii Menu draws a 608-wide layout over the whole picture at 4:3 and at
16:9, with one rule (NW4R's location adjust, as the Menu sets it): at 16:9
the root pane is stretched 832 / 608 across, and each pane that carries
`LG_PANE_LOCATION_ADJUST` in the file is scaled back by the inverse, so it
and everything under it keep their width on the TV. On the keyboard those
are the labels, captions and titles, the number box and the toolbar's
plates; the key plates are not flagged and widen.

```c
lg_aspect a = lg_console_aspect();            // the Wii's TV setting (CONF), 4:3 or 16:9
lg_set_aspect(&board, a);                     // once, after lg_open; 4:3 is the file as it is
lg_view v = { r->x, r->y, r->w, r->h, r->z_far, lg_screen_width(a), 456 };   // 608 or 832
```

After `lg_set_aspect` the world (`lg_pane_rect`, `lg_hit`, `lg_text_caret`)
is in the screen's units, x -416..416 at 16:9; divide x by `lg_stretch(a)`
to put a point back in the file's 608-wide plane (sdk/kbdui keeps its API
there that way). `tests/host/lytgx_host` takes `--16x9`.

## Animations

The layouts' own BRLAN files (`arc/anim/*.brlan`, read by `sdk/wiifmt`) make
the keys pop when focused, sink when pressed, and open the symbols window.
You keep the clock; lytgx evaluates a frame (the Wii plays 60 a second):

```c
lg_anim *a = lg_anim_bind(&board, &arc, "fs_VK_ascii_keytop_a_Focus-IN", "P_key_00");
float frame = (now_ms - start_ms) * 60.0f / 1000.0f;
lg_anim_frame(a, frame < lg_anim_frames(a) ? frame : lg_anim_frames(a));   // past the end holds
// ... lg_draw lays the tree out again by itself
lg_anim_free(a);          // the pane keeps the last values until another animation or lg_anim_clear
```

- The Wii Menu's keyboard files keep one animation for all the keys of a
  board (the Focus-IN of the QWERTY board has an entry for each of its 44
  keys, the Pushed of the whole board for each key too). The Menu runs it on
  the key's own group of panes. Here `only` is the pane (and its material)
  to keep: a key's own animation is the same file bound once per key. With
  `only` NULL every entry plays (the symbols window opening).
- What is applied, on top of the file's values: translate, rotate, scale and
  size (`RLPA`), vertex colours and alpha (`RLVC`), the black and white
  material colours (`RLMC`) and visibility (`RLVI`). Texture SRT and pattern
  curves (`RLTS`, `RLTP`) are read by wiifmt but not played. The overrides
  (`lg_tint`, `lg_hide`, `lg_material`) stay on top of an animation.
- The drawing order is the file's whatever an animation does (translate Z
  is not depth): a pane drawn on top is the caller's choice,
  `lg_draw_last`, as in the Menu.
- Layouts opened `opaque` ignore the file's alpha, except what an animation
  sets: the symbols window's alpha comes from its opening animation.
- Cost: only the entries bound are evaluated, and only when you call
  `lg_anim_frame`. `lg_anim_clear` drops every animated value of a layout.

Some of the Menu's motion is code, not a file: its keyboard slides each
layout 200 units up and fades it in as it opens (`textinput`'s memo states).
`lg_shift` is that pose on top of the file and its animations:

```c
lg_shift(&board, NULL, 0, -200 * (1 - v), v);   // the root (NULL), y up as in the file; alpha times v
lg_shift(&board, NULL, 0, 0, 1);                // back to the file's
```

The pane's subtree moves with it and takes the fade as it takes the pane's
alpha. Like `lg_place`, `lg_reset` leaves it; the same values again cost
nothing (lytgx 0.3.0).

## What it does and does not do

- Shading, the same two TEV stages the Wii uses: `lerp(c0, c1, texture)`
  times the vertex colour times the pane's total alpha.
- Windows (`wnd1`) with one or four frames: the content, the four corners
  from the frame textures, flipped, and the edges stretched from the corners.
- Text: a gradient from the pane's top and bottom colours, the text origin
  and line alignment, `\n`, character and line spacing. Glyph sheets are
  unpacked as they are needed, 16 at a time.
- Measuring text the way it is drawn: `lg_text_advance` (lytgx 0.4.0) gives
  the pen's advance over one code point in a text pane, in the pane's own
  units, from the font as wiifmt reads it (`lg_font_wf`). It is pure C, so a
  PC test measures what a frame draws.
- A text moved inside its pane: `lg_text_offset` (lytgx 0.5.0) moves the
  pen's start by (dx, dy) in the pane's own units, y down, for `lg_draw` and
  `lg_text_caret`; the pane's rectangle stays. With `lg_clip` of the pane by
  itself that is a scrolling text box, as the Menu's input form draws one
  (`SetCursor(scale, mfScrollY)` under a scissor at the text pane): kbdui's
  text box moves its rows up by the scroll and the pen one unit in.
- A pane drawn several times: `lg_repeat` (lytgx 0.6.0) visits a pane and
  its subtree `count` times, each copy moved by a step in its parent's frame
  (y up), as the Menu draws a letter's ruled body once per row
  (`memo::InputForm::drawBody`); `lg_pane_rect` and `lg_hit` see the first.
- Textures looked up once: `lg_tex` (lytgx 0.8.0) finds a texture of the
  layout's list in the archive the first time it is asked for and keeps it
  until `lg_close`; the drawing and `lg_window_pieces` take theirs from it.
  A lookup walks the whole archive (about 0.6 ms on a Wii): window frames
  that looked theirs up every frame were 9.3 of the keyboard's 9.7 ms.
  Animation files too (lytgx 0.9.0): `lg_anim_bind` looks each file up
  once per layout (and archive), so binding it again, as kbdui does on
  every focus move, makes no walk.
- One text layout (lytgx 0.10.0): `lg_text_layout` lays a text pane out in
  a font, pure C, into an `lg_text_lines` the caller keeps (its buffers
  grow; `lg_text_lines_free`): every line and code point, no 32-line or
  512-character cap. The drawing and `lg_text_caret`, which now takes the
  font as wiifmt reads it (`lg_font_wf`), both walk it, so a PC test sees
  the caret a frame draws. `lg_font_width` is gone (`lg_text_advance`
  measures). `lg_place_box`, `lg_scale` and `lg_shift` lay out again only
  the pane's subtree, at once, not the whole tree at the next draw; and
  `lg_anim_skip` is gone.
- UTF-8 (lytgx 0.11.0): a text's bad bytes draw as U+FFFD; valid UTF-8
  decodes as sdk/kbd's strict `kbd_utf8_get` does. The codec is lytgx's own
  now: `lg_utf8_get` and `lg_utf8_put` are gone (kbd's encodes).
- Counting: `lg_count` counts `lg_find`, `lg_relayout`, `lg_text`'s
  allocations and `lg_anim_bind`'s archive lookups (`anim_finds`) (host
  tests), and the drawing's work (panes, quads, glyphs,
  material reads, texture lookups and loads, glyph sheets, time base ticks
  in pictures, windows and texts), which HBC's keyboard test reports per
  draw in its status (`cost.lg`).
- Not done: texture animations, the window's 6 and 8 frame modes, masks,
  palette textures, kerning, wrapping. NW4R's TextBox does not wrap
  either; the Wii Menu's keyboard lays its text box out itself
  (`textinput::inputform::Base::doWordWrap`), and kbdui does the same
  (its `ku_wrap.c`), measuring with `lg_text_advance` and giving lytgx the
  rows as lines.
