/*
 * kbd_dict.c - the Wii's eZiText dictionaries, read in place (kbd.h).
 * Public domain. The format was learned from quatric's eZiTextTools (MIT).
 *
 * A .zsd starts with a table of 6-byte records, u24 size and u24 offset, from
 * byte 4 up to where record 0's data begins. The records used here:
 *   0   every word, as a DAWG          12  the suffixes, a DAWG
 *   1   each letter's phone key        14  the prefixes, a DAWG
 *   4   the blocked words (size = their count; u8 length + Latin-1 each,
 *       the last one a watermark "zicorp<digits>")
 *   30  the multi-tap cycles of keys 0-9: ten counts, two zero bytes, then
 *       the characters as UTF-16LE, lower case, then the same in upper case
 *       (record 29 holds the same with each digit after the accented letters)
 *
 * A DAWG section: u16 1, u16 R, then R/3 letters as UTF-16BE code points and
 * again as Latin-1 bytes, then the graph. Each cell is one byte, flag class
 * (high nibble) and letter index (low nibble; 0xF: the next byte + 15), then
 * a child pointer and a sibling pointer when those links are explicit. A
 * pointer is a forward distance from the cell: 2 bytes, or 3 when the top bit
 * is set. An implicit child follows the cell's bytes; an implicit sibling
 * follows the cell's whole subtree.
 */

#include <string.h>

#include "kbd_int.h"

enum {
	REC_WORDS = 0, REC_KEYS = 1, REC_BLOCKED = 4, REC_SUFFIXES = 12, REC_PREFIXES = 14,
	REC_TAPS = 30
};

enum { HAS_CHILD = 1, CHILD_PTR = 2, HAS_SIBLING = 4, SIBLING_PTR = 8, TERMINAL = 0x10 };

static const uint8_t cell_flags[16] = {
	0x10, 0x01, 0x03, 0x14, 0x05, 0x07, 0x1C, 0x0D, 0x0F, 0x11, 0x13, 0x15, 0x17, 0x1D, 0x1F, 0x35
};

static uint32_t be16(const uint8_t *p) {
	return (uint32_t) p[0] << 8 | p[1];
}

static uint32_t be24(const uint8_t *p) {
	return (uint32_t) p[0] << 16 | (uint32_t) p[1] << 8 | p[2];
}

static uint32_t be32(const uint8_t *p) {
	return (uint32_t) p[0] << 24 | be24(p + 1);
}

/* ---- The graph ---- */

/* A pointer at p: its width, and the distance it holds. 0 if damaged. */
static int pointer(const kbd_dawg *g, uint32_t p, uint32_t *dist) {
	const uint8_t *d = g->d;

	if (p >= g->end)
		return 0;
	if (!(d[p] & 0x80)) {
		if (g->end - p < 2)
			return 0;
		*dist = be16(d + p);
		return 2;
	}
	if (g->end - p < 3)
		return 0;
	*dist = ((uint32_t) (d[p] & 0x7F) << 16) + ((uint32_t) d[p + 1] << 8) + 0x8000 + d[p + 2];
	return 3;
}

/* The fixed part of a cell: its flags, letter, and where its links are. */
typedef struct {
	uint8_t flags;
	int letter;
	uint32_t child_ptr, sibling_ptr;  /* where those pointers are, if explicit */
	uint32_t next;                    /* the byte after the cell */
} raw_cell;

static int raw(const kbd_dawg *g, uint32_t at, raw_cell *r) {
	const uint8_t *d = g->d;
	uint32_t p = at + 1, dist;
	int w;

	if (at >= g->end)
		return 0;
	r->flags = cell_flags[d[at] >> 4];
	r->letter = d[at] & 0xF;
	if (r->letter == 0xF) {
		if (p >= g->end)
			return 0;
		r->letter = d[p++] + 15;
	}
	r->child_ptr = r->sibling_ptr = 0;
	if (r->flags & HAS_CHILD && r->flags & CHILD_PTR) {
		r->child_ptr = p;
		if (!(w = pointer(g, p, &dist)))
			return 0;
		p += (uint32_t) w;
	}
	if (r->flags & HAS_SIBLING && r->flags & SIBLING_PTR) {
		r->sibling_ptr = p;
		if (!(w = pointer(g, p, &dist)))
			return 0;
		p += (uint32_t) w;
	}
	r->next = p;
	return 1;
}

/* An explicit link: the cell plus the pointer's distance, inside the graph. */
static int follow(const kbd_dawg *g, uint32_t at, uint32_t ptr, uint32_t *to) {
	uint32_t dist;

	if (!pointer(g, ptr, &dist) || !dist || dist >= g->end - at)
		return 0;
	*to = at + dist;
	return 1;
}

/* Scans the subtree in byte order. The cell's own bytes come first; an
 * implicit child list follows them. In that list, a cell with an implicit
 * child opens a deeper list, and a cell with no sibling or an explicit one
 * ends its list (an implicit sibling continues it). The subtree ends where
 * the child list ends. The result may be the graph's end (the last
 * subtree); kbd_dawg_cell refuses a cell there. */
int kbd_dawg_skip(const kbd_dawg *g, uint32_t at, uint32_t *to, uint32_t *steps) {
	uint32_t c;
	long open;                  /* lists begun and not yet ended */
	raw_cell r;

	if (!raw(g, at, &r))
		return 0;
	*steps += r.next - at;
	c = r.next;
	open = r.flags & HAS_CHILD && !(r.flags & CHILD_PTR);
	while (open > 0) {
		if (!raw(g, c, &r))
			return 0;
		*steps += r.next - c;
		c = r.next;
		if (r.flags & HAS_CHILD && !(r.flags & CHILD_PTR))
			++open;
		if (!(r.flags & HAS_SIBLING) || r.flags & SIBLING_PTR)
			--open;
	}
	*to = c;
	return 1;
}

int kbd_dawg_cell(const kbd_dawg *g, uint32_t at, kbd_cell *c) {
	raw_cell r;

	memset(c, 0, sizeof(*c));
	if (!raw(g, at, &r))
		return 0;
	c->letter = r.letter;
	c->terminal = (r.flags & TERMINAL) != 0;
	c->next = r.next;
	if (r.flags & HAS_CHILD) {
		if (r.child_ptr) {
			if (!follow(g, at, r.child_ptr, &c->child))
				return 0;
		} else {
			if (r.next >= g->end)
				return 0;
			c->child = r.next;
			c->child_implicit = 1;
		}
	}
	if (r.flags & HAS_SIBLING) {
		if (r.sibling_ptr) {
			if (!follow(g, at, r.sibling_ptr, &c->sibling))
				return 0;
		} else {
			c->sibling_implicit = 1;
		}
	}
	return 1;
}

/* ---- The .zsd file ---- */

typedef struct {
	const uint8_t *d;
	uint32_t size, records;
} toc;

/* Record i's offset and size, if it is there and fits the file. */
static int record(const toc *t, int i, uint32_t *off, uint32_t *len) {
	const uint8_t *e;

	if ((uint32_t) i >= t->records)
		return 0;
	e = t->d + 4 + 6 * (uint32_t) i;
	*len = be24(e);
	*off = be24(e + 3);
	return *len && *off >= 4 + 6 * t->records && *off <= t->size;
}

static int fits(const toc *t, uint32_t off, uint32_t len) {
	return off <= t->size && len <= t->size - off;
}

static int open_dawg(const toc *t, int rec, kbd_dawg *g) {
	uint32_t s, len, region, i;

	memset(g, 0, sizeof(*g));
	if (!record(t, rec, &s, &len))
		return KBD_E_NOTFOUND;
	if (!fits(t, s, len) || len < 4)
		return KBD_E_SHORT;
	region = be16(t->d + s + 2);
	if (region % 3 || region / 3 > KBD_LETTERS_MAX || region > len - 4 || region + 4 == len)
		return KBD_E_FORMAT;
	g->d = t->d;
	g->letters = (int) (region / 3);
	for (i = 0; i < (uint32_t) g->letters; ++i) {
		g->alpha[i] = (uint16_t) be16(t->d + s + 4 + 2 * i);
		g->key[i] = (uint8_t) kbd_us_key(g->alpha[i]);
	}
	g->graph = s + 4 + region;
	g->end = s + len;
	return KBD_OK;
}

/* Record 1 gives each letter of the main alphabet its key as 0xEFF0 + 1..10,
 * where 10 is the 0 key. Other letters keep their US key. */
static void read_keys(const toc *t, kbd_dawg *g) {
	uint32_t off, len, i;

	if (!record(t, REC_KEYS, &off, &len) || !fits(t, off, len) || len < 2 ||
			be16(t->d + off) != (uint32_t) g->letters || 2 + 2 * (uint32_t) g->letters > len)
		return;
	for (i = 0; i < (uint32_t) g->letters; ++i) {
		uint32_t v = be16(t->d + off + 2 + 2 * i);

		if (v >= 0xEFF1 && v <= 0xEFFA)
			g->key[i] = (uint8_t) ((v - 0xEFF0) % 10);
	}
}

/* Letters of a suffix or prefix DAWG get the main alphabet's keys. */
static void share_keys(const kbd_dawg *from, kbd_dawg *g) {
	int i, j;

	for (i = 0; i < g->letters; ++i)
		for (j = 0; j < from->letters; ++j)
			if (from->alpha[j] == g->alpha[i])
				g->key[i] = from->key[j];
}

static int is_watermark(const uint8_t *e) {
	return e[0] > 6 && !memcmp(e + 1, "zicorp", 6);
}

static int read_blocked(const toc *t, kbd_dict *z) {
	uint32_t off, count, i, p;
	const uint8_t *last = NULL;

	if (!record(t, REC_BLOCKED, &off, &count))
		return KBD_OK;
	for (i = 0, p = off; i < count; ++i) {
		if (p >= t->size || t->d[p] > t->size - p - 1)
			return KBD_E_SHORT;
		last = t->d + p;
		p += 1u + t->d[p];
	}
	z->blocked = t->d + off;
	z->blocked_size = p - off;
	z->blocked_count = count - (last && is_watermark(last));
	return KBD_OK;
}

static void read_taps(const toc *t, kbd_dict *z) {
	uint32_t off, len, total = 0;
	int k;

	if (!record(t, REC_TAPS, &off, &len) || !fits(t, off, len) || len < 12)
		return;
	for (k = 0; k < 10; ++k)
		total += t->d[off + k];
	if (12 + 4 * total <= len) {
		z->taps = t->d + off;
		z->taps_size = len;
	}
}

int kbd_dict_open(kbd_dict *z, const void *data, size_t size) {
	toc t;
	uint32_t first;
	int r;

	memset(z, 0, sizeof(*z));
	if (size < 10 || size > 0xFFFFFF)
		return KBD_E_FORMAT;
	t.d = data;
	t.size = (uint32_t) size;
	first = be24(t.d + 7);              /* record 0's offset ends the table */
	if (first < 10 || first > t.size)
		return KBD_E_FORMAT;
	t.records = (first - 4) / 6;
	if ((r = open_dawg(&t, REC_WORDS, &z->words)) != KBD_OK)
		return r == KBD_E_NOTFOUND ? KBD_E_FORMAT : r;
	read_keys(&t, &z->words);
	if (open_dawg(&t, REC_SUFFIXES, &z->suffixes) == KBD_OK)
		share_keys(&z->words, &z->suffixes);
	if (open_dawg(&t, REC_PREFIXES, &z->prefixes) == KBD_OK)
		share_keys(&z->words, &z->prefixes);
	read_taps(&t, z);
	return read_blocked(&t, z);
}

int kbd_dict_blocked(const kbd_dict *z, uint32_t i, uint16_t *out, int max) {
	const uint8_t *e = z->blocked;
	int n, k;

	if (i >= z->blocked_count)
		return KBD_E_NOTFOUND;
	while (i--)
		e += 1 + e[0];
	n = e[0];
	if (n > max)
		return KBD_E_SPACE;
	for (k = 0; k < n; ++k)
		out[k] = e[1 + k];             /* Latin-1 is the first 256 code points */
	return n;
}

int kbd_dict_taps(const kbd_dict *z, int key, int upper, uint16_t *out, int max) {
	uint32_t at = 12, total = 0;
	int k, n;

	if (!z->taps || key < 0 || key > 9)
		return KBD_E_NOTFOUND;
	for (k = 0; k < 10; ++k) {
		if (k < key)
			at += 2u * z->taps[k];
		total += z->taps[k];
	}
	if (upper)
		at += 2 * total;
	n = z->taps[key];
	if (n > max)
		return KBD_E_SPACE;
	for (k = 0; k < n; ++k)
		out[k] = (uint16_t) (z->taps[at + 2 * k] | z->taps[at + 2 * k + 1] << 8);
	return n;
}

/* ---- The .znd file ---- */

int kbd_words_open(kbd_words *w, const void *data, size_t size) {
	const uint8_t *d = data;
	uint32_t count;

	memset(w, 0, sizeof(*w));
	if (size < 4 || size > 0xFFFFFFFFu)
		return KBD_E_FORMAT;
	count = be32(d);
	if (count > (size - 4) / 4)
		return KBD_E_SHORT;
	w->d = d;
	w->size = (uint32_t) size;
	w->count = count;
	return KBD_OK;
}

int kbd_words_get(const kbd_words *w, uint32_t i, uint16_t *out, int max) {
	uint32_t at;
	int n = 0;

	if (i >= w->count)
		return KBD_E_NOTFOUND;
	at = be32(w->d + 4 + 4 * i);
	if (at < 4 + 4 * w->count)
		return KBD_E_FORMAT;
	for (;; at += 2) {
		uint32_t c;

		if (at > w->size - 2)
			return KBD_E_SHORT;
		if (!(c = be16(w->d + at)))
			return n;
		if (n == max)
			return KBD_E_SPACE;
		out[n++] = (uint16_t) c;
	}
}
