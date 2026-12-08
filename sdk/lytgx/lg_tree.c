/*
 * lg_tree.c - the pane tree of a layout (lytgx.h). Public domain.
 *
 * Each pane's position is relative to its parent's origin point, scaled and
 * turned by the parent: world = parent * T(x, -y) * Rz * S, an affine with
 * y down. S carries the widescreen rule's factors (lg_set_aspect). The pane's own rectangle starts at that point and extends by its
 * origin setting: x by origin % 3 (left, centre, right), y by origin / 3
 * (top, centre, bottom).
 */

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "lytgx.h"

#define MAX_PANES 8192

static const float identity[6] = { 1, 0, 0, 0, 1, 0 };

static void concat(const float *p, const float *l, float *w) {
	w[0] = p[0] * l[0] + p[1] * l[3];
	w[1] = p[0] * l[1] + p[1] * l[4];
	w[2] = p[0] * l[2] + p[1] * l[5] + p[2];
	w[3] = p[3] * l[0] + p[4] * l[3];
	w[4] = p[3] * l[1] + p[4] * l[4];
	w[5] = p[3] * l[2] + p[4] * l[5] + p[5];
}

/* An animated value of a pane, or the file's. */
static float pv(const lg_pane *q, int slot, float base) {
	return q->an && (q->an->set >> slot & 1) ? q->an->v[slot] : base;
}

static void place(lg_layout *l, lg_pane *q) {
	const lg_pane *parent = q->p.parent >= 0 && q->p.parent < (int) (q - l->pane) ? &l->pane[q->p.parent] : NULL;
	float tx = pv(q, 0, q->p.trans[0]) + q->shift[0], ty = pv(q, 1, q->p.trans[1]) + q->shift[1];
	float rad = pv(q, 5, q->p.rot[2]) * 3.14159265f / 180.0f, c = cosf(rad), s = sinf(rad);
	float sx = pv(q, 6, q->p.scale[0]), sy = pv(q, 7, q->p.scale[1]);
	float alpha = q->p.alpha / 255.0f;
	float loc[6];
	int k, ch;

	/* The widescreen rule (lg_set_aspect): the root stretched, a flagged pane's
	 * own scale (the file's or the animation's) times the inverse, before its
	 * rotation, as nw4r::lyt::Pane::CalculateMtx does. */
	if (!parent)
		sx *= l->stretch;
	if (q->p.flags & LG_PANE_LOCATION_ADJUST)
		sx /= l->stretch;
	loc[0] = c * sx;
	loc[1] = s * sy;
	loc[2] = tx;
	loc[3] = -s * sx;
	loc[4] = c * sy;
	loc[5] = -ty;

	concat(parent ? parent->m : identity, loc, q->m);
	q->size[0] = pv(q, 8, q->p.size[0]);
	q->size[1] = pv(q, 9, q->p.size[1]);
	for (k = 0; k < 4; ++k) {
		uint32_t col = q->p.vtx_color[k];

		for (ch = 0; ch < 4 && q->an; ++ch)
			if (q->an->set >> (11 + 4 * k + ch) & 1) {
				float v = q->an->v[11 + 4 * k + ch];
				uint32_t b = (uint32_t) (v < 0 ? 0 : v > 255 ? 255 : v + 0.5f);

				col = (col & ~(0xFFu << (24 - 8 * ch))) | b << (24 - 8 * ch);
			}
		q->vtx[k] = col;
	}
	if (q->an && (q->an->set >> 10 & 1))
		alpha = q->an->v[10] / 255.0f;
	else if (l->opaque)
		alpha = 1.0f;
	alpha = alpha < 0 ? 0 : alpha > 1 ? 1 : alpha;
	q->alpha = (parent ? parent->alpha : 1.0f) * alpha * q->fade;
}

int lg_open(lg_layout *l, const wf_u8 *arc, const char *name, int opaque) {
	char path[96];
	const uint8_t *d;
	uint32_t n;
	wf_lyt_cursor c;
	wf_pane p;
	int r, i;

	memset(l, 0, sizeof(*l));
	l->arc = arc;
	l->opaque = opaque;
	l->aspect = LG_ASPECT_4X3;
	l->stretch = lg_stretch(LG_ASPECT_4X3);
	snprintf(path, sizeof(path), "arc/blyt/%s.brlyt", name);
	if ((r = wf_u8_find(arc, path, &d, &n)) != WF_OK || (r = wf_lyt_open(&l->lyt, d, n)) != WF_OK)
		return r;
	c.at = 0;
	while (l->count < MAX_PANES && (r = wf_lyt_next(&l->lyt, &c, &p)) == WF_OK)
		++l->count;
	if (r != WF_E_NOTFOUND && r != WF_OK) {
		l->count = 0;
		return r;
	}
	if (!(l->pane = calloc(l->count ? l->count : 1, sizeof(lg_pane)))) {
		l->count = 0;
		return WF_E_MEMORY;
	}
	c.at = 0;
	for (i = 0; i < l->count && wf_lyt_next(&l->lyt, &c, &l->pane[i].p) == WF_OK; ++i) {
		l->pane[i].material = -1;
		l->pane[i].clip_by = -1;
		l->pane[i].fade = 1.0f;
		place(l, &l->pane[i]);
	}
	l->count = i;
	return WF_OK;
}

int lg_place_box(lg_layout *l, const char *name, float x, float y, float w, float h) {
	lg_pane *q = lg_find(l, name);
	int i;

	if (!q)
		return -1;
	q->p.trans[0] = x;
	q->p.trans[1] = y;
	if (w > 0)
		q->p.size[0] = w;
	if (h > 0)
		q->p.size[1] = h;
	l->dirty = 1;
	for (i = (int) (q - l->pane); i < l->count; ++i)
		place(l, &l->pane[i]);
	return 0;
}

int lg_scale(lg_layout *l, const char *name, float sx, float sy) {
	lg_pane *q = lg_find(l, name);
	int i;

	if (!q)
		return -1;
	q->p.scale[0] = sx;
	q->p.scale[1] = sy;
	l->dirty = 1;
	for (i = (int) (q - l->pane); i < l->count; ++i)
		place(l, &l->pane[i]);
	return 0;
}

int lg_shift(lg_layout *l, const char *name, float dx, float dy, float fade) {
	lg_pane *q = name ? lg_find(l, name) : l->count ? &l->pane[0] : NULL;
	int i;

	if (!q)
		return -1;
	fade = fade < 0 ? 0 : fade > 1 ? 1 : fade;
	if (q->shift[0] == dx && q->shift[1] == dy && q->fade == fade)
		return 0;   // as it is: nothing to lay out again (an identity every frame costs nothing)
	q->shift[0] = dx;
	q->shift[1] = dy;
	q->fade = fade;
	for (i = (int) (q - l->pane); i < l->count; ++i)
		place(l, &l->pane[i]);
	return 0;
}

int lg_text_offset(lg_layout *l, const char *name, float dx, float dy) {
	lg_pane *q = lg_find(l, name);

	if (!q)
		return -1;
	q->text_off[0] = dx;   // the drawing reads it: nothing to lay out again
	q->text_off[1] = dy;
	return 0;
}

int lg_repeat(lg_layout *l, const char *name, int count, float dx, float dy) {
	lg_pane *q = lg_find(l, name);

	if (!q)
		return -1;
	q->rep = (uint16_t) (count < 0 ? 0 : count > 0xFFFF ? 0xFFFF : count);
	q->rep_step[0] = dx;
	q->rep_step[1] = dy;
	return 0;
}

int lg_place(lg_layout *l, const char *name, float x, float y, float w) {
	return lg_place_box(l, name, x, y, w, 0);
}

int lg_text_center(lg_layout *l, const char *name) {
	lg_pane *q = lg_find(l, name);

	if (!q)
		return -1;
	q->p.text_origin = (uint8_t) (q->p.text_origin / 3 * 3 + 1);
	q->p.text_align = 1;
	return 0;
}

/* Lays every pane out again (after animations changed them). */
void lg_relayout(lg_layout *l) {
	int i;

	++lg_count.relayout;
	for (i = 0; i < l->count; ++i)
		place(l, &l->pane[i]);
	l->dirty = 0;
}

/* ---- Widescreen ---- */

float lg_screen_width(lg_aspect a) {
	return a == LG_ASPECT_16X9 ? LG_SCREEN_W_16X9 : LG_SCREEN_W_4X3;
}

float lg_stretch(lg_aspect a) {
	return lg_screen_width(a) / LG_SCREEN_W_4X3;
}

void lg_set_aspect(lg_layout *l, lg_aspect a) {
	l->aspect = a == LG_ASPECT_16X9 ? LG_ASPECT_16X9 : LG_ASPECT_4X3;
	l->stretch = lg_stretch(l->aspect);
	lg_relayout(l);
}

void lg_text_colours(const lg_pane *p, uint32_t *top, uint32_t *bottom) {
	uint32_t c[2] = { p->p.text_top, p->p.text_bottom };
	int k, ch;

	for (k = 0; k < 4 && p->an; ++k)
		for (ch = 0; ch < 4; ++ch)
			if (p->an->set >> (11 + 4 * k + ch) & 1) {
				float v = p->an->v[11 + 4 * k + ch];
				uint32_t b = (uint32_t) (v < 0 ? 0 : v > 255 ? 255 : v + 0.5f);

				c[k / 2] = (c[k / 2] & ~(0xFFu << (24 - 8 * ch))) | b << (24 - 8 * ch);
			}
	*top = c[0];
	*bottom = c[1];
}

int lg_material_colours(const lg_layout *l, const lg_pane *p, int mat, int16_t c0[4], int16_t c1[4]) {
	wf_material m;
	int i;

	++lg_count.materials;
	if (mat < 0 || wf_lyt_material(&l->lyt, mat, &m) != WF_OK)
		return -1;
	for (i = 0; i < 4; ++i) {
		c0[i] = (int16_t) (m.color[0] >> (24 - 8 * i) & 255);
		c1[i] = (int16_t) (m.color[1] >> (24 - 8 * i) & 255);
	}
	if (p && p->an && p->an->set >> 27) {   /* an animation sets some of the colours */
		int16_t *ch[8] = { &c0[0], &c0[1], &c0[2], &c0[3], &c1[0], &c1[1], &c1[2], &c1[3] };

		for (i = 0; i < 8; ++i)
			if (p->an->set >> (27 + i) & 1) {
				float v = p->an->v[27 + i];

				*ch[i] = (int16_t) (v < 0 ? 0 : v > 255 ? 255 : v + 0.5f);
			}
	}
	return 0;
}

uint32_t lg_material_shade(const int16_t c0[4], const int16_t c1[4], uint32_t texel) {
	uint32_t out = 0;
	int i;

	for (i = 0; i < 4; ++i) {
		int t = (int) (texel >> (24 - 8 * i) & 255), a = c0[i], b = c1[i];

		out |= (uint32_t) ((a * (255 - t) + b * t + 127) / 255) << (24 - 8 * i);
	}
	return out;
}

/* ---- Windows ---- */

/* Where a wnd1 section keeps what the frame needs (BRLYT): the content's
 * growth on the left, right, top and bottom (four f32), the number of frame
 * materials (u8) and the offset of the table of them (u32; each entry is a
 * u16 material number and a u8 flip). */
enum { WND_INFLATE = 76, WND_FRAMES = 92, WND_FRAME_TABLE = 100, WND_MIN_SIZE = 104 };

/* The frame's flips, NW4R's TexFlip. */
enum { FLIP_NONE, FLIP_H, FLIP_V, ROTATE_90, ROTATE_180, ROTATE_270, FLIPS };

/* The texture coordinates each flip gives a piece, for its corners top left,
 * top right, bottom left, bottom right: the texture point that corner shows.
 * Turned 90 degrees clockwise, the texture's bottom left lands top left. */
static const float flip_uv[FLIPS][8] = {
	{ 0, 0, 1, 0, 0, 1, 1, 1 },   /* none */
	{ 1, 0, 0, 0, 1, 1, 0, 1 },   /* left to right */
	{ 0, 1, 1, 1, 0, 0, 1, 0 },   /* top to bottom */
	{ 0, 1, 0, 0, 1, 1, 1, 0 },   /* 90 clockwise */
	{ 1, 1, 0, 1, 1, 0, 0, 0 },   /* 180 */
	{ 1, 0, 1, 1, 0, 0, 0, 1 },   /* 270 clockwise */
};

static uint32_t be32(const uint8_t *b) {
	return (uint32_t) b[0] << 24 | (uint32_t) b[1] << 16 | (uint32_t) b[2] << 8 | b[3];
}

typedef struct {
	wf_tex t;
	uint8_t state;           /* 0 not looked up, 1 read, 2 not */
} tex_slot;

const wf_tex *lg_tex(lg_layout *l, int idx) {
	tex_slot *s;
	const char *name;
	char path[96];
	const uint8_t *d;
	uint32_t n;

	if (idx < 0 || idx >= l->lyt.textures || !l->arc)
		return NULL;
	if (!l->tex && !(l->tex = calloc(l->lyt.textures, sizeof(tex_slot))))
		return NULL;
	s = &((tex_slot *) l->tex)[idx];
	if (!s->state) {
		s->state = 2;
		++lg_count.tex_finds;
		if ((name = wf_lyt_texture(&l->lyt, idx))) {
			snprintf(path, sizeof(path), "arc/timg/%s", name);
			if (wf_u8_find(l->arc, path, &d, &n) == WF_OK && wf_tpl_get(d, n, 0, &s->t) == WF_OK)
				s->state = 1;
		}
	}
	return s->state == 1 ? &s->t : NULL;
}

/* The size of material mat's first texture in texels. */
static int material_tex_size(lg_layout *l, int mat, float *w, float *h) {
	wf_material m;
	const wf_tex *t;

	++lg_count.materials;
	if (wf_lyt_material(&l->lyt, mat, &m) != WF_OK || !m.textures || !(t = lg_tex(l, m.tex[0])))
		return -1;
	*w = (float) t->w;
	*h = (float) t->h;
	return 0;
}

/* The point e of a piece's uv, half a texel towards o: the middle of the
 * texture's edge texel. A strip stretched from it repeats that texel whatever
 * the filter or the wrap mode (at the very edge a bilinear read blends with the
 * texel beyond it), which is how the frame's edges join the corners' lines. */
static void texel_inside(const float *e, const float *o, float tw, float th, float *out) {
	out[0] = e[0] + (o[0] > e[0] ? 0.5f / tw : o[0] < e[0] ? -0.5f / tw : 0);
	out[1] = e[1] + (o[1] > e[1] ? 0.5f / th : o[1] < e[1] ? -0.5f / th : 0);
}

static void piece(lg_wpiece *q, int mat, int content, float x0, float y0, float x1, float y1, const float *uv) {
	q->mat = mat;
	q->content = content;
	q->x0 = x0;
	q->y0 = y0;
	q->x1 = x1;
	q->y1 = y1;
	memcpy(q->uv, uv, sizeof(q->uv));
}

int lg_window_pieces(lg_layout *l, const lg_pane *p, lg_wpiece *out, int max) {
	static const float full[8] = { 0, 0, 1, 0, 0, 1, 1, 1 };
	/* A one-material frame is that texture at the top left, mirrored for the others. */
	static const int around[4] = { FLIP_NONE, FLIP_H, FLIP_V, ROTATE_180 };
	const uint8_t *s = p->p.section;
	uint32_t len = p->p.section_size, table, k, frames;
	float x0, y0, x1, y1, w = p->size[0], h = p->size[1], grow[4];
	float cx[4], cy[4], cw[4], ch[4], tw[4], th[4], uv[4][8];
	int mats[4], n = 0;

	if (p->p.kind != WF_WND || !l->arc || max < LG_WINDOW_PIECES || !s || len < WND_MIN_SIZE)
		return 0;
	x0 = -w * (p->p.origin % 3) / 2;
	y0 = -h * (p->p.origin / 3) / 2;
	x1 = x0 + w;
	y1 = y0 + h;
	for (k = 0; k < 4; ++k) {
		uint32_t u = be32(s + WND_INFLATE + 4 * k);

		memcpy(&grow[k], &u, 4);
	}
	frames = s[WND_FRAMES];
	table = be32(s + WND_FRAME_TABLE);
	piece(&out[n++], p->material >= 0 ? p->material : p->p.material, 1, x0 - grow[0], y0 - grow[2], x1 + grow[1],
	      y1 + grow[3], p->p.uv_sets ? p->p.uv : full);
	if ((frames != 1 && frames != 4) || table > len || len - table < 4 * frames)
		return n;
	for (k = 0; k < 4; ++k) {
		uint32_t at = be32(s + table + 4 * (frames == 1 ? 0 : k));
		int flip;

		if (at > len || len - at < 3)
			return n;
		mats[k] = s[at] << 8 | s[at + 1];
		flip = frames == 1 ? around[k] : s[at + 2];
		if (flip >= FLIPS || material_tex_size(l, mats[k], &tw[k], &th[k]) < 0)
			return 1;   /* the content alone: a damaged frame draws no half of one */
		memcpy(uv[k], flip_uv[flip], sizeof(uv[k]));
		/* A turned texture is as wide as the texture is tall. */
		cw[k] = flip == ROTATE_90 || flip == ROTATE_270 ? th[k] : tw[k];
		ch[k] = flip == ROTATE_90 || flip == ROTATE_270 ? tw[k] : th[k];
		cw[k] = cw[k] < w / 2 ? cw[k] : w / 2;
		ch[k] = ch[k] < h / 2 ? ch[k] : h / 2;
		cx[k] = k & 1 ? x1 - cw[k] : x0;
		cy[k] = k & 2 ? y1 - ch[k] : y0;
	}
	for (k = 0; k < 4; ++k) {
		float e[8];

		piece(&out[n++], mats[k], 0, cx[k], cy[k], cx[k] + cw[k], cy[k] + ch[k], uv[k]);
		if (!(k & 1) && cx[k] + cw[k] < cx[k + 1]) {
			/* A strip across the top or bottom from the left corner to the right one:
			 * the corner's right-hand column, stretched. */
			texel_inside(&uv[k][2], &uv[k][0], tw[k], th[k], &e[0]);
			texel_inside(&uv[k][6], &uv[k][4], tw[k], th[k], &e[4]);
			e[2] = e[0];
			e[3] = e[1];
			e[6] = e[4];
			e[7] = e[5];
			piece(&out[n++], mats[k], 0, cx[k] + cw[k], cy[k], cx[k + 1], cy[k] + ch[k], e);
		}
		if (!(k & 2) && cy[k] + ch[k] < cy[k + 2]) {
			/* A strip down the left or right side from the top corner to the bottom one:
			 * the corner's bottom row, stretched. */
			texel_inside(&uv[k][4], &uv[k][0], tw[k], th[k], &e[0]);
			texel_inside(&uv[k][6], &uv[k][2], tw[k], th[k], &e[2]);
			e[4] = e[0];
			e[5] = e[1];
			e[6] = e[2];
			e[7] = e[3];
			piece(&out[n++], mats[k], 0, cx[k], cy[k] + ch[k], cx[k] + cw[k], cy[k + 2], e);
		}
	}
	return n;
}

void lg_close(lg_layout *l) {
	int i;

	lg_reset(l);
	for (i = 0; i < l->count; ++i)
		free(l->pane[i].an);
	free(l->tex);
	free(l->anims);
	free(l->pane);
	memset(l, 0, sizeof(*l));
}

lg_counts lg_count;

lg_pane *lg_find(const lg_layout *l, const char *name) {
	int i;

	++lg_count.find;
	for (i = 0; name && i < l->count; ++i)
		if (!strcmp(l->pane[i].p.name, name))
			return &l->pane[i];
	return NULL;
}

/* ---- Drawing order and clipping ---- */

typedef void (*visit_fn)(void *ctx, lg_layout *l, lg_pane *p, const lg_box *clip);

/* Pane i's parent, -1 for none (as place() reads it: a parent before its child). */
static int parent_of(const lg_layout *l, int i) {
	int p = l->pane[i].p.parent;

	return p >= 0 && p < i ? p : -1;
}

/* The pane itself is drawn, its parents aside: shown, not hidden by lg_hide
 * or an animation, alpha above 0. */
static int shown(const lg_pane *p) {
	return (p->p.flags & LG_PANE_VISIBLE) && !p->hide && !(p->an && p->an->vis == 0) && p->alpha > 0;
}

/* The pane and every parent are shown. */
static int shown_with_parents(const lg_layout *l, int i) {
	for (; i >= 0; i = parent_of(l, i))
		if (!shown(&l->pane[i]))
			return 0;
	return 1;
}

static int is_drawn_last(const lg_layout *l, int i) {
	int k;

	for (k = 0; k < l->lasts; ++k)
		if (l->last[k] == i)
			return 1;
	return 0;
}

/* The Menu's PaneFifo::push keeps a pane once and drops the oldest when full;
 * here a pane pushed again moves to the newest end (the Menu's own push leaves
 * a hole where it was, or a second copy while the list is not full). */
int lg_draw_last(lg_layout *l, const char *name) {
	lg_pane *p = lg_find(l, name);
	int i, k, n = 0;

	if (!p)
		return -1;
	i = (int) (p - l->pane);
	for (k = 0; k < l->lasts; ++k)
		if (l->last[k] != i)
			l->last[n++] = l->last[k];
	if (n == LG_DRAW_LAST) {
		memmove(l->last, l->last + 1, sizeof(l->last[0]) * (LG_DRAW_LAST - 1));
		--n;
	}
	l->last[n++] = i;
	l->lasts = n;
	return 0;
}

void lg_draw_last_clear(lg_layout *l) {
	l->lasts = 0;
}

int lg_clip(lg_layout *l, const char *name, const char *by, unsigned edges, unsigned last_edges) {
	lg_pane *p = lg_find(l, name), *b = by ? lg_find(l, by) : NULL;

	if (!p || (by && !b))
		return -1;
	p->clip_by = b ? (int) (b - l->pane) : -1;
	p->clip_edges = (uint8_t) (edges & LG_CLIP_ALL);
	p->clip_last = (uint8_t) (last_edges & LG_CLIP_ALL);
	return 0;
}

/* Where pane i may show: inside the clips of it and its parents, each on its
 * edges; pane `last` (-1 for none) is drawn last, so its own clip and those
 * above it cut on their last_edges. NULL when nothing cuts it. */
static const lg_box *clip_of(const lg_layout *l, int i, int last, lg_box *b) {
	int late = 0, cut = 0;

	*b = (lg_box) { -LG_CLIP_OPEN, -LG_CLIP_OPEN, LG_CLIP_OPEN, LG_CLIP_OPEN };
	for (; i >= 0; i = parent_of(l, i)) {
		const lg_pane *q = &l->pane[i];
		unsigned e;
		lg_rect r;

		late |= i == last;
		if (q->clip_by < 0 || q->clip_by >= l->count || !(e = late ? q->clip_last : q->clip_edges))
			continue;
		r = lg_pane_rect(&l->pane[q->clip_by]);
		if ((e & LG_CLIP_LEFT) && r.x > b->x0)
			b->x0 = r.x;
		if ((e & LG_CLIP_RIGHT) && r.x + r.w < b->x1)
			b->x1 = r.x + r.w;
		if ((e & LG_CLIP_TOP) && r.y > b->y0)
			b->y0 = r.y;
		if ((e & LG_CLIP_BOTTOM) && r.y + r.h < b->y1)
			b->y1 = r.y + r.h;
		cut = 1;
	}
	return cut ? b : NULL;
}

/* The end of pane i's subtree: the first pane after it that is not under it. */
static int subtree_end(const lg_layout *l, int i) {
	int end = i + 1;

	while (end < l->count && l->pane[end].p.depth > l->pane[i].p.depth)
		++end;
	return end;
}

/* Panes from..to-1 moved in the world by (dx, dy). */
static void move_world(lg_layout *l, int from, int to, float dx, float dy) {
	int k;

	for (k = from; k < to; ++k) {
		l->pane[k].m[2] += dx;
		l->pane[k].m[5] += dy;
	}
}

static void visit_range(lg_layout *l, int from, int to, int last, visit_fn fn, void *ctx);

/* Pane i (shown, its turn) and its subtree, as often as lg_repeat asks: each
 * copy moved by the step in the parent's frame (place's local matrix: y up in
 * the file is -y there), then the subtree placed again (subtracting the moves
 * would leave float error, growing every frame). */
static void visit_repeated(lg_layout *l, int i, int last, visit_fn fn, void *ctx) {
	lg_pane *p = &l->pane[i];
	int end = subtree_end(l, i), k, par = parent_of(l, i);
	const float *pm = par >= 0 ? l->pane[par].m : NULL;
	float sx = p->rep_step[0], sy = -p->rep_step[1];
	float wx = pm ? pm[0] * sx + pm[1] * sy : sx, wy = pm ? pm[3] * sx + pm[4] * sy : sy;
	lg_box b;

	for (k = 0; k < p->rep; ++k) {
		if (k)
			move_world(l, i, end, wx, wy);
		fn(ctx, l, p, clip_of(l, i, last, &b));
		visit_range(l, i + 1, end, last, fn, ctx);
	}
	for (k = i; k < end; ++k)
		place(l, &l->pane[k]);
}

/* fn for panes from..to-1 in file order. A pane not shown hides its subtree,
 * and so does one drawn last, but `last`: the one whose turn it is (-1 in the
 * main pass). A repeated pane (lg_repeat) visits its subtree once per copy. */
static void visit_range(lg_layout *l, int from, int to, int last, visit_fn fn, void *ctx) {
	int i, skip = -1;

	for (i = from; i < to; ++i) {
		lg_pane *p = &l->pane[i];
		lg_box b;

		if (skip >= 0) {
			if (p->p.depth > skip)
				continue;
			skip = -1;
		}
		if (!shown(p) || (i != last && is_drawn_last(l, i))) {
			skip = p->p.depth;
			continue;
		}
		if (p->rep > 1) {
			visit_repeated(l, i, last, fn, ctx);
			skip = p->p.depth;   // its subtree is visited
			continue;
		}
		fn(ctx, l, p, clip_of(l, i, last, &b));
	}
}

/* The layout without the panes drawn last, then each of them with its
 * subtree, the oldest first (the Menu's Layout::draw). */
void lg_visit(lg_layout *l, visit_fn fn, void *ctx) {
	int k;

	if (l->dirty)
		lg_relayout(l);
	visit_range(l, 0, l->count, -1, fn, ctx);
	for (k = 0; k < l->lasts; ++k) {
		int i = l->last[k], end = i + 1;

		if (i < 0 || i >= l->count || !shown_with_parents(l, i))
			continue;
		while (end < l->count && l->pane[end].p.depth > l->pane[i].p.depth)
			++end;
		visit_range(l, i, end, i, fn, ctx);
	}
}

lg_rect lg_pane_rect(const lg_pane *p) {
	float w = p->size[0], h = p->size[1];
	float x0 = -w * (p->p.origin % 3) / 2, y0 = -h * (p->p.origin / 3) / 2;
	float lx[4] = { x0, x0 + w, x0, x0 + w }, ly[4] = { y0, y0, y0 + h, y0 + h };
	float minx = 1e30f, miny = 1e30f, maxx = -1e30f, maxy = -1e30f;
	int i;

	for (i = 0; i < 4; ++i) {
		float x = p->m[0] * lx[i] + p->m[1] * ly[i] + p->m[2];
		float y = p->m[3] * lx[i] + p->m[4] * ly[i] + p->m[5];

		minx = x < minx ? x : minx;
		maxx = x > maxx ? x : maxx;
		miny = y < miny ? y : miny;
		maxy = y > maxy ? y : maxy;
	}
	return (lg_rect) { minx, miny, maxx - minx, maxy - miny };
}

int lg_hit(const lg_pane *p, float x, float y) {
	lg_rect r = lg_pane_rect(p);

	return x >= r.x && x < r.x + r.w && y >= r.y && y < r.y + r.h;
}

/* ---- Overrides ---- */

int lg_hide(lg_layout *l, const char *name, int hidden) {
	lg_pane *p = lg_find(l, name);

	if (!p)
		return -1;
	p->hide = hidden != 0;
	return 0;
}

int lg_text(lg_layout *l, const char *name, const char *utf8) {
	lg_pane *p = lg_find(l, name);
	char *copy;

	if (!p || !utf8)
		return -1;
	if (p->text && !strcmp(p->text, utf8))
		return 0;
	if (!(copy = malloc(strlen(utf8) + 1)))
		return -1;
	++lg_count.text_alloc;
	strcpy(copy, utf8);
	free(p->text);
	p->text = copy;
	return 0;
}

int lg_tint(lg_layout *l, const char *name, uint32_t rgba) {
	lg_pane *p = lg_find(l, name);

	if (!p)
		return -1;
	p->tint = rgba;
	return 0;
}

int lg_text_scale(lg_layout *l, const char *name, float s) {
	lg_pane *p = lg_find(l, name);

	if (!p)
		return -1;
	p->tscale = s;
	return 0;
}

int lg_material(lg_layout *l, const char *name, int mat) {
	lg_pane *p = lg_find(l, name);

	if (!p)
		return -1;
	p->material = mat;
	return 0;
}

void lg_reset(lg_layout *l) {
	int i;

	for (i = 0; i < l->count; ++i) {
		lg_pane *p = &l->pane[i];

		p->hide = 0;
		p->tint = 0;
		p->material = -1;
		p->tscale = 0;
		free(p->text);
		p->text = NULL;
	}
}

/* ---- Text ---- */

int lg_utf8_get(const char *s, uint32_t *code) {
	const uint8_t *u = (const uint8_t *) s;
	int n, i;
	uint32_t c;

	if (u[0] < 0x80) {
		*code = u[0];
		return 1;
	}
	n = u[0] >= 0xF0 ? 4 : u[0] >= 0xE0 ? 3 : u[0] >= 0xC0 ? 2 : 0;
	if (!n || u[0] > 0xF4) {
		*code = 0xFFFD;
		return 1;
	}
	c = u[0] & (0x3F >> (n - 1));
	for (i = 1; i < n; ++i) {
		if ((u[i] & 0xC0) != 0x80) {
			*code = 0xFFFD;
			return i;
		}
		c = c << 6 | (u[i] & 0x3F);
	}
	*code = c > 0x10FFFF || (c >= 0xD800 && c < 0xE000) ? 0xFFFD : c;
	return n;
}

int lg_utf8_put(uint32_t c, char *out) {
	if (c < 0x80) {
		out[0] = (char) c;
		return 1;
	}
	if (c < 0x800) {
		out[0] = (char) (0xC0 | c >> 6);
		out[1] = (char) (0x80 | (c & 0x3F));
		return 2;
	}
	if (c < 0x10000) {
		out[0] = (char) (0xE0 | c >> 12);
		out[1] = (char) (0x80 | (c >> 6 & 0x3F));
		out[2] = (char) (0x80 | (c & 0x3F));
		return 3;
	}
	out[0] = (char) (0xF0 | c >> 18);
	out[1] = (char) (0x80 | (c >> 12 & 0x3F));
	out[2] = (char) (0x80 | (c >> 6 & 0x3F));
	out[3] = (char) (0x80 | (c & 0x3F));
	return 4;
}

/* The pen's move over one code at the font's scale sx: a glyph the font
 * cannot give moves it by the spacing alone. */
static float advance(const wf_font *f, const lg_pane *p, float sx, uint32_t code) {
	wf_glyph_width w;
	int g = wf_font_glyph(f, code, NULL);

	if (g < 0 || wf_font_width(f, g, &w) < 0)
		w.advance = 0;
	return w.advance * sx + p->p.char_space;
}

static float scale_of(const wf_font *f, const lg_pane *p, int down) {
	float ts = p->tscale > 0 ? p->tscale : 1.0f;

	return down ? ts * p->p.font_size[1] / f->height : ts * p->p.font_size[0] / f->width;
}

float lg_text_advance(const wf_font *f, const lg_pane *p, uint32_t code) {
	if (!f || !f->width || p->p.kind != WF_TXT)
		return 0;
	return advance(f, p, scale_of(f, p, 0), code);
}

int lg_text_layout(const wf_font *f, const lg_pane *p, lg_text_lines *t) {
	float w = p->size[0], h = p->size[1], x0, y0, x1, y1, bx, bw = 0, lw = 0;
	int i, s, room;

	if (!f || !f->width || !f->height || p->p.kind != WF_TXT)
		return -1;
	t->sx = scale_of(f, p, 0);
	t->sy = scale_of(f, p, 1);
	if (t->sx <= 0 || t->sy <= 0)
		return -1;
	room = (p->text ? (int) strlen(p->text) : p->p.text_len / 2) + 1;   // codes, at most, and the end
	if (room > t->room) {
		uint32_t *c = realloc(t->code, room * sizeof(*c));
		float *x = c ? realloc(t->x, room * sizeof(*x)) : NULL;

		if (c)
			t->code = c;
		if (!x)
			return -1;
		t->x = x;
		t->room = room;
	}
	t->n = lg_text_codes(p, t->code, room - 1);
	t->lf = f->line_feed * t->sy + p->p.line_space;
	/* each code's advance, and the widest line */
	t->lines = 1;
	for (i = 0; i <= t->n; ++i)
		if (i < t->n && t->code[i] != '\n')
			lw += t->x[i] = advance(f, p, t->sx, t->code[i]);
		else {
			bw = lw > bw ? lw : bw;
			lw = 0;
			t->lines += i < t->n;
		}
	/* the block in the pane's rectangle, then each line's pen from its start */
	x0 = -w * (p->p.origin % 3) / 2;
	y0 = -h * (p->p.origin / 3) / 2;
	x1 = x0 + w;
	y1 = y0 + h;
	bx = x0 + (x1 - x0 - bw) * (p->p.text_origin % 3) / 2 + p->text_off[0];
	t->top = y0 + (y1 - y0 - ((t->lines - 1) * t->lf + f->height * t->sy)) * (p->p.text_origin / 3) / 2 +
	         p->text_off[1];   // the block ends with the last line's glyph cells
	for (s = 0; s <= t->n; s = i + 1) {
		float pen;

		lw = 0;
		for (i = s; i < t->n && t->code[i] != '\n'; ++i)
			lw += t->x[i];
		pen = bx + (bw - lw) * p->p.text_align / 2;
		for (i = s; i < t->n && t->code[i] != '\n'; ++i) {
			float a = t->x[i];

			t->x[i] = pen;
			pen += a;
		}
		t->x[i] = pen;   // the line's end: its '\n', or the text's
	}
	return 0;
}

void lg_text_lines_free(lg_text_lines *t) {
	free(t->code);
	free(t->x);
	memset(t, 0, sizeof(*t));
}

int lg_text_caret(lg_layout *l, const wf_font *f, const char *name, int pos, lg_rect *out) {
	lg_text_lines t = { 0 };
	lg_pane *p = lg_find(l, name);
	int i, line = 0;
	float cy[2];

	if (!p)
		return -1;
	if (l->dirty)
		lg_relayout(l);
	if (lg_text_layout(f, p, &t) < 0) {
		lg_text_lines_free(&t);
		return -1;
	}
	pos = pos < 0 ? 0 : pos > t.n ? t.n : pos;
	for (i = 0; i < pos; ++i)
		line += t.code[i] == '\n';
	/* the glyph cells' top to bottom, in the pane's frame, then through its matrix */
	cy[0] = t.top + line * t.lf + (f->ascent - f->baseline) * t.sy;
	cy[1] = cy[0] + f->cell_h * t.sy;
	out->x = p->m[0] * t.x[pos] + p->m[1] * cy[0] + p->m[2];
	out->y = p->m[3] * t.x[pos] + p->m[4] * cy[0] + p->m[5];
	out->w = 0;
	out->h = p->m[4] * (cy[1] - cy[0]);
	lg_text_lines_free(&t);
	return 0;
}

int lg_text_codes(const lg_pane *p, uint32_t *out, int max) {
	int n = 0;

	if (p->p.kind != WF_TXT)
		return 0;
	if (p->text) {
		const char *s = p->text;

		while (*s && n < max) {
			uint32_t c;

			s += lg_utf8_get(s, &c);
			out[n++] = c;
		}
		return n;
	}
	if (p->p.text) {
		int i, len = p->p.text_len / 2;

		for (i = 0; i < len && n < max; ++i) {
			uint32_t c = (uint32_t) p->p.text[2 * i] << 8 | p->p.text[2 * i + 1];

			if (!c)
				break;
			if (c >= 0xD800 && c < 0xDC00 && i + 1 < len) {
				uint32_t lo = (uint32_t) p->p.text[2 * i + 2] << 8 | p->p.text[2 * i + 3];

				if (lo >= 0xDC00 && lo < 0xE000) {
					c = 0x10000 + ((c - 0xD800) << 10) + (lo - 0xDC00);
					++i;
				}
			}
			out[n++] = c;
		}
	}
	return n;
}
