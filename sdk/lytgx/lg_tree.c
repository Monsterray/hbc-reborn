/*
 * lg_tree.c - the pane tree of a layout (lytgx.h). Public domain.
 *
 * Each pane's position is relative to its parent's origin point, scaled and
 * turned by the parent: world = parent * T(x, -y) * Rz * S, an affine with
 * y down. The pane's own rectangle starts at that point and extends by its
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
	float tx = pv(q, 0, q->p.trans[0]), ty = pv(q, 1, q->p.trans[1]);
	float rad = pv(q, 5, q->p.rot[2]) * 3.14159265f / 180.0f, c = cosf(rad), s = sinf(rad);
	float sx = pv(q, 6, q->p.scale[0]), sy = pv(q, 7, q->p.scale[1]);
	float loc[6] = { c * sx, s * sy, tx, -s * sx, c * sy, -ty };
	float alpha = q->p.alpha / 255.0f;
	int k, ch;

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
	q->alpha = (parent ? parent->alpha : 1.0f) * alpha;
	q->raised = (parent && parent->raised) || (q->an && (q->an->set >> 2 & 1) && q->an->v[2] > 0);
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

	for (i = 0; i < l->count; ++i)
		place(l, &l->pane[i]);
	l->dirty = 0;
}

int lg_material_colours(const lg_layout *l, const lg_pane *p, int mat, int16_t c0[4], int16_t c1[4]) {
	wf_material m;
	int i;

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

void lg_close(lg_layout *l) {
	int i;

	lg_reset(l);
	for (i = 0; i < l->count; ++i)
		free(l->pane[i].an);
	free(l->gx);
	free(l->pane);
	memset(l, 0, sizeof(*l));
}

lg_pane *lg_find(const lg_layout *l, const char *name) {
	int i;

	for (i = 0; i < l->count; ++i)
		if (!strcmp(l->pane[i].p.name, name))
			return &l->pane[i];
	return NULL;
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

	if (!p)
		return -1;
	if (p->text && !strcmp(p->text, utf8))
		return 0;
	if (!(copy = malloc(strlen(utf8) + 1)))
		return -1;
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
