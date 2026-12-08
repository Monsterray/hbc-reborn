/*
 * wf_lyt.c - NW4R layouts, BRLYT (wiifmt.h). Public domain.
 *
 * Header "RLYT", then sections: lyt1 (the screen size), txl1 and fnl1 (the
 * texture and font names), mat1 (materials), and the pane tree: pan1, pic1,
 * txt1, wnd1 and bnd1 panes, with pas1 and pae1 around each pane's children.
 * A pane's section: flags 8, origin 9, alpha 10, name 12 (16 bytes),
 * translation 36, rotation 48, scale 60, size 68; then pic1's vertex colours
 * 76, material 92, UV sets 94, UVs 96; txt1's lengths 76, material 80,
 * font 82, text origin 84, alignment 85, text offset 88, colours 92 and 96,
 * font size 100, spacing 108. A material: name (20 bytes), three TEV colours
 * as s16 RGBA at 20, flags at 60 (bits 0-3: texture maps), then the maps.
 */

#include <string.h>

#include "wiifmt.h"

static uint32_t be32(const uint8_t *p) {
	return (uint32_t) p[0] << 24 | (uint32_t) p[1] << 16 | (uint32_t) p[2] << 8 | p[3];
}

static uint16_t be16(const uint8_t *p) {
	return (uint16_t) (p[0] << 8 | p[1]);
}

static float bef(const uint8_t *p) {
	uint32_t u = be32(p);
	float f;

	memcpy(&f, &u, 4);
	return f;
}

static int fits(const wf_lyt *l, uint32_t at, uint32_t n) {
	return at <= l->size && n <= l->size - at;
}

/* Section at p: its tag and length, if it fits. */
static int section(const wf_lyt *l, uint32_t p, uint32_t *len) {
	if (!fits(l, p, 8))
		return 0;
	*len = be32(l->d + p + 4);
	return *len >= 8 && fits(l, p, *len);
}

int wf_lyt_open(wf_lyt *l, const void *dv, size_t n) {
	const uint8_t *d = dv;
	uint32_t p, count, i, len;

	memset(l, 0, sizeof(*l));
	if (n < 16 || memcmp(d, "RLYT", 4))
		return WF_E_FORMAT;
	l->d = d;
	l->size = n;
	l->version = be16(d + 6);
	p = be16(d + 12);
	count = be16(d + 14);
	for (i = 0; i < count; ++i, p += len) {
		const uint8_t *s;

		if (!section(l, p, &len))
			return WF_E_SHORT;
		s = d + p;
		if (!memcmp(s, "lyt1", 4) && len >= 20) {
			l->width = bef(s + 12);
			l->height = bef(s + 16);
		} else if (!memcmp(s, "txl1", 4) && len >= 12) {
			l->txl1 = p;
			l->textures = be16(s + 8);
		} else if (!memcmp(s, "fnl1", 4) && len >= 12) {
			l->fnl1 = p;
			l->fonts = be16(s + 8);
		} else if (!memcmp(s, "mat1", 4) && len >= 12) {
			l->mat1 = p;
			l->materials = be16(s + 8);
		} else if (!memcmp(s, "pan1", 4) && !l->first_pane) {
			l->first_pane = p;
		}
	}
	return l->first_pane ? WF_OK : WF_E_FORMAT;
}

/* Name i of a txl1 or fnl1 list: offsets count from the table at +12. */
static const char *list_name(const wf_lyt *l, uint32_t sec, int count, int i) {
	uint32_t len, at;

	if (!sec || i < 0 || i >= count || !section(l, sec, &len) || 12 + 8 * (uint32_t) (i + 1) > len)
		return NULL;
	at = sec + 12 + be32(l->d + sec + 12 + 8 * (uint32_t) i);
	if (at >= sec + len || !memchr(l->d + at, 0, sec + len - at))
		return NULL;
	return (const char *) l->d + at;
}

const char *wf_lyt_texture(const wf_lyt *l, int i) {
	return list_name(l, l->txl1, l->textures, i);
}

const char *wf_lyt_font(const wf_lyt *l, int i) {
	return list_name(l, l->fnl1, l->fonts, i);
}

static uint8_t clamp8(int v) {
	return (uint8_t) (v < 0 ? 0 : v > 255 ? 255 : v);
}

int wf_lyt_material(const wf_lyt *l, int i, wf_material *m) {
	uint32_t len, off, next, at, end, k;
	int j;
	const uint8_t *s;

	memset(m, 0, sizeof(*m));
	if (!l->mat1 || i < 0 || i >= l->materials || !section(l, l->mat1, &len) ||
			12 + 4 * (uint32_t) (i + 1) > len)
		return WF_E_NOTFOUND;
	/* Offsets from mat1: compared with its length before they are added. */
	off = be32(l->d + l->mat1 + 12 + 4 * (uint32_t) i);
	next = i + 1 < l->materials && 12 + 4 * (uint32_t) (i + 2) <= len ?
	       be32(l->d + l->mat1 + 12 + 4 * (uint32_t) (i + 1)) : len;
	if (off > len || next > len || next < off || next - off < 64)
		return WF_E_SHORT;
	at = l->mat1 + off;
	end = l->mat1 + next;
	s = l->d + at;
	memcpy(m->name, s, 20);
	m->name[20] = 0;
	for (k = 0; k < 3; ++k) {
		const uint8_t *c = s + 20 + 8 * k;

		m->color[k] = (uint32_t) clamp8((int16_t) be16(c)) << 24 | (uint32_t) clamp8((int16_t) be16(c + 2)) << 16 |
		              (uint32_t) clamp8((int16_t) be16(c + 4)) << 8 | clamp8((int16_t) be16(c + 6));
	}
	m->textures = (int) (be32(s + 60) & 0xF);
	if (m->textures > 8 || at + 64 + 4u * (uint32_t) m->textures > end)
		return WF_E_FORMAT;
	for (k = 0; k < (uint32_t) m->textures; ++k) {
		m->tex[k] = be16(s + 64 + 4 * k);
		m->wrap_s[k] = s[66 + 4 * k];
		m->wrap_t[k] = s[67 + 4 * k];
	}
	m->srt_n = (int) (be32(s + 60) >> 4 & 0xF);
	if (m->srt_n > 4)
		m->srt_n = 4;
	if (at + 64 + 4u * (uint32_t) m->textures + 20u * (uint32_t) m->srt_n > end)
		m->srt_n = 0;
	for (k = 0; k < (uint32_t) m->srt_n; ++k)
		for (j = 0; j < 5; ++j)
			m->srt[k][j] = bef(s + 64 + 4 * m->textures + 20 * k + 4 * j);
	m->section = s;
	m->section_size = end - at;
	return WF_OK;
}

static void read_pane(const uint8_t *s, uint32_t len, wf_pane *p) {
	int k;

	p->flags = s[8];
	p->origin = s[9];
	p->alpha = s[10];
	memcpy(p->name, s + 12, 16);
	p->name[16] = 0;
	for (k = 0; k < 3; ++k) {
		p->trans[k] = bef(s + 36 + 4 * k);
		p->rot[k] = bef(s + 48 + 4 * k);
	}
	p->scale[0] = bef(s + 60);
	p->scale[1] = bef(s + 64);
	p->size[0] = bef(s + 68);
	p->size[1] = bef(s + 72);
	p->section = s;
	p->section_size = len;
	p->material = -1;
	p->font = -1;
	if (p->kind == WF_PIC && len >= 96) {
		for (k = 0; k < 4; ++k)
			p->vtx_color[k] = be32(s + 76 + 4 * k);
		p->material = be16(s + 92);
		p->uv_sets = s[94];
		if (p->uv_sets && len >= 128)
			for (k = 0; k < 8; ++k)
				p->uv[k] = bef(s + 96 + 4 * k);
	} else if (p->kind == WF_TXT && len >= 116) {
		uint32_t off = be32(s + 88);

		p->text_len = be16(s + 78);
		p->material = be16(s + 80);
		p->font = be16(s + 82);
		p->text_origin = s[84];
		p->text_align = s[85];
		p->text_top = be32(s + 92);
		p->text_bottom = be32(s + 96);
		p->font_size[0] = bef(s + 100);
		p->font_size[1] = bef(s + 104);
		p->char_space = bef(s + 108);
		p->line_space = bef(s + 112);
		if (p->text_len && off <= len && p->text_len <= len - off)
			p->text = s + off;
		else
			p->text_len = 0;
	} else if (p->kind == WF_WND && len >= 104) {
		uint32_t c = be32(s + 96);

		if (c <= len && len - c >= 20) {
			for (k = 0; k < 4; ++k)
				p->vtx_color[k] = be32(s + c + 4 * k);
			p->material = be16(s + c + 16);
			p->uv_sets = s[c + 18];
			if (p->uv_sets && len - c >= 52)
				for (k = 0; k < 8; ++k)
					p->uv[k] = bef(s + c + 20 + 4 * k);
		}
	}
}

int wf_lyt_next(const wf_lyt *l, wf_lyt_cursor *c, wf_pane *p) {
	uint32_t len;

	if (!c->at) {
		memset(c, 0, sizeof(*c));
		c->at = l->first_pane;
		c->last = -1;
	}
	while (section(l, c->at, &len)) {
		const uint8_t *s = l->d + c->at;
		int kind = -1;

		c->at += len;
		if (!memcmp(s, "pas1", 4)) {
			if (c->depth < 32)
				c->stack[c->depth] = c->last;
			++c->depth;
			continue;
		}
		if (!memcmp(s, "pae1", 4)) {
			if (c->depth)
				--c->depth;
			continue;
		}
		if (!memcmp(s, "pan1", 4))
			kind = WF_PANE;
		else if (!memcmp(s, "pic1", 4))
			kind = WF_PIC;
		else if (!memcmp(s, "txt1", 4))
			kind = WF_TXT;
		else if (!memcmp(s, "wnd1", 4))
			kind = WF_WND;
		else if (!memcmp(s, "bnd1", 4))
			kind = WF_BND;
		if (kind < 0)
			continue;
		if (len < 76)
			return WF_E_SHORT;
		memset(p, 0, sizeof(*p));
		p->kind = kind;
		p->depth = c->depth;
		p->parent = c->depth && c->depth <= 32 ? c->stack[c->depth - 1] : -1;
		read_pane(s, len, p);
		c->last = c->index++;
		return WF_OK;
	}
	/* The end of the file is the end of the panes; anything else is damage. */
	return c->at == l->size || (fits(l, c->at, 1) && c->at + 8 > l->size) ? WF_E_NOTFOUND : WF_E_SHORT;
}

int wf_lyt_find(const wf_lyt *l, const char *name, wf_pane *p) {
	wf_lyt_cursor c;
	int r;

	c.at = 0;
	while ((r = wf_lyt_next(l, &c, p)) == WF_OK)
		if (!strcmp(p->name, name))
			return WF_OK;
	return r;
}
