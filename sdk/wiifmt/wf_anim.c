/*
 * wf_anim.c - NW4R layout animations, BRLAN (wiifmt.h). Public domain.
 *
 * Header "RLAN" (16 bytes: tag, byte order, version, size, header size,
 * section count), then one pai1 section:
 *   +8 frame count (u16), +10 loop flag (u8), +12 texture count (u16),
 *   +14 entry count (u16), +16 offset of the entry table, +20 the texture
 *   name offsets (relative to +20) when there are any.
 * The entry table is a list of u32 offsets from the pai1 section. An entry:
 *   name (20 bytes: a pane, or a material when the flag is set), tag count
 *   (u8), material flag (u8), 2 pad, tag offsets (u32, from the entry).
 * A tag: "RLPA" (pane: 0-2 translate, 3-5 rotate, 6-7 scale, 8-9 size),
 *   "RLVC" (vertex colour 0-15, four corners of RGBA; 16 the pane's alpha),
 *   "RLMC" (material colour: 4-7 black, 8-11 white, 12-15 the third, RGBA),
 *   "RLTS" (texture SRT: map index, 0-1 translate, 2 rotate, 3-4 scale),
 *   "RLTP" (texture pattern: map index), "RLVI" (visibility); then a count
 *   (u8), 3 pad, and the curves' offsets (u32, from the tag).
 * A curve: index (u8: the texture map of RLTS and RLTP), target (u8), key
 *   type (u16: 0x100 step, 0x200 Hermite), key count (u16), 2 pad, key
 *   offset (u32, from the curve). A Hermite key is three floats (frame,
 *   value, slope); a step key is a float frame, a u16 value and 2 pad.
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

static int fits(const wf_anim *a, uint32_t at, uint32_t n) {
	return at <= a->size && n <= a->size - at;
}

int wf_anim_open(wf_anim *a, const void *dv, size_t n) {
	const uint8_t *d = dv;
	uint32_t p, count, i, len;

	memset(a, 0, sizeof(*a));
	if (n < 16 || memcmp(d, "RLAN", 4))
		return WF_E_FORMAT;
	a->d = d;
	a->size = n;
	p = be16(d + 12);
	count = be16(d + 14);
	for (i = 0; i < count; ++i, p += len) {
		if (!fits(a, p, 8))
			return WF_E_SHORT;
		len = be32(d + p + 4);
		if (len < 8 || !fits(a, p, len))
			return WF_E_SHORT;
		if (!memcmp(d + p, "pai1", 4)) {
			uint32_t table;

			if (len < 20)
				return WF_E_SHORT;
			table = be32(d + p + 16);
			a->frames = be16(d + p + 8);
			a->loop = d[p + 10];
			a->textures = be16(d + p + 12);
			a->entries = be16(d + p + 14);
			if (table > len || 4 * (uint32_t) a->entries > len - table ||
					4 * (uint32_t) a->textures > len - 20)
				return WF_E_SHORT;
			a->pai1 = p;
			a->pai1_size = len;
			a->table = table;
			return WF_OK;
		}
	}
	return WF_E_FORMAT;
}

const char *wf_anim_texture(const wf_anim *a, int i) {
	uint32_t at, end = a->pai1 + a->pai1_size;

	if (!a->pai1 || i < 0 || i >= a->textures)
		return NULL;
	at = a->pai1 + 20 + be32(a->d + a->pai1 + 20 + 4 * (uint32_t) i);
	if (at < a->pai1 + 20 || at >= end || !memchr(a->d + at, 0, end - at))
		return NULL;
	return (const char *) a->d + at;
}

/* The tag at offset `at` and its curve count: 1, or 0 if it is damaged. */
static int tag_at(const wf_anim *a, uint32_t at, uint32_t end, const uint8_t **t, int *n) {
	if (at > end || end - at < 8)
		return 0;
	*t = a->d + at;
	*n = (*t)[4];
	return 4 * (uint32_t) *n <= end - at - 8;
}

int wf_anim_entry(const wf_anim *a, int i, wf_anim_ent *e) {
	uint32_t end = a->pai1 + a->pai1_size, at, k;
	const uint8_t *s;

	memset(e, 0, sizeof(*e));
	if (!a->pai1 || i < 0 || i >= a->entries)
		return WF_E_NOTFOUND;
	at = a->pai1 + be32(a->d + a->pai1 + a->table + 4 * (uint32_t) i);
	if (at < a->pai1 || at > end || end - at < 24)
		return WF_E_SHORT;
	s = a->d + at;
	memcpy(e->name, s, 20);
	e->name[20] = 0;
	e->tags = s[20];
	e->material = s[21];
	if (4 * (uint32_t) e->tags > end - at - 24)
		return WF_E_SHORT;
	e->at = at;
	for (k = 0; k < (uint32_t) e->tags; ++k) {
		const uint8_t *t;
		int n;
		uint32_t to = be32(s + 24 + 4 * k);

		if (to > end - at || !tag_at(a, at + to, end, &t, &n))
			return WF_E_SHORT;
		e->curves += n;
	}
	return WF_OK;
}

int wf_anim_curve(const wf_anim *a, const wf_anim_ent *e, int i, wf_anim_crv *c) {
	uint32_t end = a->pai1 + a->pai1_size, k;
	const uint8_t *s;

	memset(c, 0, sizeof(*c));
	if (i < 0 || i >= e->curves)
		return WF_E_NOTFOUND;
	s = a->d + e->at;
	for (k = 0; k < (uint32_t) e->tags; ++k) {
		uint32_t to = be32(s + 24 + 4 * k), tat, cat, ko;
		const uint8_t *t, *r;
		int n;
		uint32_t keys, size;

		if (to > end - e->at || !tag_at(a, tat = e->at + to, end, &t, &n))
			return WF_E_SHORT;
		if (i >= n) {
			i -= n;
			continue;
		}
		cat = tat + be32(t + 8 + 4 * (uint32_t) i);
		if (cat > end || end - cat < 12)
			return WF_E_SHORT;
		r = a->d + cat;
		memcpy(c->tag, t, 4);
		c->tag[4] = 0;
		c->index = r[0];
		c->target = r[1];
		c->type = be16(r + 2) >> 8;
		keys = be16(r + 4);
		ko = be32(r + 8);
		size = c->type == WF_KEY_HERMITE ? 12 : c->type == WF_KEY_STEP ? 8 : 0;
		if (!size)
			return WF_E_FORMAT;
		if (ko > end - cat || keys * size > end - cat - ko)
			return WF_E_SHORT;
		c->keys = (int) keys;
		c->data = a->d + cat + ko;
		return WF_OK;
	}
	return WF_E_NOTFOUND;
}

float wf_anim_eval(const wf_anim_crv *c, float f) {
	int i, n = c->keys;

	if (n <= 0 || !c->data)
		return 0;
	if (c->type == WF_KEY_STEP) {
		const uint8_t *k = c->data;
		int pick = 0;

		for (i = 0; i < n; ++i)
			if (bef(k + 8 * i) <= f)
				pick = i;
		return (float) be16(k + 8 * pick + 4);
	}
	{
		const uint8_t *k = c->data;
		float f0, f1, v0, v1, s0, s1, t, t2, t3, dt;

		if (n == 1 || f <= bef(k))
			return bef(k + 4);
		if (f >= bef(k + 12 * (n - 1)))
			return bef(k + 12 * (n - 1) + 4);
		for (i = 0; i + 2 < n && f >= bef(k + 12 * (i + 1)); ++i)
			;
		f0 = bef(k + 12 * i);
		v0 = bef(k + 12 * i + 4);
		s0 = bef(k + 12 * i + 8);
		f1 = bef(k + 12 * (i + 1));
		v1 = bef(k + 12 * (i + 1) + 4);
		s1 = bef(k + 12 * (i + 1) + 8);
		dt = f1 - f0;
		if (dt <= 0)
			return v1;
		t = (f - f0) / dt;
		t2 = t * t;
		t3 = t2 * t;
		return (2 * t3 - 3 * t2 + 1) * v0 + (t3 - 2 * t2 + t) * dt * s0 + (-2 * t3 + 3 * t2) * v1 +
		       (t3 - t2) * dt * s1;
	}
}
