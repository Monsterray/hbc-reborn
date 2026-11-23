/*
 * lg_gx.c - drawing the layouts with GX (lytgx.h). Public domain.
 *
 * A picture is shaded as the Wii does it, in two TEV stages. Stage 0 mixes
 * the material's colours by the texture: lerp(c0, c1, texture), colour and
 * alpha each (no texture: c1). Stage 1 multiplies by the vertex colour,
 * which carries the pane's vertex colours, tint and total alpha. Intensity
 * textures (I4, I8) give their intensity as alpha too, which is how the
 * layouts use them as masks. Text is one stage: the glyph's intensity as
 * alpha, the top-to-bottom gradient as colour.
 */

#include <malloc.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <gccore.h>

#include "lytgx.h"

#define SHEETS 16

/* ---- Textures of a layout, found once in the archive ---- */

typedef struct {
	wf_tex t;
	uint8_t state;           /* 0 not looked up, 1 usable, 2 not */
} tex_slot;

static tex_slot *get_tex(lg_layout *l, int idx) {
	tex_slot *s;
	const char *name;
	char path[96];
	const uint8_t *d;
	uint32_t n;

	if (idx < 0 || idx >= l->lyt.textures)
		return NULL;
	if (!l->gx && !(l->gx = calloc(l->lyt.textures, sizeof(tex_slot))))
		return NULL;
	s = &((tex_slot *) l->gx)[idx];
	if (!s->state) {
		s->state = 2;
		if ((name = wf_lyt_texture(&l->lyt, idx))) {
			snprintf(path, sizeof(path), "arc/timg/%s", name);
			/* Palette formats need GX_InitTlutObj; the layouts here use none. */
			if (wf_u8_find(l->arc, path, &d, &n) == WF_OK && wf_tpl_get(d, n, 0, &s->t) == WF_OK &&
					!((uintptr_t) s->t.data & 31) && s->t.fmt != WF_C4 && s->t.fmt != WF_C8 &&
					s->t.fmt != WF_C14X2)
				s->state = 1;
		}
	}
	return s->state == 1 ? s : NULL;
}

static void load_tex(const tex_slot *s, int wrap_s, int wrap_t) {
	GXTexObj o;

	GX_InitTexObj(&o, (void *) s->t.data, s->t.w, s->t.h, s->t.fmt, wrap_s, wrap_t, GX_FALSE);
	GX_InitTexObjFilterMode(&o, GX_LINEAR, GX_LINEAR);
	GX_LoadTexObj(&o, GX_TEXMAP0);
}

/* ---- State ---- */

static lg_view view;
static uint32_t frame_no;

static void tev_pass(int stage, int c_d, int a_d) {
	GX_SetTevColorIn(stage, GX_CC_ZERO, GX_CC_ZERO, GX_CC_ZERO, c_d);
	GX_SetTevAlphaIn(stage, GX_CA_ZERO, GX_CA_ZERO, GX_CA_ZERO, a_d);
}

static void tev_out(int stage) {
	GX_SetTevColorOp(stage, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);
	GX_SetTevAlphaOp(stage, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);
}

void lg_begin(const lg_view *v) {
	Mtx44 p;
	Mtx m;

	view = *v;
	++frame_no;
	GX_SetViewport(v->x, v->y, v->w, v->h, 0, v->z);
	GX_SetScissor((u32) v->x, (u32) v->y, (u32) (v->w + 0.5f), (u32) (v->h + 0.5f));
	/* y down: the top of the window is -win_h / 2 */
	guOrtho(p, -v->win_h / 2, v->win_h / 2, -v->win_w / 2, v->win_w / 2, 0.5f, 1.5f);
	GX_LoadProjectionMtx(p, GX_ORTHOGRAPHIC);
	guMtxIdentity(m);
	GX_LoadPosMtxImm(m, GX_PNMTX0);
	GX_SetCurrentMtx(GX_PNMTX0);
	GX_SetCullMode(GX_CULL_NONE);
	GX_SetZMode(GX_FALSE, GX_ALWAYS, GX_FALSE);
	GX_SetAlphaCompare(GX_ALWAYS, 0, GX_AOP_AND, GX_ALWAYS, 0);
	GX_SetBlendMode(GX_BM_BLEND, GX_BL_SRCALPHA, GX_BL_INVSRCALPHA, GX_LO_NOOP);
	GX_SetNumChans(1);
	GX_SetChanCtrl(GX_COLOR0A0, GX_DISABLE, GX_SRC_REG, GX_SRC_VTX, GX_LIGHTNULL, GX_DF_NONE, GX_AF_NONE);
	GX_SetNumTexGens(1);
	GX_SetTexCoordGen(GX_TEXCOORD0, GX_TG_MTX2x4, GX_TG_TEX0, GX_IDENTITY);
	GX_ClearVtxDesc();
	GX_SetVtxDesc(GX_VA_POS, GX_DIRECT);
	GX_SetVtxDesc(GX_VA_CLR0, GX_DIRECT);
	GX_SetVtxDesc(GX_VA_TEX0, GX_DIRECT);
	GX_SetVtxAttrFmt(GX_VTXFMT0, GX_VA_POS, GX_POS_XYZ, GX_F32, 0);
	GX_SetVtxAttrFmt(GX_VTXFMT0, GX_VA_CLR0, GX_CLR_RGBA, GX_RGBA8, 0);
	GX_SetVtxAttrFmt(GX_VTXFMT0, GX_VA_TEX0, GX_TEX_ST, GX_F32, 0);
	/* Glyph sheets are reused in place: whatever the GP cached is stale. */
	GX_InvalidateTexAll();
}

/* ---- Quads ---- */

static const float uv_full[8] = { 0, 0, 1, 0, 0, 1, 1, 1 };

/* c (RGBA) with the pane's tint and alpha. */
static uint32_t shade(const lg_pane *p, uint32_t c, int opaque) {
	uint32_t r = c >> 24, g = c >> 16 & 255, b = c >> 8 & 255, a = c & 255;

	if (opaque && !c)
		r = g = b = a = 255;
	if (p->tint) {
		r = r * (p->tint >> 24) / 255;
		g = g * (p->tint >> 16 & 255) / 255;
		b = b * (p->tint >> 8 & 255) / 255;
		a = a * (p->tint & 255) / 255;
	}
	a = (uint32_t) (a * p->alpha + 0.5f);
	return r << 24 | g << 16 | b << 8 | (a > 255 ? 255 : a);
}

static void vertex(float x, float y, uint32_t c, float s, float t) {
	GX_Position3f32(x, y, -1);
	GX_Color4u8(c >> 24, c >> 16 & 255, c >> 8 & 255, c & 255);
	GX_TexCoord2f32(s, t);
}

/* The rectangle (x0, y0)-(x1, y1) in the pane's own space, through its
 * matrix. col and uv: top-left, top-right, bottom-left, bottom-right. */
static void quad(const lg_pane *p, float x0, float y0, float x1, float y1, const uint32_t *col, const float *uv) {
	static const int order[4] = { 0, 1, 3, 2 };   /* TL TR BR BL */
	float lx[4] = { x0, x1, x0, x1 }, ly[4] = { y0, y0, y1, y1 };
	int i;

	GX_Begin(GX_QUADS, GX_VTXFMT0, 4);
	for (i = 0; i < 4; ++i) {
		int k = order[i];

		vertex(p->m[0] * lx[k] + p->m[1] * ly[k] + p->m[2], p->m[3] * lx[k] + p->m[4] * ly[k] + p->m[5], col[k],
		       uv[2 * k], uv[2 * k + 1]);
	}
	GX_End();
}

/* The material's two TEV stages. Returns its first texture, or NULL. */
static const tex_slot *use_material(lg_layout *l, const lg_pane *p, int mat) {
	wf_material m;
	const tex_slot *t = NULL;
	GXColorS10 c0, c1;

	if (mat < 0 || wf_lyt_material(&l->lyt, mat, &m) != WF_OK)
		return NULL;
	if (m.textures && (t = get_tex(l, m.tex[0])))
		load_tex(t, m.wrap_s[0], m.wrap_t[0]);
	c0 = (GXColorS10) { m.color[0] >> 24, m.color[0] >> 16 & 255, m.color[0] >> 8 & 255, m.color[0] & 255 };
	c1 = (GXColorS10) { m.color[1] >> 24, m.color[1] >> 16 & 255, m.color[1] >> 8 & 255, m.color[1] & 255 };
	if (p && p->an && p->an->set >> 27) {   /* an animation sets some of the material's colours */
		s16 *ch[8] = { &c0.r, &c0.g, &c0.b, &c0.a, &c1.r, &c1.g, &c1.b, &c1.a };
		int i;

		for (i = 0; i < 8; ++i)
			if (p->an->set >> (27 + i) & 1) {
				float v = p->an->v[27 + i];

				*ch[i] = (s16) (v < 0 ? 0 : v > 255 ? 255 : v + 0.5f);
			}
	}
	GX_SetTevColorS10(GX_TEVREG0, c0);
	GX_SetTevColorS10(GX_TEVREG1, c1);
	GX_SetNumTevStages(2);
	if (t) {
		GX_SetTevOrder(GX_TEVSTAGE0, GX_TEXCOORD0, GX_TEXMAP0, GX_COLORNULL);
		GX_SetTevColorIn(GX_TEVSTAGE0, GX_CC_C0, GX_CC_C1, GX_CC_TEXC, GX_CC_ZERO);
		GX_SetTevAlphaIn(GX_TEVSTAGE0, GX_CA_A0, GX_CA_A1, GX_CA_TEXA, GX_CA_ZERO);
	} else {
		GX_SetTevOrder(GX_TEVSTAGE0, GX_TEXCOORDNULL, GX_TEXMAP_NULL, GX_COLORNULL);
		GX_SetTevColorIn(GX_TEVSTAGE0, GX_CC_ZERO, GX_CC_ZERO, GX_CC_ZERO, GX_CC_C1);
		GX_SetTevAlphaIn(GX_TEVSTAGE0, GX_CA_ZERO, GX_CA_ZERO, GX_CA_ZERO, GX_CA_A1);
	}
	tev_out(GX_TEVSTAGE0);
	GX_SetTevOrder(GX_TEVSTAGE1, GX_TEXCOORDNULL, GX_TEXMAP_NULL, GX_COLOR0A0);
	GX_SetTevColorIn(GX_TEVSTAGE1, GX_CC_ZERO, GX_CC_CPREV, GX_CC_RASC, GX_CC_ZERO);
	GX_SetTevAlphaIn(GX_TEVSTAGE1, GX_CA_ZERO, GX_CA_APREV, GX_CA_RASA, GX_CA_ZERO);
	tev_out(GX_TEVSTAGE1);
	return t;
}

static void rect_of(const lg_pane *p, float *x0, float *y0, float *x1, float *y1) {
	float w = p->size[0], h = p->size[1];

	*x0 = -w * (p->p.origin % 3) / 2;
	*y0 = -h * (p->p.origin / 3) / 2;
	*x1 = *x0 + w;
	*y1 = *y0 + h;
}

static void four(const lg_pane *p, const uint32_t *vtx, int opaque, uint32_t *col) {
	int i;

	for (i = 0; i < 4; ++i)
		col[i] = shade(p, vtx[i], opaque);
}

static void draw_pic(lg_layout *l, lg_pane *p) {
	uint32_t col[4];
	float x0, y0, x1, y1;

	wf_material m;
	float uv[8];
	const float *src = p->p.uv_sets ? p->p.uv : uv_full;
	int mat = p->material >= 0 ? p->material : p->p.material, i;

	use_material(l, p, mat);
	four(p, p->vtx, l->opaque, col);
	rect_of(p, &x0, &y0, &x1, &y1);
	/* The material's texture SRT for the first map: rotated about the middle of the texture. */
	if (mat >= 0 && wf_lyt_material(&l->lyt, mat, &m) == WF_OK && m.textures && m.srt_n && m.srt[0][2] != 0) {
		float rad = m.srt[0][2] * 3.14159265f / 180.0f, c = cosf(rad), s = sinf(rad);

		for (i = 0; i < 4; ++i) {
			float u = src[2 * i] - 0.5f, v = src[2 * i + 1] - 0.5f;

			uv[2 * i] = c * u - s * v + 0.5f + m.srt[0][0];
			uv[2 * i + 1] = s * u + c * v + 0.5f + m.srt[0][1];
		}
		src = uv;
	}
	quad(p, x0, y0, x1, y1, col, src);
}

/* ---- Windows ---- */

static uint32_t be32(const uint8_t *b) {
	return (uint32_t) b[0] << 24 | (uint32_t) b[1] << 16 | (uint32_t) b[2] << 8 | b[3];
}

static float bef(const uint8_t *b) {
	uint32_t u = be32(b);
	float f;

	memcpy(&f, &u, 4);
	return f;
}

/* uv of the corner texture, flipped (1 = X, 2 = Y). */
static void flipped(int flip, float *uv) {
	static const float base[8] = { 0, 0, 1, 0, 0, 1, 1, 1 };
	int i;

	for (i = 0; i < 4; ++i) {
		int k = i ^ (flip & 1 ? 1 : 0) ^ (flip & 2 ? 2 : 0);

		uv[2 * i] = base[2 * k];
		uv[2 * i + 1] = base[2 * k + 1];
	}
}

static void draw_wnd(lg_layout *l, lg_pane *p) {
	const uint8_t *s = p->p.section;
	uint32_t len = p->p.section_size, foff, k, frames;
	float x0, y0, x1, y1, ov[4];
	uint32_t col[4], white[4];
	int i, mats[4], flips[4];
	const tex_slot *t;

	if (len < 104)
		return;
	rect_of(p, &x0, &y0, &x1, &y1);
	for (i = 0; i < 4; ++i)
		ov[i] = bef(s + 76 + 4 * i);
	frames = s[92];
	foff = be32(s + 100);
	/* the content, grown by l, r, t, b */
	use_material(l, p, p->material >= 0 ? p->material : p->p.material);
	four(p, p->vtx, l->opaque, col);
	quad(p, x0 - ov[0], y0 - ov[2], x1 + ov[1], y1 + ov[3], col, p->p.uv_sets ? p->p.uv : uv_full);
	if (frames != 1 && frames != 4)
		return;
	if (foff > len || len - foff < 4 * frames)
		return;
	for (k = 0; k < 4; ++k) {
		uint32_t at = be32(s + foff + 4 * (frames == 1 ? 0 : k));

		if (at > len || len - at < 3)
			return;
		mats[k] = s[at] << 8 | s[at + 1];
		flips[k] = frames == 1 ? (int) k : s[at + 2];
	}
	for (i = 0; i < 4; ++i)
		white[i] = shade(p, 0xFFFFFFFF, 0);
	for (k = 0; k < 4; ++k) {
		float fw, fh, uv[8], ue, ve, w = x1 - x0, h = y1 - y0, cx, cy;
		int fx = flips[k] & 1, fy = flips[k] >> 1 & 1;
		wf_material m;

		if (wf_lyt_material(&l->lyt, mats[k], &m) != WF_OK || !m.textures)
			continue;
		t = use_material(l, NULL, mats[k]);
		if (!t)
			continue;
		fw = t->t.w < w / 2 ? t->t.w : w / 2;
		fh = t->t.h < h / 2 ? t->t.h : h / 2;
		cx = k & 1 ? x1 - fw : x0;
		cy = k & 2 ? y1 - fh : y0;
		flipped(flips[k], uv);
		quad(p, cx, cy, cx + fw, cy + fh, white, uv);
		/* Each corner's strip along the edge between its neighbours: its
		 * inner row or column stretched. */
		ue = (t->t.w - 0.5f) / t->t.w;
		ve = (t->t.h - 0.5f) / t->t.h;
		if (!(k & 1)) {   /* a strip across the top or bottom, from the left corner */
			float hs[8] = { ue, fy ? 1.0f : 0.0f, ue, fy ? 1.0f : 0.0f, ue, fy ? 0.0f : 1.0f, ue, fy ? 0.0f : 1.0f };

			if (w > 2 * fw)
				quad(p, x0 + fw, cy, x1 - fw, cy + fh, white, hs);
		}
		if (!(k & 2)) {   /* a strip down the left or right side, from the top corner */
			float vs[8] = { fx ? 1.0f : 0.0f, ve, fx ? 0.0f : 1.0f, ve, fx ? 1.0f : 0.0f, ve, fx ? 0.0f : 1.0f, ve };

			if (h > 2 * fh)
				quad(p, cx, y0 + fh, cx + fw, y1 - fh, white, vs);
		}
	}
}

/* ---- The font ---- */

struct lg_font {
	wf_font f;
	struct {
		int idx;             /* the sheet in the font, -1 free */
		uint8_t *data;
		uint32_t used;       /* frame_no of its last use */
	} s[SHEETS];
};

lg_font *lg_font_load(const void *file, size_t size) {
	lg_font *f = calloc(1, sizeof(*f));
	int i;

	if (!f)
		return NULL;
	if (wf_font_open(&f->f, file, size) != WF_OK || f->f.sheet_w != 128 ||
			(f->f.sheet_fmt != WF_I4 && f->f.sheet_fmt != WF_I8) || !f->f.sheet_size ||
			f->f.sheet_size > 256 * 1024 || !f->f.width || !f->f.height) {
		free(f);
		return NULL;
	}
	for (i = 0; i < SHEETS; ++i)
		f->s[i].idx = -1;
	return f;
}

void lg_font_free(lg_font *f) {
	int i;

	if (!f)
		return;
	for (i = 0; i < SHEETS; ++i)
		free(f->s[i].data);
	free(f);
}

/* The sheet's data, unpacked into the cache, or NULL. */
static const uint8_t *font_sheet(lg_font *f, int idx) {
	int i, pick = -1;
	const uint8_t *src;

	for (i = 0; i < SHEETS; ++i)
		if (f->s[i].idx == idx) {
			f->s[i].used = frame_no;
			return f->s[i].data;
		}
	for (i = 0; i < SHEETS && pick < 0; ++i)   /* a free slot... */
		if (f->s[i].idx < 0)
			pick = i;
	if (pick < 0)   /* ...else the oldest not used this frame */
		for (i = 0; i < SHEETS; ++i)
			if (f->s[i].used != frame_no && (pick < 0 || f->s[i].used < f->s[pick].used))
				pick = i;
	if (pick < 0)
		return NULL;
	if (!f->s[pick].data && !(f->s[pick].data = memalign(32, (f->f.sheet_size + 31) & ~31u)))
		return NULL;
	f->s[pick].idx = -1;
	if (wf_font_sheet(&f->f, idx, &src, f->s[pick].data, f->f.sheet_size) < 0)
		return NULL;
	if (src != f->s[pick].data)
		memcpy(f->s[pick].data, src, f->f.sheet_size);
	DCFlushRange(f->s[pick].data, (f->f.sheet_size + 31) & ~31u);
	f->s[pick].idx = idx;
	f->s[pick].used = frame_no;
	return f->s[pick].data;
}

static float advance(lg_font *f, uint32_t code, float sx, float cs, wf_glyph_width *w, int *glyph) {
	*glyph = wf_font_glyph(&f->f, code, NULL);
	if (*glyph < 0 || wf_font_width(&f->f, *glyph, w) < 0) {
		w->left = 0;
		w->glyph_w = 0;
		w->advance = 0;
	}
	return w->advance * sx + cs;
}

float lg_font_width(lg_font *f, const char *utf8, float sx, float char_space) {
	float w = 0;

	while (*utf8) {
		uint32_t c;
		wf_glyph_width gw;
		int g;

		utf8 += lg_utf8_get(utf8, &c);
		w += advance(f, c, sx, char_space, &gw, &g);
	}
	return w;
}

/* ---- Text ---- */

#define MAX_TEXT 512

static void draw_text(lg_layout *l, lg_pane *p, lg_font *f) {
	uint32_t codes[MAX_TEXT];
	int n = lg_text_codes(p, codes, MAX_TEXT), i, lines = 1;
	float ts = p->tscale > 0 ? p->tscale : 1.0f;
	float sx = ts * p->p.font_size[0] / f->f.width, sy = ts * p->p.font_size[1] / f->f.height;
	float lf = f->f.line_feed * sy + p->p.line_space, bw = 0, bh, bx, by, x0, y0, x1, y1, w, h;
	float lw[32];
	/* A tint replaces the colour of a text: the Wii sets some in code (the file's has no alpha). */
	uint32_t top = shade(p, p->tint ? 0xFFFFFFFFu : p->p.text_top, 0);
	uint32_t bottom = shade(p, p->tint ? 0xFFFFFFFFu : p->p.text_bottom, 0);
	uint32_t col[4] = { top, top, bottom, bottom };
	int cur = -1;

	(void) l;
	if (n <= 0 || sx <= 0 || sy <= 0)
		return;
	/* the width of each line (the first 32) */
	memset(lw, 0, sizeof(lw));
	for (i = 0; i < n; ++i) {
		wf_glyph_width gw;
		int g;

		if (codes[i] == '\n') {
			if (lines < 32)
				++lines;
			continue;
		}
		lw[lines - 1] += advance(f, codes[i], sx, p->p.char_space, &gw, &g);
	}
	for (i = 0; i < lines; ++i)
		if (lw[i] > bw)
			bw = lw[i];
	bh = (lines - 1) * lf + f->f.height * sy;   /* the block ends with the last line's glyph cells */
	rect_of(p, &x0, &y0, &x1, &y1);
	w = x1 - x0;
	h = y1 - y0;
	bx = x0 + (w - bw) * (p->p.text_origin % 3) / 2;
	by = y0 + (h - bh) * (p->p.text_origin / 3) / 2;

	GX_SetNumTevStages(1);
	GX_SetTevOrder(GX_TEVSTAGE0, GX_TEXCOORD0, GX_TEXMAP0, GX_COLOR0A0);
	GX_SetTevColorIn(GX_TEVSTAGE0, GX_CC_ZERO, GX_CC_ZERO, GX_CC_ZERO, GX_CC_RASC);
	GX_SetTevAlphaIn(GX_TEVSTAGE0, GX_CA_ZERO, GX_CA_TEXA, GX_CA_RASA, GX_CA_ZERO);
	tev_out(GX_TEVSTAGE0);
	{
		int line = 0;
		float pen = bx + (bw - lw[0]) * p->p.text_align / 2;

		for (i = 0; i < n; ++i) {
			wf_glyph_width gw;
			int g, sheet, cx, cy;
			float adv;

			if (codes[i] == '\n') {
				++line;
				pen = bx + ((line < 32 ? bw - lw[line] : 0)) * p->p.text_align / 2;
				continue;
			}
			adv = advance(f, codes[i], sx, p->p.char_space, &gw, &g);
			if (gw.glyph_w && line < 32 && wf_font_cell(&f->f, g, &sheet, &cx, &cy) >= 0) {
				if (sheet != cur) {
					const uint8_t *data = font_sheet(f, sheet);
					GXTexObj o;

					if (!data) {
						pen += adv;
						continue;
					}
					GX_InitTexObj(&o, (void *) data, f->f.sheet_w, f->f.sheet_h, f->f.sheet_fmt, GX_CLAMP,
					              GX_CLAMP, GX_FALSE);
					GX_InitTexObjFilterMode(&o, GX_LINEAR, GX_LINEAR);
					GX_LoadTexObj(&o, GX_TEXMAP0);
					cur = sheet;
				}
				{
					float uv[8], gx0 = pen + gw.left * sx, gy0 = by + line * lf + (f->f.ascent - f->f.baseline) * sy;
					float s0 = (float) cx / f->f.sheet_w, s1 = (float) (cx + gw.glyph_w) / f->f.sheet_w;
					float t0 = (float) cy / f->f.sheet_h, t1 = (float) (cy + f->f.cell_h) / f->f.sheet_h;

					uv[0] = s0; uv[1] = t0; uv[2] = s1; uv[3] = t0;
					uv[4] = s0; uv[5] = t1; uv[6] = s1; uv[7] = t1;
					quad(p, gx0, gy0, gx0 + gw.glyph_w * sx, gy0 + f->f.cell_h * sy, col, uv);
				}
			}
			pen += adv;
		}
	}
}

int lg_text_caret(lg_layout *l, lg_font *f, const char *name, int pos, lg_rect *out) {
	uint32_t codes[MAX_TEXT];
	lg_pane *p = lg_find(l, name);
	int n, i, lines = 1, line = 0;
	float ts, sx, sy, lf, bw = 0, bh, x0, y0, x1, y1, bx, by, lw[32], pen;
	float cy[2];

	if (!p || !f)
		return -1;
	if (l->dirty)
		lg_relayout(l);
	n = lg_text_codes(p, codes, MAX_TEXT);
	ts = p->tscale > 0 ? p->tscale : 1.0f;
	sx = ts * p->p.font_size[0] / f->f.width;
	sy = ts * p->p.font_size[1] / f->f.height;
	lf = f->f.line_feed * sy + p->p.line_space;
	if (sx <= 0 || sy <= 0)
		return -1;
	memset(lw, 0, sizeof(lw));
	for (i = 0; i < n; ++i) {
		wf_glyph_width gw;
		int g;

		if (codes[i] == '\n') {
			if (lines < 32)
				++lines;
			continue;
		}
		lw[lines - 1] += advance(f, codes[i], sx, p->p.char_space, &gw, &g);
	}
	for (i = 0; i < lines; ++i)
		if (lw[i] > bw)
			bw = lw[i];
	bh = (lines - 1) * lf + f->f.height * sy;
	rect_of(p, &x0, &y0, &x1, &y1);
	bx = x0 + (x1 - x0 - bw) * (p->p.text_origin % 3) / 2;
	by = y0 + (y1 - y0 - bh) * (p->p.text_origin / 3) / 2;
	pen = bx + (bw - lw[0]) * p->p.text_align / 2;
	for (i = 0; i < n && i < pos; ++i) {
		wf_glyph_width gw;
		int g;

		if (codes[i] == '\n') {
			++line;
			pen = bx + (line < 32 ? bw - lw[line] : 0) * p->p.text_align / 2;
			continue;
		}
		pen += advance(f, codes[i], sx, p->p.char_space, &gw, &g);
	}
	if (line > 31)
		return -1;
	/* the glyph cells' top to bottom, in the pane's frame, then through its matrix */
	cy[0] = by + line * lf + (f->f.ascent - f->f.baseline) * sy;
	cy[1] = cy[0] + f->f.cell_h * sy;
	out->x = p->m[0] * pen + p->m[1] * cy[0] + p->m[2];
	out->y = p->m[3] * pen + p->m[4] * cy[0] + p->m[5];
	out->w = 0;
	out->h = p->m[4] * (cy[1] - cy[0]);
	return 0;
}

/* ---- Layouts ---- */

/* The panes in file order; pass 1 draws only what an animation raised (a
 * focused key grows over its neighbours), after the rest. */
void lg_draw(lg_layout *l, lg_font *font) {
	int i, skip = -1, pass, any = 0;

	if (l->dirty)
		lg_relayout(l);
	for (pass = 0; pass < 2; ++pass) {
		skip = -1;
		for (i = 0; i < l->count; ++i) {
			lg_pane *p = &l->pane[i];

			if (skip >= 0) {
				if (p->p.depth > skip)
					continue;
				skip = -1;
			}
			if (!(p->p.flags & 1) || p->hide || (p->an && p->an->vis == 0) || p->alpha <= 0) {
				skip = p->p.depth;
				continue;
			}
			if (pass == 0 && p->raised)
				any = 1;
			if (p->raised != pass)
				continue;
			if (p->p.kind == WF_PIC)
				draw_pic(l, p);
			else if (p->p.kind == WF_WND)
				draw_wnd(l, p);
			else if (p->p.kind == WF_TXT && font)
				draw_text(l, p, font);
		}
		if (!any)
			break;
	}
}

void lg_draw_fill(lg_layout *l, const char *name) {
	lg_pane *p = lg_find(l, name);
	lg_pane flat;
	uint32_t col[4];

	if (!p || p->p.kind != WF_PIC)
		return;
	use_material(l, p, p->material >= 0 ? p->material : p->p.material);
	/* a pane whose rectangle is the whole window, on the identity */
	memset(&flat, 0, sizeof(flat));
	flat.m[0] = flat.m[4] = 1;
	flat.alpha = p->alpha;
	flat.tint = p->tint;
	four(&flat, p->vtx, l->opaque, col);
	quad(&flat, -view.win_w / 2, -view.win_h / 2, view.win_w / 2, view.win_h / 2, col,
	     p->p.uv_sets ? p->p.uv : uv_full);
}

void lg_fill(lg_rect r, uint32_t rgba) {
	lg_pane flat;
	uint32_t col[4] = { rgba, rgba, rgba, rgba };

	memset(&flat, 0, sizeof(flat));
	flat.m[0] = flat.m[4] = 1;
	GX_SetNumTevStages(1);
	GX_SetTevOrder(GX_TEVSTAGE0, GX_TEXCOORDNULL, GX_TEXMAP_NULL, GX_COLOR0A0);
	tev_pass(GX_TEVSTAGE0, GX_CC_RASC, GX_CA_RASA);
	tev_out(GX_TEVSTAGE0);
	quad(&flat, r.x, r.y, r.x + r.w, r.y + r.h, col, uv_full);
}
