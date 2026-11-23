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

## What it does and does not do

- Shading, the same two TEV stages the Wii uses: `lerp(c0, c1, texture)`
  times the vertex colour times the pane's total alpha.
- Windows (`wnd1`) with one or four frames: the content, the four corners
  from the frame textures, flipped, and the edges stretched from the corners.
- Text: a gradient from the pane's top and bottom colours, the text origin
  and line alignment, `\n`, character and line spacing. Glyph sheets are
  unpacked as they are needed, 16 at a time.
- Not done: animations (BRLAN), the window's 6 and 8 frame modes, masks,
  palette textures, clipping of text to its pane, kerning, wrapping.
