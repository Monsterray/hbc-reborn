/*
 * lytgx.h - draw the Wii's own layouts (NW4R BRLYT) with GX. Public domain.
 *
 * sdk/wiifmt reads a layout; this puts it on the screen the way the Wii
 * Menu does: the pane tree with its positions, scales and alpha, the pictures
 * and 9-patch windows shaded by their materials' TEV colours (the Wii's own
 * way: lerp(c0, c1, texture) times the vertex colour times the pane's
 * alpha), and text in the system font (wbf1.brfna), with its gradient.
 *
 *   lg_tree.c   the pane tree: world positions, alpha, rectangles, overrides.
 *               Pure C99 without libogc, so it is tested on a PC
 *               (tests/host/test_lytgx.py).
 *   lg_gx.c     drawing, with libogc: textures from the archive, glyph
 *               sheets from the font, quads.
 *
 * Coordinates are the layout's: the origin in the middle, x to the right,
 * and (unlike the file, which has y up) y DOWN; a 608x456 layout spans
 * -304..304 by -228..228. A pane's world rectangle (lg_pane_rect) is in the
 * same units; so are the hit tests.
 *
 * The caller owns the buffers: the archive (wf_u8 over a memalign(32)'d,
 * DCFlushRange'd copy of the unpacked .ash) and the font file stay in place
 * as long as the layout and font are used. Nothing here animates: the
 * animations (BRLAN) are not read; what a key does when pressed or focused
 * is a tint (lg_tint) or a swap of material (lg_material) from the caller.
 *
 * Per-layout overrides (lg_hide, lg_text, lg_tint, lg_material) stay until
 * lg_reset. README.md has the whole picture; the files belong to Nintendo,
 * and HBC's "Save Wii Menu art" puts the user's own copies on the card.
 */

#ifndef LYTGX_H
#define LYTGX_H

#include <stddef.h>
#include <stdint.h>

#include "../wiifmt/wiifmt.h"

#ifdef __cplusplus
extern "C" {
#endif

#define LYTGX_VERSION "0.1.0"

/* A rectangle in layout units. */
typedef struct {
	float x, y, w, h;
} lg_rect;

typedef struct {
	wf_pane p;               /* as read (name, kind, material, text, ...) */
	float m[6];              /* local -> world: X = m0*x + m1*y + m2, Y = m3*x + m4*y + m5 */
	float alpha;             /* 0..1 with every parent's */
	uint8_t hide;            /* lg_hide */
	uint32_t tint;           /* lg_tint (RGBA multiplier), 0 for none */
	int material;            /* lg_material, -1 for the file's */
	char *text;              /* lg_text (UTF-8), NULL for the file's */
	float tscale;            /* lg_text_scale, 0 for the file's size */
} lg_pane;

typedef struct {
	wf_lyt lyt;
	const wf_u8 *arc;        /* where the textures are: arc/timg/NAME.tpl */
	lg_pane *pane;           /* in file order: a parent before its children */
	int count;
	int opaque;              /* see lg_open */
	void *gx;                /* lg_gx.c's texture cache */
} lg_layout;

/* ---- The tree (lg_tree.c) ----------------------------------------------- */

/* arc/blyt/NAME.brlyt from the archive. opaque: draw it as if its opening
 * animation had run (every pane's alpha 255, vertex colours of 0 white); the
 * Wii Menu fades in some layouts that way (the symbols window). Returns
 * WF_OK or a WF_E_* code; the layout is empty then. */
int lg_open(lg_layout *l, const wf_u8 *arc, const char *name, int opaque);
void lg_close(lg_layout *l);

/* The pane called name (the first, if the file reuses one), or NULL. */
lg_pane *lg_find(const lg_layout *l, const char *name);

/* The pane's rectangle in the world (the bounds, if it is rotated). */
lg_rect lg_pane_rect(const lg_pane *p);

/* A point (layout units) inside the pane. */
int lg_hit(const lg_pane *p, float x, float y);

/* Overrides. Each returns 0, or -1 if there is no such pane. lg_hide hides
 * the pane and its children. lg_text replaces a text pane's text (UTF-8; it
 * is copied, and only when it differs). lg_tint multiplies a picture's
 * vertex colours (and a window's) by an RGBA colour, 0 for none; on a text
 * it replaces the colour (the Wii colours some texts in code). lg_material draws a picture or window with material number mat
 * (pane->p.material of another pane, for instance), -1 for its own. */
int lg_hide(lg_layout *l, const char *name, int hidden);
int lg_text(lg_layout *l, const char *name, const char *utf8);
int lg_tint(lg_layout *l, const char *name, uint32_t rgba);
int lg_material(lg_layout *l, const char *name, int mat);
/* A text drawn at s times the file's font size (the Wii shrinks a key's two
 * lines in code), 0 for the file's. */
int lg_text_scale(lg_layout *l, const char *name, float s);
void lg_reset(lg_layout *l);   /* every override cleared */

/* Moves a pane: its position in its parent's frame as the file has it (x to
 * the right, y UP), and its width when w > 0; its children follow. Not an
 * override: lg_reset does not undo it, so move the pane back or reopen. */
int lg_place(lg_layout *l, const char *name, float x, float y, float w);

/* The pane's text as UTF-32, its own or the override: the count (at most
 * max), the end of the string not stored. */
int lg_text_codes(const lg_pane *p, uint32_t *out, int max);

/* UTF-8 <-> code points; bad bytes decode as U+FFFD. Returns the bytes used
 * (decode) or written, without a terminator (encode). */
int lg_utf8_get(const char *s, uint32_t *code);
int lg_utf8_put(uint32_t code, char *out);

/* ---- Drawing (lg_gx.c) ------------------------------------------------- */

typedef struct lg_font lg_font;

/* The system font (wbf1.brfna, BRFNA or BRFNT) in place; its glyph sheets
 * are unpacked as they are needed, about 16 at a time, 64 KiB each. */
lg_font *lg_font_load(const void *file, size_t size);
void lg_font_free(lg_font *f);

/* The width of utf8 on one line, in layout units, at scale sx. */
float lg_font_width(lg_font *f, const char *utf8, float sx, float char_space);

/* Where on the screen the layout goes: the EFB viewport (pixels) and the
 * part of the layout's plane it shows, centred on its middle (so a 608x456
 * layout in a 4:3 viewport has win_w 608, win_h 456; widen win_w for a wider
 * viewport and the layout sits in the middle of it). z is the viewport's
 * far depth. */
typedef struct {
	float x, y, w, h, z;
	float win_w, win_h;
} lg_view;

/* GX state for the layouts: projection, blending, no depth test. Call before
 * the first draw of a frame; the caller puts its own state back
 * (HBC: gfx_restore). */
void lg_begin(const lg_view *v);

/* Draws every visible pane. font may be NULL (no text). */
void lg_draw(lg_layout *l, lg_font *font);

/* The picture pane `name` stretched over the whole window (a background). */
void lg_draw_fill(lg_layout *l, const char *name);

/* A flat rectangle in layout units, RGBA. */
void lg_fill(lg_rect r, uint32_t rgba);

#ifdef __cplusplus
}
#endif

#endif
