/*
 * wf_brres.c - NW4R BRRES: TEX0 textures and MDL0 models (wiifmt.h).
 * Public domain.
 *
 * Header "bres", the root section's offset at 0x0C; the root holds an index
 * group of folders, each an index group of entries. An index group: its
 * size, its count, then count+1 entries of 16 bytes (id, unknown, left,
 * right, name offset, data offset; both offsets from the group's start;
 * entry 0 is the group's own). MDL0 versions 8-11 as our sdk/mii reads the
 * Mii bodies (BrawlBox's notes, checked against Nintendo's files): group
 * offsets from 0x10, arrays with their GX type and fraction bits, shapes
 * with their vertex-format and primitive display lists, and the DrawOpa and
 * DrawXlu byte codes that pair materials with shapes.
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

static int fits(size_t size, uint32_t at, uint32_t n) {
	return at <= size && n <= size - at;
}

/* A NUL-terminated name at d+at, or NULL. */
static const char *name_at(const uint8_t *d, size_t size, uint32_t at) {
	if (at >= size || !memchr(d + at, 0, size - at))
		return NULL;
	return (const char *) d + at;
}

/* Index group at g: count, or -1. */
static int group_count(const uint8_t *d, size_t size, uint32_t g) {
	uint32_t n;

	if (!fits(size, g, 8))
		return -1;
	n = be32(d + g + 4);
	return n > 65535 || !fits(size, g, 8 + 16 * (n + 1)) ? -1 : (int) n;
}

static int group_entry(const uint8_t *d, size_t size, uint32_t g, int i, const char **name, uint32_t *data) {
	uint32_t e = g + 8 + 16 * (uint32_t) (i + 1);

	*name = name_at(d, size, g + be32(d + e + 8));
	*data = g + be32(d + e + 12);
	return *name && *data < size;
}

int wf_brres_open(wf_brres *b, const void *dv, size_t n) {
	const uint8_t *d = dv;
	uint32_t root;

	memset(b, 0, sizeof(*b));
	if (n < 16 || memcmp(d, "bres", 4))
		return WF_E_FORMAT;
	root = be16(d + 12);
	if (!fits(n, root, 16) || memcmp(d + root, "root", 4))
		return WF_E_FORMAT;
	b->d = d;
	b->size = n;
	b->root = root + 8;
	return group_count(d, n, b->root) < 0 ? WF_E_SHORT : WF_OK;
}

static uint32_t folder(const wf_brres *b, const char *name) {
	int n = group_count(b->d, b->size, b->root), i;

	for (i = 0; i < n; ++i) {
		const char *s;
		uint32_t g;

		if (group_entry(b->d, b->size, b->root, i, &s, &g) && !strcmp(s, name))
			return g;
	}
	return 0;
}

/* A sub-file's size: the u32 after its tag. */
static int sub_file(const wf_brres *b, uint32_t at, const uint8_t **sec, uint32_t *size) {
	uint32_t len;

	if (!fits(b->size, at, 8))
		return WF_E_SHORT;
	len = be32(b->d + at + 4);
	if (len < 8 || !fits(b->size, at, len))
		return WF_E_SHORT;
	*sec = b->d + at;
	*size = len;
	return WF_OK;
}

int wf_brres_count(const wf_brres *b, const char *fold) {
	uint32_t g = folder(b, fold);
	int n = g ? group_count(b->d, b->size, g) : 0;

	return n < 0 ? WF_E_SHORT : n;
}

int wf_brres_entry(const wf_brres *b, const char *fold, int i, const char **name, const uint8_t **sec,
                   uint32_t *size) {
	int n = wf_brres_count(b, fold);
	uint32_t at;

	if (n < 0)
		return n;
	if (i < 0 || i >= n)
		return WF_E_NOTFOUND;
	if (!group_entry(b->d, b->size, folder(b, fold), i, name, &at))
		return WF_E_SHORT;
	return sub_file(b, at, sec, size);
}

/* A damaged entry is passed over: the one asked for may still be whole. */
int wf_brres_find(const wf_brres *b, const char *fold, const char *name, const uint8_t **sec, uint32_t *size) {
	int n = wf_brres_count(b, fold), i;
	const char *s;

	if (n < 0)
		return n;
	for (i = 0; i < n; ++i)
		if (wf_brres_entry(b, fold, i, &s, sec, size) == WF_OK && !strcmp(s, name))
			return WF_OK;
	return WF_E_NOTFOUND;
}

int wf_tex0(const uint8_t *sec, uint32_t size, wf_tex *t) {
	uint32_t data;

	memset(t, 0, sizeof(*t));
	if (size < 0x34 || memcmp(sec, "TEX0", 4))
		return WF_E_FORMAT;
	data = be32(sec + 0x10);
	t->w = be16(sec + 0x1C);
	t->h = be16(sec + 0x1E);
	t->fmt = be32(sec + 0x20);
	t->levels = be32(sec + 0x24);
	if (!t->levels)
		t->levels = 1;
	t->wrap_s = t->wrap_t = 1;  /* the material says; GX_REPEAT until then */
	t->min = t->mag = 1;
	t->size = wf_tex_size(t->w, t->h, t->fmt);
	if (!t->size)
		return WF_E_FORMAT;
	if (!fits(size, data, t->size))
		return WF_E_SHORT;
	t->data = sec + data;
	return WF_OK;
}

/* ---- MDL0 ---- */

int wf_mdl0_open(wf_mdl0 *m, const uint8_t *sec, uint32_t size) {
	/* Versions 8 and 9 have no fur or user-data groups. */
	static const int v8[] = { WF_MDL_DEFS, WF_MDL_BONES, WF_MDL_VERTS, WF_MDL_NORMALS, WF_MDL_COLORS,
	                          WF_MDL_UVS, WF_MDL_MATERIALS, WF_MDL_TEV, WF_MDL_SHAPES, WF_MDL_TEXTURES,
	                          WF_MDL_PALETTES };
	int i, count;

	memset(m, 0, sizeof(*m));
	if (size < 0x10 + 4 * 14 || memcmp(sec, "MDL0", 4))
		return WF_E_FORMAT;
	m->d = sec;
	m->size = size;
	m->version = be32(sec + 8);
	if (m->version < 8 || m->version > 11)
		return WF_E_FORMAT;
	count = m->version <= 9 ? 11 : 14;
	for (i = 0; i < count; ++i) {
		int32_t off = (int32_t) be32(sec + 0x10 + 4 * i);
		int kind = count == 11 ? v8[i] : i;

		if (off > 0 && (uint32_t) off < size)
			m->group[kind] = (uint32_t) off;
	}
	return WF_OK;
}

int wf_mdl0_count(const wf_mdl0 *m, int kind) {
	int n;

	if (kind < 0 || kind >= 14 || !m->group[kind])
		return 0;
	n = group_count(m->d, m->size, m->group[kind]);
	return n < 0 ? WF_E_SHORT : n;   /* as wf_brres_count; up to 0.2.0 it was -1, WF_E_FORMAT */
}

int wf_mdl0_read_array(const wf_mdl0 *m, int kind, int i, wf_mdl0_array *a) {
	static const uint8_t bytes[] = { 1, 1, 2, 2, 4 };
	uint32_t at, data, comps;
	const uint8_t *e;
	const char *name;
	int k;

	memset(a, 0, sizeof(*a));
	if (kind != WF_MDL_VERTS && kind != WF_MDL_NORMALS && kind != WF_MDL_COLORS && kind != WF_MDL_UVS)
		return WF_E_FORMAT;
	if (i < 0 || i >= wf_mdl0_count(m, kind))
		return WF_E_NOTFOUND;
	if (!group_entry(m->d, m->size, m->group[kind], i, &name, &at) || !fits(m->size, at, 0x20))
		return WF_E_SHORT;
	e = m->d + at;
	data = at + be32(e + 8);
	a->name = name;
	a->comp = be32(e + 0x14);
	a->type = be32(e + 0x18);
	a->count = be16(e + 0x1E);
	if (kind == WF_MDL_COLORS) {
		a->stride = e[0x1C];
	} else {
		a->frac = e[0x1C];
		a->stride = e[0x1D];
		if (a->type > 4 || a->frac > 15)
			return WF_E_FORMAT;
		comps = kind == WF_MDL_UVS ? (a->comp ? 2 : 1) : kind == WF_MDL_NORMALS ? 3 : (a->comp ? 3 : 2);
		if (a->stride < comps * bytes[a->type])
			return WF_E_FORMAT;
		if (kind == WF_MDL_VERTS && fits(m->size, at, 0x38))
			for (k = 0; k < 3; ++k) {
				a->min[k] = bef(e + 0x20 + 4 * k);
				a->max[k] = bef(e + 0x2C + 4 * k);
			}
		else if (kind == WF_MDL_UVS && fits(m->size, at, 0x30))
			for (k = 0; k < 2; ++k) {
				a->min[k] = bef(e + 0x20 + 4 * k);
				a->max[k] = bef(e + 0x28 + 4 * k);
			}
	}
	if (!a->stride || !fits(m->size, data, (uint32_t) a->stride * a->count))
		return WF_E_SHORT;
	a->data = m->d + data;
	return WF_OK;
}

int wf_mdl0_read_shape(const wf_mdl0 *m, int i, wf_mdl0_shape *s) {
	uint32_t at, desc, dl, k;
	const uint8_t *e;
	const char *name;

	memset(s, 0, sizeof(*s));
	if (i < 0 || i >= wf_mdl0_count(m, WF_MDL_SHAPES))
		return WF_E_NOTFOUND;
	if (!group_entry(m->d, m->size, m->group[WF_MDL_SHAPES], i, &name, &at) || !fits(m->size, at, 0x60))
		return WF_E_SHORT;
	e = m->d + at;
	s->name = name;
	s->bone = (int32_t) be32(e + 8);
	s->vtxdesc_size = be32(e + 0x1C);
	s->dl_size = be32(e + 0x28);
	/* Offsets in 32 bits, as on the Wii: the one checked is the one used. */
	desc = at + 0x18 + be32(e + 0x20);
	dl = at + 0x24 + be32(e + 0x2C);
	if (!fits(m->size, desc, s->vtxdesc_size) || !fits(m->size, dl, s->dl_size))
		return WF_E_SHORT;
	s->vtxdesc = m->d + desc;
	s->dl = m->d + dl;
	s->vertices = be32(e + 0x40);   /* 0x3C is the shape's own index */
	s->faces = be32(e + 0x44);
	s->pos = (int16_t) be16(e + 0x48);
	s->nrm = (int16_t) be16(e + 0x4A);
	s->clr[0] = (int16_t) be16(e + 0x4C);
	s->clr[1] = (int16_t) be16(e + 0x4E);
	for (k = 0; k < 8; ++k)
		s->uv[k] = (int16_t) be16(e + 0x50 + 2 * k);
	return WF_OK;
}

int wf_mdl0_read_material(const wf_mdl0 *m, int i, wf_mdl0_material *mat) {
	uint32_t at, refs, k, count;
	const uint8_t *e;
	const char *name;

	memset(mat, 0, sizeof(*mat));
	if (i < 0 || i >= wf_mdl0_count(m, WF_MDL_MATERIALS))
		return WF_E_NOTFOUND;
	if (!group_entry(m->d, m->size, m->group[WF_MDL_MATERIALS], i, &name, &at) || !fits(m->size, at, 0x34))
		return WF_E_SHORT;
	e = m->d + at;
	mat->name = name;
	mat->xlu = (int) (be32(e + 0x10) >> 31);
	mat->cull = (int) be32(e + 0x18);
	count = be32(e + 0x2C);
	refs = at + be32(e + 0x30);
	if (count > 8 || !fits(m->size, refs, 0x34 * count))
		return WF_E_FORMAT;
	for (k = 0; k < count; ++k) {
		const uint8_t *r = m->d + refs + 0x34 * k;

		mat->tex[k] = name_at(m->d, m->size, refs + 0x34 * k + be32(r));
		if (!mat->tex[k])
			return WF_E_SHORT;
		mat->wrap_s[k] = (uint8_t) be32(r + 0x18);
		mat->wrap_t[k] = (uint8_t) be32(r + 0x1C);
	}
	mat->textures = (int) count;
	return WF_OK;
}

/* The draw byte codes: 0x01 ends a list, 0x04 draws (material, shape, bone:
 * u16 each, then a priority byte). Other codes do not occur in DrawOpa and
 * DrawXlu. */
int wf_mdl0_draw(const wf_mdl0 *m, int *i, int *material, int *shape, int *xlu) {
	static const char *const lists[] = { "DrawOpa", "DrawXlu" };
	int n = wf_mdl0_count(m, WF_MDL_DEFS), seen = 0, l, j;

	for (l = 0; l < 2; ++l) {
		for (j = 0; j < n; ++j) {
			const char *name;
			uint32_t at;

			if (!group_entry(m->d, m->size, m->group[WF_MDL_DEFS], j, &name, &at) || strcmp(name, lists[l]))
				continue;
			while (at < m->size && m->d[at] == 0x04 && fits(m->size, at, 8)) {
				if (seen++ == *i) {
					*material = be16(m->d + at + 1);
					*shape = be16(m->d + at + 3);
					*xlu = l;
					++*i;
					return WF_OK;
				}
				at += 8;
			}
		}
	}
	return WF_E_NOTFOUND;
}
