/*
 * wf_unpack.c - Nintendo's compressions (wiifmt.h). Public domain.
 *
 * LZ77 0x10 and 0x11 and Huffman 0x28 are the GBA/DS BIOS formats as GBATEK
 * documents them; Yaz0 as the Zelda and Mario Kart communities do; ASH0 is
 * the Wii Menu's (two bit streams, each led by a pre-order Huffman tree: 9-bit
 * symbols, 11-bit distances), as in Garhoogin's ash tools (MIT) and our own
 * reader for the Menu's files. Written from those descriptions, not copied.
 */

#include <stdlib.h>
#include <string.h>

#include "wiifmt.h"

static uint32_t le24(const uint8_t *p) {
	return (uint32_t) p[0] | (uint32_t) p[1] << 8 | (uint32_t) p[2] << 16;
}

static uint32_t le32(const uint8_t *p) {
	return le24(p) | (uint32_t) p[3] << 24;
}

static uint32_t be32(const uint8_t *p) {
	return (uint32_t) p[0] << 24 | (uint32_t) p[1] << 16 | (uint32_t) p[2] << 8 | p[3];
}

/* The LZ/Huffman header: type byte, then a 24-bit size, or 0 and a 32-bit
 * size. *at is where the data starts. */
static uint32_t gba_size(const uint8_t *d, size_t n, size_t *at) {
	uint32_t size;

	if (n < 4)
		return 0;
	size = le24(d + 1);
	*at = 4;
	if (!size && n >= 8) {
		size = le32(d + 4);
		*at = 8;
	}
	return size;
}

wf_packing wf_packed(const void *dv, size_t n, uint32_t *size) {
	const uint8_t *d = dv;
	size_t at;
	uint32_t s;

	*size = 0;
	if (n >= 16 && !memcmp(d, "Yaz0", 4)) {
		*size = be32(d + 4);
		return WF_YAZ0;
	}
	if (n >= 12 && !memcmp(d, "ASH0", 4)) {
		*size = be32(d + 4) & 0x00FFFFFF;
		return WF_ASH0;
	}
	if (n >= 8 && !memcmp(d, "LZ77", 4) && (d[4] == 0x10 || d[4] == 0x11)) {
		*size = gba_size(d + 4, n - 4, &at);
		return d[4] == 0x10 ? WF_LZ10 : WF_LZ11;
	}
	if (n < 8)
		return WF_RAW;
	/* No magic: the type byte, and an unpacked size that the data could
	 * make (LZ77 at most 8 times, as a sanity bound well above real files;
	 * U8, TPL and the like start 0x55 or 0x00, never these). */
	s = gba_size(d, n, &at);
	if (!s || s / 64 > n)
		return WF_RAW;
	if (d[0] == 0x10 || d[0] == 0x11) {
		*size = s;
		return d[0] == 0x10 ? WF_LZ10 : WF_LZ11;
	}
	if (d[0] == 0x28 && n > at + 1 && at + (d[at] + 1u) * 2 <= n) {
		*size = s;
		return WF_HUF8;
	}
	return WF_RAW;
}

/* ---- LZ77 0x10 / 0x11 ---- */

static long lz(const uint8_t *d, size_t n, uint8_t *out, size_t out_size) {
	size_t p, o = 0;
	uint32_t size = gba_size(d, n, &p);
	int ext = d[0] == 0x11;

	if (d[0] != 0x10 && d[0] != 0x11)
		return WF_E_FORMAT;
	if (size > out_size)
		return WF_E_SPACE;
	while (o < size) {
		uint8_t flags;
		int k;

		if (p >= n)
			return WF_E_SHORT;
		flags = d[p++];
		for (k = 0; k < 8 && o < size; ++k, flags <<= 1) {
			uint32_t len, back;

			if (!(flags & 0x80)) {
				if (p >= n)
					return WF_E_SHORT;
				out[o++] = d[p++];
				continue;
			}
			if (p + 2 > n)
				return WF_E_SHORT;
			if (!ext) {
				len = (d[p] >> 4) + 3u;
				back = ((d[p] & 0xFu) << 8 | d[p + 1]) + 1u;
				p += 2;
			} else if (d[p] >> 4 == 0) {
				if (p + 3 > n)
					return WF_E_SHORT;
				len = ((d[p] & 0xFu) << 4 | d[p + 1] >> 4) + 0x11u;
				back = ((d[p + 1] & 0xFu) << 8 | d[p + 2]) + 1u;
				p += 3;
			} else if (d[p] >> 4 == 1) {
				if (p + 4 > n)
					return WF_E_SHORT;
				len = ((d[p] & 0xFu) << 12 | (uint32_t) d[p + 1] << 4 | d[p + 2] >> 4) + 0x111u;
				back = ((d[p + 2] & 0xFu) << 8 | d[p + 3]) + 1u;
				p += 4;
			} else {
				len = (d[p] >> 4) + 1u;
				back = ((d[p] & 0xFu) << 8 | d[p + 1]) + 1u;
				p += 2;
			}
			if (back > o)
				return WF_E_FORMAT;
			while (len-- && o < size) {
				out[o] = out[o - back];
				++o;
			}
		}
	}
	return (long) size;
}

/* ---- Yaz0 ---- */

static long yaz0(const uint8_t *d, size_t n, uint8_t *out, size_t out_size) {
	uint32_t size = be32(d + 4);
	size_t p = 16, o = 0;

	if (size > out_size)
		return WF_E_SPACE;
	while (o < size) {
		uint8_t code;
		int k;

		if (p >= n)
			return WF_E_SHORT;
		code = d[p++];
		for (k = 0; k < 8 && o < size; ++k, code <<= 1) {
			uint32_t len, back;

			if (code & 0x80) {
				if (p >= n)
					return WF_E_SHORT;
				out[o++] = d[p++];
				continue;
			}
			if (p + 2 > n)
				return WF_E_SHORT;
			back = ((d[p] & 0xFu) << 8 | d[p + 1]) + 1u;
			len = d[p] >> 4;
			p += 2;
			if (!len) {
				if (p >= n)
					return WF_E_SHORT;
				len = d[p++] + 0x12u;
			} else {
				len += 2;
			}
			if (back > o)
				return WF_E_FORMAT;
			while (len-- && o < size) {
				out[o] = out[o - back];
				++o;
			}
		}
	}
	return (long) size;
}

/* ---- Huffman 0x28 / 0x24 ---- */

static long huff(const uint8_t *d, size_t n, uint8_t *out, size_t out_size) {
	size_t p, o = 0, tree;
	uint32_t size = gba_size(d, n, &p), node = 1;
	int nibbles = (d[0] & 0xF) == 4, half = 0;
	uint8_t nib = 0;
	size_t tree_len;

	if ((d[0] & 0xF0) != 0x20 || ((d[0] & 0xF) != 8 && !nibbles))
		return WF_E_FORMAT;
	if (size > out_size)
		return WF_E_SPACE;
	if (p >= n)
		return WF_E_SHORT;
	tree = p;
	tree_len = (d[p] + 1u) * 2;
	if (tree + tree_len > n)
		return WF_E_SHORT;
	p = tree + tree_len;
	while (o < size) {
		uint32_t word;
		int b;

		if (p + 4 > n)
			return WF_E_SHORT;
		word = le32(d + p);
		p += 4;
		for (b = 31; b >= 0 && o < size; --b) {
			uint32_t bit = word >> b & 1, info, child;

			if (node >= tree_len)
				return WF_E_FORMAT;
			info = d[tree + node];
			child = (node & ~1u) + ((info & 0x3Fu) + 1) * 2 + bit;
			if (child >= tree_len)
				return WF_E_FORMAT;
			if (!(info & (0x80u >> bit))) {
				node = child;
				continue;
			}
			node = 1;
			if (!nibbles) {
				out[o++] = d[tree + child];
			} else {
				nib |= (uint8_t) ((d[tree + child] & 0xF) << (4 * half));
				half ^= 1;
				if (!half) {
					out[o++] = nib;
					nib = 0;
				}
			}
		}
	}
	return (long) size;
}

/* ---- ASH0 ---- */

typedef struct {
	const uint8_t *d;
	size_t n, p;
	uint32_t word;
	int left;
	int over;     /* read past the end (zeros given, as the Menu's reader does) */
} bits;

static int bit(bits *b) {
	if (!b->left) {
		int i;

		b->word = 0;
		for (i = 0; i < 4; ++i)
			b->word = b->word << 8 | (b->p + i < b->n ? b->d[b->p + i] : 0);
		if (b->p + 4 > b->n + 4)
			b->over = 1;
		b->p += 4;
		b->left = 32;
	}
	return (int) (b->word >> --b->left & 1);
}

static uint32_t take(bits *b, int k) {
	uint32_t v = 0;

	while (k--)
		v = v << 1 | (uint32_t) bit(b);
	return v;
}

/* A pre-order tree (1 = branch: left, then right; 0 = a leaf of width bits).
 * Leaves keep their value (< 1 << width); branches are numbered from there.
 * Returns the root, or -1 if the tree is too big. */
static int tree(bits *b, int width, uint16_t *lr, uint16_t *stack) {
	uint32_t leaves = 1u << width, next = leaves, limit = 2u * leaves;
	int sp = 0, root = -1;

	stack[sp++] = 0xFFFF;              /* the root's slot */
	while (sp) {
		uint16_t slot = stack[--sp];
		uint32_t v;

		if (bit(b)) {
			if (next >= limit || sp + 2 > (int) limit)
				return -1;
			v = next++;
			stack[sp++] = (uint16_t) ((v - leaves) * 2 + 1);   /* right, after left */
			stack[sp++] = (uint16_t) ((v - leaves) * 2);
		} else {
			v = take(b, width);
		}
		if (slot == 0xFFFF)
			root = (int) v;
		else
			lr[slot] = (uint16_t) v;
		if (b->over)
			return -1;
	}
	return root;
}

static uint32_t walk(bits *b, int root, uint32_t leaves, const uint16_t *lr) {
	uint32_t v = (uint32_t) root;

	while (v >= leaves)
		v = lr[(v - leaves) * 2 + (uint32_t) bit(b)];
	return v;
}

static long ash0(const uint8_t *d, size_t n, uint8_t *out, size_t out_size) {
	enum { SYM = 9, DIST = 11 };
	uint32_t size = be32(d + 4) & 0x00FFFFFF, dist_at = be32(d + 8), o = 0;
	bits a = {d, n, 12, 0, 0, 0}, b = {d, n, dist_at, 0, 0, 0};
	uint16_t *mem, *sym_lr, *dist_lr, *stack;
	int sym_root, dist_root;
	long r = (long) size;

	if (size > out_size)
		return WF_E_SPACE;
	if (dist_at < 12 || dist_at >= n)
		return WF_E_FORMAT;
	/* Two trees' branches (2 per branch, up to 1 << bits branches) and a stack. */
	mem = malloc(sizeof(uint16_t) * (2u * (1u << SYM) + 2u * (1u << DIST) + 2u * (1u << DIST)));
	if (!mem)
		return WF_E_MEMORY;
	sym_lr = mem;
	dist_lr = sym_lr + 2 * (1 << SYM);
	stack = dist_lr + 2 * (1 << DIST);
	sym_root = tree(&a, SYM, sym_lr, stack);
	dist_root = tree(&b, DIST, dist_lr, stack);
	if (sym_root < 0 || dist_root < 0) {
		free(mem);
		return WF_E_FORMAT;
	}
	while (o < size) {
		uint32_t s = walk(&a, sym_root, 1u << SYM, sym_lr), len, back;

		if (a.over) {
			r = WF_E_SHORT;
			break;
		}
		if (s < 0x100) {
			out[o++] = (uint8_t) s;
			continue;
		}
		len = s - 0x100 + 3;
		back = walk(&b, dist_root, 1u << DIST, dist_lr) + 1;
		if (b.over) {
			r = WF_E_SHORT;
			break;
		}
		if (back > o) {
			r = WF_E_FORMAT;
			break;
		}
		while (len-- && o < size) {
			out[o] = out[o - back];
			++o;
		}
	}
	free(mem);
	return r;
}

long wf_unpack_as(wf_packing how, const void *dv, size_t n, void *out, size_t out_size) {
	const uint8_t *d = dv;

	switch (how) {
	case WF_LZ10:
	case WF_LZ11:
		if (n >= 8 && !memcmp(d, "LZ77", 4)) {
			d += 4;
			n -= 4;
		}
		return n < 4 ? WF_E_SHORT : lz(d, n, out, out_size);
	case WF_YAZ0:
		return n < 16 || memcmp(d, "Yaz0", 4) ? WF_E_FORMAT : yaz0(d, n, out, out_size);
	case WF_HUF8:
		return n < 5 ? WF_E_SHORT : huff(d, n, out, out_size);
	case WF_ASH0:
		return n < 12 || memcmp(d, "ASH0", 4) ? WF_E_FORMAT : ash0(d, n, out, out_size);
	default:
		if (n > out_size)
			return WF_E_SPACE;
		memcpy(out, d, n);
		return (long) n;
	}
}

long wf_unpack(const void *d, size_t n, void *out, size_t out_size) {
	uint32_t size;

	return wf_unpack_as(wf_packed(d, n, &size), d, n, out, out_size);
}
