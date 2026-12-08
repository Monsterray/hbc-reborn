/*
 * wf_tex.c - GX textures and TPL files (wiifmt.h). Public domain.
 *
 * GX stores a texture as blocks (tiles) left to right, top to bottom: 8x8
 * texels for 4-bit formats, 8x4 for 8-bit, 4x4 for 16-bit; RGBA8 keeps a
 * block's AR pairs, then its GB pairs; CMPR is DXT1-like 4x4 blocks in 2x2
 * groups, big-endian, with GX's own blends. TPL: 0x0020AF30, the image count, the table's offset; each
 * table entry points at an image header and a palette header.
 */

#include <string.h>

#include "wiifmt.h"

static uint32_t be32(const uint8_t *p) {
	return (uint32_t) p[0] << 24 | (uint32_t) p[1] << 16 | (uint32_t) p[2] << 8 | p[3];
}

static uint16_t be16(const uint8_t *p) {
	return (uint16_t) (p[0] << 8 | p[1]);
}

/* Block width and height, and bits per texel. */
static int block(uint32_t fmt, uint32_t *bw, uint32_t *bh, uint32_t *bpp) {
	switch (fmt) {
	case WF_I4: case WF_C4: case WF_CMPR:
		*bw = 8; *bh = 8; *bpp = 4; return 1;
	case WF_I8: case WF_IA4: case WF_C8:
		*bw = 8; *bh = 4; *bpp = 8; return 1;
	case WF_IA8: case WF_RGB565: case WF_RGB5A3: case WF_C14X2:
		*bw = 4; *bh = 4; *bpp = 16; return 1;
	case WF_RGBA8:
		*bw = 4; *bh = 4; *bpp = 32; return 1;
	default:
		return 0;
	}
}

uint32_t wf_tex_size(uint32_t w, uint32_t h, uint32_t fmt) {
	uint32_t bw, bh, bpp;

	/* GX textures are 1 to 1024 texels a side; this also keeps the product
	 * below 2^32 for any header a damaged file can hold. */
	if (!block(fmt, &bw, &bh, &bpp) || !w || !h || w > 1024 || h > 1024)
		return 0;
	return ((w + bw - 1) / bw * bw) * ((h + bh - 1) / bh * bh) * bpp / 8;
}

static void rgb565(uint16_t c, uint8_t *o) {
	uint32_t r = c >> 11, g = c >> 5 & 0x3F, b = c & 0x1F;

	o[0] = (uint8_t) (r << 3 | r >> 2);
	o[1] = (uint8_t) (g << 2 | g >> 4);
	o[2] = (uint8_t) (b << 3 | b >> 2);
	o[3] = 255;
}

static void rgb5a3(uint16_t c, uint8_t *o) {
	if (c & 0x8000) {
		uint32_t r = c >> 10 & 0x1F, g = c >> 5 & 0x1F, b = c & 0x1F;

		o[0] = (uint8_t) (r << 3 | r >> 2);
		o[1] = (uint8_t) (g << 3 | g >> 2);
		o[2] = (uint8_t) (b << 3 | b >> 2);
		o[3] = 255;
	} else {
		uint32_t a = c >> 12 & 7;

		o[0] = (uint8_t) ((c >> 8 & 0xF) * 17);
		o[1] = (uint8_t) ((c >> 4 & 0xF) * 17);
		o[2] = (uint8_t) ((c & 0xF) * 17);
		o[3] = (uint8_t) (a << 5 | a << 2 | a >> 1);
	}
}

static void ia8(uint16_t c, uint8_t *o) {
	o[0] = o[1] = o[2] = (uint8_t) c;
	o[3] = (uint8_t) (c >> 8);
}

static void grey(uint8_t i, uint8_t *o) {
	o[0] = o[1] = o[2] = o[3] = i;
}

/* A palette entry. */
static int pal(const wf_tex *t, uint32_t i, uint8_t *o) {
	uint16_t c;

	if (!t->palette || i >= t->palette_count)
		return 0;
	c = be16(t->palette + 2 * i);
	if (t->palette_fmt == 0)
		ia8(c, o);
	else if (t->palette_fmt == 1)
		rgb565(c, o);
	else
		rgb5a3(c, o);
	return 1;
}

int wf_tex_rgba(const wf_tex *t, uint8_t *out, size_t out_size) {
	uint32_t bw, bh, bpp, bx, by, w = t->w, h = t->h;
	const uint8_t *p = t->data;
	uint8_t c[4];

	uint32_t need = wf_tex_size(w, h, t->fmt);

	if (!need || !block(t->fmt, &bw, &bh, &bpp))   /* an unknown format, or a side outside 1-1024 */
		return WF_E_FORMAT;
	if ((size_t) w * h * 4 > out_size)
		return WF_E_SPACE;
	if (t->size < need)
		return WF_E_SHORT;
	if ((t->fmt == WF_C4 || t->fmt == WF_C8 || t->fmt == WF_C14X2) && !t->palette)
		return WF_E_FORMAT;
	memset(out, 0, (size_t) w * h * 4);
#define PUT(x, y, col) do { if ((x) < w && (y) < h) memcpy(out + ((size_t) (y) * w + (x)) * 4, (col), 4); } while (0)
	for (by = 0; by < h; by += bh) {
		for (bx = 0; bx < w; bx += bw) {
			uint32_t x, y, k;

			switch (t->fmt) {
			case WF_I4:
			case WF_C4:
				for (y = 0; y < 8; ++y)
					for (x = 0; x < 8; x += 2, ++p) {
						if (t->fmt == WF_I4) {
							grey((uint8_t) ((*p >> 4) * 17), c);
							PUT(bx + x, by + y, c);
							grey((uint8_t) ((*p & 15) * 17), c);
							PUT(bx + x + 1, by + y, c);
						} else {
							if (pal(t, *p >> 4, c))
								PUT(bx + x, by + y, c);
							if (pal(t, *p & 15, c))
								PUT(bx + x + 1, by + y, c);
						}
					}
				break;
			case WF_I8:
			case WF_IA4:
			case WF_C8:
				for (y = 0; y < 4; ++y)
					for (x = 0; x < 8; ++x, ++p) {
						if (t->fmt == WF_I8) {
							grey(*p, c);
						} else if (t->fmt == WF_IA4) {
							c[0] = c[1] = c[2] = (uint8_t) ((*p & 15) * 17);
							c[3] = (uint8_t) ((*p >> 4) * 17);
						} else if (!pal(t, *p, c)) {
							continue;
						}
						PUT(bx + x, by + y, c);
					}
				break;
			case WF_IA8:
			case WF_RGB565:
			case WF_RGB5A3:
			case WF_C14X2:
				for (y = 0; y < 4; ++y)
					for (x = 0; x < 4; ++x, p += 2) {
						uint16_t v = be16(p);

						if (t->fmt == WF_IA8)
							ia8(v, c);
						else if (t->fmt == WF_RGB565)
							rgb565(v, c);
						else if (t->fmt == WF_RGB5A3)
							rgb5a3(v, c);
						else if (!pal(t, v & 0x3FFF, c))
							continue;
						PUT(bx + x, by + y, c);
					}
				break;
			case WF_RGBA8:
				for (k = 0; k < 16; ++k) {
					c[3] = p[2 * k];
					c[0] = p[2 * k + 1];
					c[1] = p[32 + 2 * k];
					c[2] = p[32 + 2 * k + 1];
					PUT(bx + k % 4, by + k / 4, c);
				}
				p += 64;
				break;
			case WF_CMPR:
				for (k = 0; k < 4; ++k, p += 8) {
					uint32_t sx = bx + (k & 1) * 4, sy = by + (k >> 1) * 4, idx = be32(p + 4), i, j;
					uint16_t c0 = be16(p), c1 = be16(p + 2);
					uint8_t cols[4][4];

					/* Not DXT1: GX blends 5/8 + 3/8, and with c0 <= c1 its
					 * colour 3 is the average, transparent (Dolphin's
					 * DecodeDXTBlock and DXTBlend). */
					rgb565(c0, cols[0]);
					rgb565(c1, cols[1]);
					for (j = 0; j < 3; ++j) {
						if (c0 > c1) {
							cols[2][j] = (uint8_t) ((5 * cols[0][j] + 3 * cols[1][j]) >> 3);
							cols[3][j] = (uint8_t) ((3 * cols[0][j] + 5 * cols[1][j]) >> 3);
						} else {
							cols[2][j] = cols[3][j] = (uint8_t) ((cols[0][j] + cols[1][j]) / 2);
						}
					}
					cols[2][3] = 255;
					cols[3][3] = c0 > c1 ? 255 : 0;
					for (i = 0; i < 16; ++i)
						PUT(sx + i % 4, sy + i / 4, cols[idx >> (30 - 2 * i) & 3]);
				}
				break;
			}
		}
	}
#undef PUT
	return WF_OK;
}

/* ---- TPL ---- */

int wf_tpl_count(const void *dv, size_t n) {
	const uint8_t *d = dv;
	uint32_t count, table;

	if (n < 12 || be32(d) != 0x0020AF30u)
		return WF_E_FORMAT;
	count = be32(d + 4);
	table = be32(d + 8);
	if (table > n || count > (n - table) / 8)
		return WF_E_SHORT;
	return (int) count;
}

int wf_tpl_get(const void *dv, size_t n, int index, wf_tex *t) {
	const uint8_t *d = dv;
	int count = wf_tpl_count(d, n);
	uint32_t img, palh, data;

	memset(t, 0, sizeof(*t));
	if (count < 0)
		return count;
	if (index < 0 || index >= count)
		return WF_E_NOTFOUND;
	img = be32(d + be32(d + 8) + 8 * (uint32_t) index);
	palh = be32(d + be32(d + 8) + 8 * (uint32_t) index + 4);
	if (img > n || n - img < 0x24)
		return WF_E_SHORT;
	t->h = be16(d + img);
	t->w = be16(d + img + 2);
	t->fmt = be32(d + img + 4);
	data = be32(d + img + 8);
	t->wrap_s = be32(d + img + 12);
	t->wrap_t = be32(d + img + 16);
	t->min = be32(d + img + 20);
	t->mag = be32(d + img + 24);
	t->levels = d[img + 0x22] > d[img + 0x21] ? d[img + 0x22] - d[img + 0x21] + 1u : 1u;
	t->size = wf_tex_size(t->w, t->h, t->fmt);
	if (!t->size || !t->w || !t->h)
		return WF_E_FORMAT;
	if (data > n || t->size > n - data)
		return WF_E_SHORT;
	t->data = d + data;
	if (palh && (t->fmt == WF_C4 || t->fmt == WF_C8 || t->fmt == WF_C14X2)) {
		uint32_t pd;

		if (palh > n || n - palh < 12)
			return WF_E_SHORT;
		t->palette_count = be16(d + palh);
		t->palette_fmt = be32(d + palh + 4);
		pd = be32(d + palh + 8);
		if (pd > n || t->palette_count * 2u > n - pd)
			return WF_E_SHORT;
		t->palette = d + pd;
	}
	return WF_OK;
}
