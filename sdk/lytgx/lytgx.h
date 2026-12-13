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
 * same units; so are the hit tests. On a 16:9 console the Wii Menu widens
 * that plane (lg_set_aspect): the world is then the 16:9 screen's units.
 *
 * The caller owns the buffers: the archive (wf_u8 over a memalign(32)'d,
 * DCFlushRange'd copy of the unpacked .ash) and the font file stay in place
 * as long as the layout and font are used. Animations (BRLAN, lg_anim.c)
 * are played by the caller's clock: lg_anim_bind, then lg_anim_frame with the
 * frame to show (60 a second); a tint (lg_tint) or a swap of material
 * (lg_material) from the caller is the fallback for a pane with none.
 *
 * Per-layout overrides (lg_hide, lg_text, lg_tint, lg_material) stay until
 * lg_reset. README.md has the whole picture; the files belong to Nintendo,
 * and HBC's "Save Wii Menu art" puts the user's own copies on the card.
 *
 * Memory: a layout, an animation and a font take their own memory with
 * malloc (the panes, override texts, the texture and animation caches, glyph
 * sheets), freed by lg_close, lg_anim_free and lg_font_free. Threads: none of
 * it locks (lg_count and a font's sheet cache are shared), so use lytgx from
 * one thread, the one that draws with GX.
 */

#ifndef LYTGX_H
#define LYTGX_H

#include <stddef.h>
#include <stdint.h>

#include "../wiifmt/wiifmt.h"

#ifdef __cplusplus
extern "C" {
#endif

#define LYTGX_VERSION "0.11.1"

/* A rectangle in layout units. */
typedef struct {
	float x, y, w, h;
} lg_rect;

/* What animations set on a pane (lg_anim_frame): slots 0-9 translate xyz,
 * rotate xyz, scale xy, size wh; 10 alpha (0-255); 11-26 vertex colours
 * (top-left RGBA, top-right, bottom-left, bottom-right); 27-34 material
 * colours (black, white; RGBA). Bit n of `set` says slot n holds a value;
 * vis is -1 (not animated), 0 or 1. */
typedef struct {
	uint64_t set;
	float v[35];
	int8_t vis;
} lg_pane_anim;

typedef struct {
	wf_pane p;               /* as read (name, kind, material, text, ...) */
	lg_pane_anim *an;        /* NULL until an animation touches the pane */
	float size[2];           /* p.size, or the animation's */
	uint32_t vtx[4];         /* p.vtx_color with the animation's */
	float m[6];             /* local -> world: X = m0*x + m1*y + m2, Y = m3*x + m4*y + m5 */
	float alpha;             /* 0..1 with every parent's */
	uint8_t hide;            /* lg_hide */
	uint32_t tint;           /* lg_tint (RGBA multiplier), 0 for none */
	int material;            /* lg_material, -1 for the file's */
	char *text;              /* lg_text (UTF-8), NULL for the file's */
	float tscale;            /* lg_text_scale, 0 for the file's size */
	int clip_by;             /* lg_clip: the pane whose rectangle clips this subtree, -1 for none */
	uint8_t clip_edges;      /* lg_clip's LG_CLIP_* edges, and those for its panes drawn last */
	uint8_t clip_last;
	float shift[2];          /* lg_shift: added to the position (file units, y up) */
	float fade;              /* lg_shift: the pane's alpha times this, 1 from lg_open */
	float text_off[2];       /* lg_text_offset: the text's pen start moved (the pane's own units, y down) */
	uint16_t rep;            /* lg_repeat: how many times the subtree is drawn, 0 or 1 for once */
	float rep_step[2];       /* lg_repeat: each copy's move from the one before (file units, y up) */
} lg_pane;

/* A pane's flags as NW4R stores them (pan1's first byte; nw4r::lyt::Pane's
 * BIT_VISIBLE, BIT_INFLUENCED_ALPHA, BIT_LOCATION_ADJUST). */
#define LG_PANE_VISIBLE 0x01
#define LG_PANE_INFLUENCED_ALPHA 0x02
#define LG_PANE_LOCATION_ADJUST 0x04   /* keeps its width on a 16:9 screen: lg_set_aspect */

/* The console's picture shape (the Wii's settings, SYSCONF IPL.AR). */
typedef enum {
	LG_ASPECT_4X3,
	LG_ASPECT_16X9
} lg_aspect;

/* How many panes a layout draws last (lg_draw_last): the Wii Menu's PaneFifo. */
#define LG_DRAW_LAST 5

typedef struct {
	wf_lyt lyt;
	const wf_u8 *arc;        /* where the textures are: arc/timg/NAME.tpl */
	lg_pane *pane;           /* in file order: a parent before its children */
	int count;
	int opaque;              /* see lg_open */
	int dirty;               /* animations changed the tree: lg_draw lays it out again */
	lg_aspect aspect;        /* lg_set_aspect; 4:3 from lg_open */
	float stretch;           /* the root pane's X scale for it: lg_stretch(aspect) */
	int last[LG_DRAW_LAST];  /* lg_draw_last: pane indices, the oldest first */
	int lasts;
	void *tex;               /* lg_tex's cache */
	void *anims;             /* lg_anim_bind's archive lookups */
	int anims_n;
} lg_layout;

/* ---- The tree (lg_tree.c) ----------------------------------------------- */

/* arc/blyt/NAME.brlyt from the archive. opaque: draw it as if its opening
 * animation had run (every pane's alpha 255, vertex colours of 0 white); the
 * Wii Menu fades in some layouts that way (the symbols window). Returns
 * WF_OK or a WF_E_* code; the layout is empty then. The layout keeps arc
 * (and reads the archive's data in place) until lg_close. */
int lg_open(lg_layout *l, const wf_u8 *arc, const char *name, int opaque);
/* Frees everything the layout holds (overrides, animated values, the texture
 * and animation caches) and zeroes it; the archive stays the caller's. Safe on
 * a layout whose lg_open failed, or one closed already. Free its animations
 * (lg_anim_free) too: they must not be played after this. */
void lg_close(lg_layout *l);

/* Lays the tree out again after animations changed it (lg_draw does it when
 * needed; call it before reading lg_pane_rect or lg_hit of an animated pane). */
void lg_relayout(lg_layout *l);

/* ---- Widescreen: NW4R's location adjust, as the Wii Menu sets it ---------- */

/* The Wii Menu draws its layouts in one of two projections (the same in
 * textinput::util and ipl::System, getProjectionRect4x3 / 16x9): x -304..304
 * or -416..416, y -228..228 in both. Either fills the whole picture. */
#define LG_SCREEN_W_4X3 608.0f
#define LG_SCREEN_W_16X9 832.0f
#define LG_SCREEN_H 456.0f

/* The projection's width for an aspect, and the root pane's X scale that
 * fills it with a 608-wide layout: 1, or 832 / 608 (about 1.368). */
float lg_screen_width(lg_aspect a);
float lg_stretch(lg_aspect a);

/* The Wii Menu's widescreen rule (ipl::layout::Object::initLocationAdjust,
 * textinput's Layout::setRootPaneScaleFor16x9 / 4x3). For 16:9 the root pane
 * is scaled lg_stretch across, so the layout fills the wider projection, and
 * the panes that carry LG_PANE_LOCATION_ADJUST are scaled back by its
 * inverse (nw4r::lyt::Pane::CalculateMtx multiplies such a pane's own scale
 * by DrawInfo's location adjust scale). Positions stretch with the screen;
 * a flagged pane and everything under it keep the width the file gives them
 * in screen units. So against the 608-wide plane stretched over the picture,
 * a flagged pane is 608 / 832 (about 0.73) as wide as the file has it: on the
 * keyboard the labels, captions and titles, the number box and the
 * toolbar's plates. The TV stretches the picture back, so these keep their
 * shape on a 16:9 TV while the key plates widen. A nested flagged pane is
 * scaled again, as in NW4R. 4:3 is the file as it is (scale 1).
 *
 * The world (lg_pane_rect, lg_hit, lg_text_caret) is then in the screen's
 * units: x -416..416 for 16:9. Draw with lg_view.win_w = lg_screen_width. */
void lg_set_aspect(lg_layout *l, lg_aspect a);

/* The console's aspect from its settings (CONF, after libogc's CONF_Init):
 * 16:9 when the Wii is set to widescreen, else 4:3. lg_gx.c, libogc. */
lg_aspect lg_console_aspect(void);

/* The pane called name (the first, if the file reuses one), or NULL (a NULL
 * name too: every setter by name below then refuses with -1). */
lg_pane *lg_find(const lg_layout *l, const char *name);

/* Calls counted since the start, every layout's together, for a host test's
 * per-frame figures (tests/host/test_kbdui.py's cost): lg_find, lg_relayout,
 * and texts lg_text allocated. A caller may zero it. The rest is the drawing's
 * (lg_gx.c, so the Wii's: kbdtest's status `cost`): panes lg_visit handed to
 * it, those drawn, quads, glyphs, material reads, texture lookups in the
 * archive, GX texture loads, glyph sheets unpacked, and the time base's ticks
 * in pictures, windows and texts. anim_finds: animation files lg_anim_bind
 * looked up in the archive (once per layout and file). */
typedef struct {
	unsigned long find, relayout, text_alloc, anim_finds;
	unsigned long layouts, visits, panes, quads, glyphs, materials, tex_finds, tex_loads, sheet_loads;
	unsigned long long ticks_pic, ticks_wnd, ticks_text;
} lg_counts;
extern lg_counts lg_count;

/* A picture's colour, as the Wii shades it with no TEV stages of its own in
 * the material (what the Wii Menu's keys, plates and buttons are): stage 0 is
 * lerp(c0, c1, texture) for colour and alpha each, c0 the material's "black"
 * and c1 its "white" (RGBA, each 0..255 in an int16_t), and
 * stage 1 multiplies by the vertex colour (pane alpha included). So a plate
 * whose black has alpha 0 and white alpha 255 takes its alpha from the
 * texture, and a texture of alpha 255 (the keys' glass plates) gives an
 * opaque plate: a key that looks see-through was covered by another pane
 * (the toolbar's back panes reach behind the keys), not shaded wrongly.
 *
 * lg_material_colours: material `mat` of the layout's c0 and c1 with pane p's
 * animation over them (p may be NULL; an animated value is rounded and held
 * to 0..255). 0, or -1 if there is no such material.
 * lg_material_shade: stage 0 for one texel (RGBA bytes, I4 and I8 have their
 * intensity in all four, as wf_tex_rgba gives them), in 8-bit integers. */
int lg_material_colours(const lg_layout *l, const lg_pane *p, int mat, int16_t c0[4], int16_t c1[4]);
uint32_t lg_material_shade(const int16_t c0[4], const int16_t c1[4], uint32_t texel);

/* A text pane's top and bottom colours (RGBA) with its animation's. NW4R's
 * TextBox has no vertex colours of its own: an animation of them sets its
 * two text colours, the top-left and top-right vertices' channels the top,
 * the bottom two the bottom (TextBox::SetVtxColorElement, idx / 8); where
 * both vertices of a side are animated, the right one is used. The Wii
 * Menu's candidate word turns red that way when pointed. */
void lg_text_colours(const lg_pane *p, uint32_t *top, uint32_t *bottom);

/* A window pane (wnd1) is a content picture with a frame of corner pieces
 * and the strips between them. lg_window_pieces lays them out in the pane's
 * own space (the same rectangle units as lg_pane_rect, before the pane's
 * matrix), in drawing order: the content first, then each corner with its
 * strips. A piece is a rectangle with uv for its corners in the order top
 * left, top right, bottom left, bottom right, and the material to shade it
 * with; `content` pieces take the pane's own material, vertex colours and
 * tint, the frame's are shaded white. Returns the count (0 for a damaged or
 * unsupported window), at most LG_WINDOW_PIECES.
 *
 * The file's frame flips follow NW4R's TexFlip: 0 none, 1 mirrored left to
 * right, 2 top to bottom, 3 turned 90 degrees clockwise, 4 180, 5 270 (the
 * Wii Menu's bottom-left corners are the top-left texture turned 270). */
enum { LG_WINDOW_PIECES = 1 + 4 * 3 };

typedef struct {
	int mat;              /* material number in the layout */
	int content;          /* the window's content, not a frame piece */
	float x0, y0, x1, y1; /* rectangle, y down */
	float uv[8];
} lg_wpiece;

int lg_window_pieces(lg_layout *l, const lg_pane *p, lg_wpiece *out, int max);

/* Texture idx of the layout's list (arc/timg/NAME, its first image), looked
 * up in the archive once and kept until lg_close: NULL when it is not there
 * or does not read. The drawing and lg_window_pieces take theirs from here
 * (an archive lookup walks every file: about 0.6 ms on a Wii). */
const wf_tex *lg_tex(lg_layout *l, int idx);

/* ---- Drawing order and clipping ------------------------------------------ */

/* Drawn last: the Wii Menu draws up to five panes after the rest of a layout,
 * each with its subtree, so a pointed key that grows covers its neighbours
 * (textinput::nw4rmanager::PaneFifo and Layout::draw, wii-ipl
 * tiNw4rManager.h:147-196, .cpp:143-178). lg_draw_last puts pane `name` at
 * the newest end of that list: a pane already in it moves there, and a sixth
 * pane drops the oldest. The rest of the layout is drawn without them; then
 * each, the oldest first, with its parents' position, scale and alpha, if it
 * and its parents are shown. A pane in the list that is under another one in
 * it is drawn once, at its own turn. Not an override: lg_reset leaves the list
 * (the Menu keeps it while its keyboard runs); lg_draw_last_clear empties it.
 * Returns 0, or -1 if there is no such pane. */
int lg_draw_last(lg_layout *l, const char *name);
void lg_draw_last_clear(lg_layout *l);

/* Clipping: pane `name` and its subtree are drawn only inside pane `by`'s
 * world rectangle (lg_pane_rect, as it is when drawn), on its `edges`; the
 * other sides stay open. A pane of the subtree that is drawn last
 * (lg_draw_last) is cut by `last_edges` instead, so it can grow past the
 * others. The Wii Menu's candidate strip (textinput::UITextArea::Draw,
 * tiCandidateBox.cpp:1153-1192) draws its words inside the text area across
 * (LG_CLIP_X) and the pointed word later inside the area's right edge only
 * (LG_CLIP_RIGHT): it grows to the left over the window, never under the
 * arrows. Nested clips cut each other. by NULL removes the clip. Like
 * lg_place, not an override: lg_reset leaves it. Returns 0, or -1 if a pane
 * is missing. */
enum {
	LG_CLIP_LEFT = 1,
	LG_CLIP_RIGHT = 2,
	LG_CLIP_TOP = 4,
	LG_CLIP_BOTTOM = 8,
	LG_CLIP_X = LG_CLIP_LEFT | LG_CLIP_RIGHT,
	LG_CLIP_Y = LG_CLIP_TOP | LG_CLIP_BOTTOM,
	LG_CLIP_ALL = LG_CLIP_X | LG_CLIP_Y
};
int lg_clip(lg_layout *l, const char *name, const char *by, unsigned edges, unsigned last_edges);

/* Where a pane may show (lg_visit): its sides in the world, left, top, right
 * and bottom. An open side is +-LG_CLIP_OPEN; x1 <= x0 or y1 <= y0 is empty.
 * Sides rather than an lg_rect, so an open side keeps the other exact. */
typedef struct {
	float x0, y0, x1, y1;
} lg_box;

#define LG_CLIP_OPEN 1e30f

/* The panes lg_draw draws, in its order: fn for each visible pane (shown,
 * not hidden by lg_hide or an animation, alpha above 0, under parents that
 * are too), in file order, except those drawn last (lg_draw_last) and their
 * subtrees, which follow, each list entry's subtree in file order. clip is
 * where the pane may show (lg_clip), NULL when nothing clips it. Lays the
 * tree out first when animations changed it. Bounding panes are visited too
 * (they are never drawn; check p->p.kind). A PC test sees through it what a
 * frame shows. */
void lg_visit(lg_layout *l, void (*fn)(void *ctx, lg_layout *l, lg_pane *p, const lg_box *clip), void *ctx);

/* The pane's rectangle in the world (the bounds, if it is rotated). */
lg_rect lg_pane_rect(const lg_pane *p);

/* A point (layout units) inside the pane. */
int lg_hit(const lg_pane *p, float x, float y);

/* Overrides. Each returns 0, or -1 if there is no such pane. lg_hide hides
 * the pane and its children. lg_text replaces a text pane's text (UTF-8; it
 * is copied, and only when it differs; NULL is refused). lg_tint multiplies a picture's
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
/* Every override above cleared on every pane (lg_text's copies freed): the
 * file's texts, colours and materials again. Leaves the moves and poses below
 * (lg_place, lg_scale, lg_shift, lg_text_offset, lg_repeat, lg_text_center),
 * lg_clip, lg_draw_last and the animated values (lg_anim_clear). */
void lg_reset(lg_layout *l);

/* Moves a pane: its position in its parent's frame as the file has it (x to
 * the right, y UP), and its width when w > 0; its children follow. Not an
 * override: lg_reset does not undo it, so move the pane back or reopen. */
int lg_place(lg_layout *l, const char *name, float x, float y, float w);
/* A pane's scale as the file stores it (the Wii Menu keeps some panes in a
 * focus pose; its *_normal animation holds the rest value). Like lg_place. */
int lg_scale(lg_layout *l, const char *name, float sx, float sy);
/* Code's pose on top of the file and its animations: pane `name` (NULL: the
 * root, the first pane) moved by dx, dy from where the file or an animation
 * puts it (file units, y UP like lg_place) and its alpha times fade (0..1),
 * which its subtree takes as it takes the pane's own alpha. The Wii Menu
 * slides and fades whole layouts that way in code (the keyboard's appear and
 * disappear, textinput's memo states). Like lg_place, not an override:
 * lg_reset leaves it; lg_shift(l, name, 0, 0, 1) takes it away. Returns 0,
 * or -1 if there is no such pane. */
int lg_shift(lg_layout *l, const char *name, float dx, float dy, float fade);
/* A text pane's text drawn moved by (dx, dy) in the pane's own units (x to
 * the right, y DOWN, before its matrix), the pane and its rectangle as they
 * are: lg_draw's glyphs and lg_text_caret move with it. The Wii Menu's input
 * form draws its text that way: one unit in, and up by its scroll
 * (inputform::LayoutByNW4R::draw, SetCursor(scale, mfScrollY)), cut by the
 * pane's rectangle (lg_clip of the pane by itself). Like lg_place, not an
 * override: lg_reset leaves it. Returns 0, or -1 if there is no such pane. */
int lg_text_offset(lg_layout *l, const char *name, float dx, float dy);
/* Pane `name` and its subtree drawn `count` times (lg_visit visits them that
 * often): the first where it is, each next one moved by (dx, dy) from the one
 * before, in its parent's frame (file units, y UP like lg_place). The Wii
 * Menu draws a letter's ruled body that way, once for each row of its text
 * (memo::InputForm::drawBody, 4.3U 0x814438CC). lg_pane_rect and lg_hit see
 * the first copy only. count 0 or 1: once. Like lg_place, not an override.
 * Returns 0, or -1 if there is no such pane. */
int lg_repeat(lg_layout *l, const char *name, int count, float dx, float dy);
/* The same as lg_place, and its height when h > 0. */
int lg_place_box(lg_layout *l, const char *name, float x, float y, float w, float h);
/* A text pane's lines centred in its box, across (the file's tab labels are
 * right aligned). Like lg_place, not an override. */
int lg_text_center(lg_layout *l, const char *name);

/* The pane's text as UTF-32, its own or the override: the count (at most
 * max), the end of the string not stored. An override's bad UTF-8 bytes
 * come out as U+FFFD (drawn as the font has it); valid UTF-8 decodes as
 * kbd_utf8_get does. */
int lg_text_codes(const lg_pane *p, uint32_t *out, int max);

/* How far lg_draw moves the pen over code point `code` in text pane p, in
 * the pane's own units (before its matrix): the glyph's advance at the
 * pane's font size (and lg_text_scale) plus the pane's character spacing,
 * which may be negative. A code the font has no glyph for moves it by the
 * spacing alone, as drawn. f is the font as wiifmt reads it (lg_font_wf of
 * a loaded one, or a PC test's wf_font_open); 0 for a pane that is no text.
 * lytgx draws a text's lines where its '\n's are and wraps nothing itself: a
 * caller that wraps (kbdui's text box, by the Wii Menu's rule) measures its
 * rows with this and puts the '\n's in. */
float lg_text_advance(const wf_font *f, const lg_pane *p, uint32_t code);

/* A text pane's text as lg_draw lays it out (lg_text_layout), in the pane's
 * own units (before its matrix, x right, y down): its lines at the '\n's, as
 * many as it has. x[i] is the pen before code i (each line's first starts
 * where the line's alignment puts it, lg_text_offset included; a '\n''s is its
 * line's end), x[n] the pen after the last. Line k's glyph cells start at
 * y = top + k * lf + (ascent - baseline) * sy; sx and sy scale the font's
 * units to the pane's. room is the buffers' size, kept for the next call. */
typedef struct {
	uint32_t *code;
	float *x;
	int n, lines, room;
	float sx, sy, lf, top;
} lg_text_lines;

/* Lays text pane p out in font f into t: zero t before the first call; its
 * buffers grow and are kept (lg_text_lines_free). 0, or -1 for a pane that is
 * no text, a font or size of 0, or no memory. */
int lg_text_layout(const wf_font *f, const lg_pane *p, lg_text_lines *t);
void lg_text_lines_free(lg_text_lines *t);

/* Where a caret before code point `pos` of text pane `name` stands (its own
 * text or the override; pos past the end: the end): out->x, out->y the top of
 * the glyph cells, out->h their height, w 0; in the world. f is the font as
 * lg_text_advance takes it. 0, or -1 if there is no such pane (or it is no
 * text, or no memory). */
int lg_text_caret(lg_layout *l, const wf_font *f, const char *name, int pos, lg_rect *out);

/* ---- Animations (lg_anim.c) --------------------------------------------- */

/* An animation (arc/anim/NAME.brlan) bound to a layout: each of its entries
 * is matched to the pane of that name (a material entry: to the pane whose
 * material has the name), and `only`, if given, keeps just the entries of
 * that one pane and its material. The Wii Menu's files keep one animation for
 * every key of a board; a key's own focus animation is the same file bound
 * with only = the key. Returns NULL if the file is missing or damaged, or
 * nothing matched. */
typedef struct lg_anim lg_anim;

lg_anim *lg_anim_bind(lg_layout *l, const wf_u8 *arc, const char *name, const char *only);
/* The Wii Menu animates a family of panes with the entries of one template
 * (fs_VK_ascii_keytop_a_Focus-IN has P_key_00 for every letter key): the
 * entries called `entry`, played on the pane called `pane`. NULL if either
 * is missing. */
lg_anim *lg_anim_bind_as(lg_layout *l, const wf_u8 *arc, const char *name, const char *entry, const char *pane);
/* Frees the binding; the panes keep the values it set (lg_anim_clear takes
 * them away). NULL is fine. */
void lg_anim_free(lg_anim *a);

/* The animation's length in frames (60 a second); 0 for NULL. */
int lg_anim_frames(const lg_anim *a);

/* Shows frame `frame` (past the end holds the last values): sets what its
 * curves animate on the panes, over the file's values and under the
 * overrides below. Several animations can be at different frames at once; the
 * latest call wins on a pane they share. Visibility (RLVI), alpha, vertex and
 * material colours, translate, rotate, scale and size are applied; texture
 * SRT and pattern curves are read but not played. */
void lg_anim_frame(lg_anim *a, float frame);

/* Every animated value back to the file's. */
void lg_anim_clear(lg_layout *l);

/* ---- Drawing (lg_gx.c) ------------------------------------------------- */

typedef struct lg_font lg_font;

/* The system font (wbf1.brfna, BRFNA or BRFNT) in place; its glyph sheets
 * are unpacked as they are needed, about 16 at a time, 64 KiB each. The file
 * stays the caller's and must stay in place until lg_font_free. NULL if it
 * does not read or there is no memory. */
lg_font *lg_font_load(const void *file, size_t size);
/* Frees the font and its glyph sheets (not the file). NULL is fine. */
void lg_font_free(lg_font *f);
/* The font as wiifmt reads it (for lg_text_advance, lg_text_caret); NULL for
 * NULL. */
const wf_font *lg_font_wf(const lg_font *f);

/* Where on the screen the layout goes: the EFB viewport (pixels) and the
 * part of the layout's plane it shows, centred on its middle (so a 608x456
 * layout in a 4:3 viewport has win_w 608, win_h 456; after lg_set_aspect
 * win_w is lg_screen_width, 832 for 16:9). z is the viewport's far depth. */
typedef struct {
	float x, y, w, h, z;
	float win_w, win_h;
} lg_view;

/* GX state for the layouts: projection, blending, no depth test. Call before
 * the first draw of a frame; the caller puts its own state back
 * (HBC: gfx_restore). */
void lg_begin(const lg_view *v);

/* Draws every visible pane in lg_visit's order, a clip as the GX scissor
 * (the viewport's again after). font may be NULL (no text). */
void lg_draw(lg_layout *l, lg_font *font);

/* The picture pane `name` stretched over the whole window (a background). */
void lg_draw_fill(lg_layout *l, const char *name);

/* A flat rectangle in layout units, RGBA. */
void lg_fill(lg_rect r, uint32_t rgba);

#ifdef __cplusplus
}
#endif

#endif
