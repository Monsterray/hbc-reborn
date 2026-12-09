/*
 * wf_font.c - NW4R fonts, BRFNT and BRFNA (wiifmt.h). Public domain.
 *
 * Header "RFNT" or "RFNA", then sections: FINF (metrics, and the offsets of
 * the first TGLP, CWDH and CMAP data), TGLP (the glyph sheets), CWDH blocks
 * (widths for a run of glyphs) and CMAP blocks (character to glyph: a
 * direct run, a table, or a list of pairs), each chained to the next by an
 * offset. Offsets point at a section's data, 8 bytes past its tag. In a
 * BRFNA (the Wii's system font) each sheet is a u32 length and a Huffman
 * 0x28 stream. Cells sit one pixel apart on a sheet.
 */

#include <string.h>

#include "wiifmt.h"

static uint32_t be32(const uint8_t *p) {
	return (uint32_t) p[0] << 24 | (uint32_t) p[1] << 16 | (uint32_t) p[2] << 8 | p[3];
}

static uint16_t be16(const uint8_t *p) {
	return (uint16_t) (p[0] << 8 | p[1]);
}

static int fits(const wf_font *f, uint32_t at, uint32_t n) {
	return at <= f->size && n <= f->size - at;
}

int wf_font_open(wf_font *f, const void *dv, size_t n) {
	const uint8_t *d = dv;
	uint32_t p, sections, i, finf = 0;

	memset(f, 0, sizeof(*f));
	if (n < 16 || (memcmp(d, "RFNT", 4) && memcmp(d, "RFNA", 4)))
		return WF_E_FORMAT;
	f->d = d;
	f->size = n;
	f->packed = d[3] == 'A';
	p = be16(d + 12);
	sections = be16(d + 14);
	for (i = 0; i < sections; ++i) {
		uint32_t len;

		if (!fits(f, p, 8))
			return WF_E_SHORT;
		len = be32(d + p + 4);
		if (len < 8 || !fits(f, p, len))
			return WF_E_SHORT;
		if (!memcmp(d + p, "FINF", 4))
			finf = p + 8;
		p += len;
	}
	if (!finf || !fits(f, finf, 20))
		return WF_E_FORMAT;
	f->type = d[finf];
	f->line_feed = d[finf + 1];
	f->default_glyph = be16(d + finf + 2);
	f->default_left = (int8_t) d[finf + 4];
	f->default_glyph_w = d[finf + 5];
	f->default_advance = d[finf + 6];
	f->encoding = d[finf + 7];
	f->tglp = be32(d + finf + 8);
	f->cwdh = be32(d + finf + 12);
	f->cmap = be32(d + finf + 16);
	if (fits(f, finf, 23)) {
		f->height = d[finf + 20];
		f->width = d[finf + 21];
		f->ascent = d[finf + 22];
	}
	if (!fits(f, f->tglp, 24))
		return WF_E_SHORT;
	p = f->tglp;
	f->cell_w = d[p];
	f->cell_h = d[p + 1];
	f->baseline = d[p + 2];
	f->sheet_size = be32(d + p + 4);
	f->sheets = be16(d + p + 8);
	f->sheet_fmt = be16(d + p + 10) & 0x7FFF;
	f->cols = be16(d + p + 12);
	f->rows = be16(d + p + 14);
	f->sheet_w = be16(d + p + 16);
	f->sheet_h = be16(d + p + 18);
	/* GX reads a whole sheet: sheet_size must hold one. */
	if (!f->cols || !f->rows || !f->sheets || !wf_tex_size(f->sheet_w, f->sheet_h, f->sheet_fmt) ||
			f->sheet_size < wf_tex_size(f->sheet_w, f->sheet_h, f->sheet_fmt))
		return WF_E_FORMAT;
	return WF_OK;
}

int wf_font_glyph(const wf_font *f, uint32_t code, int *found) {
	uint32_t at = f->cmap;
	int hops = 0;

	if (found)
		*found = 0;
	while (at && fits(f, at, 12) && hops++ < 4096) {
		const uint8_t *s = f->d + at;
		uint32_t lo = be16(s), hi = be16(s + 2), how = be16(s + 4);

		if (code >= lo && code <= hi) {
			uint32_t g = 0xFFFF;

			if (how == 0 && fits(f, at, 14)) {
				g = be16(s + 12) + code - lo;
			} else if (how == 1 && fits(f, at, 14 + 2 * (hi - lo + 1))) {
				g = be16(s + 12 + 2 * (code - lo));
			} else if (how == 2 && fits(f, at, 14)) {
				uint32_t count = be16(s + 12), a = 0, b = count;

				if (!fits(f, at, 14 + 4 * count))
					break;
				while (a < b) {          /* pairs are sorted by character */
					uint32_t m = (a + b) / 2, c = be16(s + 14 + 4 * m);

					if (c == code) {
						g = be16(s + 16 + 4 * m);
						break;
					}
					if (c < code)
						a = m + 1;
					else
						b = m;
				}
			}
			if (g != 0xFFFF) {
				if (found)
					*found = 1;
				return (int) g;
			}
		}
		at = be32(s + 8);
	}
	return f->default_glyph;
}

int wf_font_width(const wf_font *f, int glyph, wf_glyph_width *w) {
	uint32_t at = f->cwdh;
	int hops = 0;

	w->left = f->default_left;
	w->glyph_w = f->default_glyph_w;
	w->advance = f->default_advance;
	while (at && fits(f, at, 8) && hops++ < 4096) {
		const uint8_t *s = f->d + at;
		uint32_t first = be16(s), last = be16(s + 2);

		if ((uint32_t) glyph >= first && (uint32_t) glyph <= last) {
			uint32_t e = 8 + 3 * ((uint32_t) glyph - first);

			if (!fits(f, at, e + 3))
				return WF_E_SHORT;
			w->left = (int8_t) s[e];
			w->glyph_w = s[e + 1];
			w->advance = s[e + 2];
			return WF_OK;
		}
		at = be32(s + 4);
	}
	return WF_E_NOTFOUND;
}

int wf_font_cell(const wf_font *f, int glyph, int *sheet, int *x, int *y) {
	uint32_t per = (uint32_t) f->cols * f->rows, k;

	if (glyph < 0 || (uint32_t) glyph >= per * f->sheets)
		return WF_E_NOTFOUND;
	*sheet = (int) ((uint32_t) glyph / per);
	k = (uint32_t) glyph % per;
	/* Each block is the cell plus a one-texel gap at its top and left: the
	 * glyph starts one texel in (NW4R's ResFontBase::GetGlyphFromIndex adds 1
	 * to the block's x and y). A quad on the gap row would sample, with
	 * GX_LINEAR, the bottom row of the cell above. */
	*x = (int) (k % f->cols * (f->cell_w + 1u) + 1u);
	*y = (int) (k / f->cols * (f->cell_h + 1u) + 1u);
	return WF_OK;
}

long wf_font_sheet(const wf_font *f, int i, const uint8_t **sheet, uint8_t *out, size_t out_size) {
	uint32_t at;
	int k;

	if (i < 0 || i >= f->sheets)
		return WF_E_NOTFOUND;
	at = be32(f->d + f->tglp + 20);
	if (!f->packed) {
		at += (uint32_t) i * f->sheet_size;
		if (!fits(f, at, f->sheet_size))
			return WF_E_SHORT;
		*sheet = f->d + at;
		return (long) f->sheet_size;
	}
	for (k = 0; k < i; ++k) {
		if (!fits(f, at, 4))
			return WF_E_SHORT;
		at += 4 + be32(f->d + at);
	}
	if (!fits(f, at, 4) || !fits(f, at + 4, be32(f->d + at)))
		return WF_E_SHORT;
	if (out_size < f->sheet_size)
		return WF_E_SPACE;
	*sheet = out;
	return wf_unpack_as(WF_HUF8, f->d + at + 4, be32(f->d + at), out, out_size);
}
