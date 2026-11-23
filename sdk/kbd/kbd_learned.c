/*
 * kbd_learned.c - the words one user types (kbd.h). Public domain.
 *
 * Saved as text, one word a line: "uses last word". Apps keep one file per
 * user and never learn from password fields (kbd.learn = 0).
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "kbd.h"

#define FILE_MAX (64 * 1024)   /* a full table is about 16 KB */

void kbd_learned_init(kbd_learned *h) {
	memset(h, 0, sizeof(*h));
}

/* Lower-case equality of two UTF-8 words. */
static int same(const char *a, const char *b) {
	size_t na = strlen(a), nb = strlen(b);
	uint32_t ca, cb;
	int ka, kb;

	while (na && nb) {
		ka = kbd_utf8_get(a, na, &ca);
		kb = kbd_utf8_get(b, nb, &cb);
		if (!ka || !kb || kbd_lower(ca) != kbd_lower(cb))
			return 0;
		a += ka, na -= (size_t) ka;
		b += kb, nb -= (size_t) kb;
	}
	return !na && !nb;
}

static int capitals(const char *s) {
	size_t n = strlen(s);
	uint32_t cp;
	int k, count = 0;

	while (n && (k = kbd_utf8_get(s, n, &cp)) > 0) {
		count += kbd_lower(cp) != cp;
		s += k, n -= (size_t) k;
	}
	return count;
}

/* A word: valid UTF-8 within the BMP, word characters only, short enough. */
static int is_word(const char *s) {
	size_t n = strlen(s);
	uint32_t cp;
	int k, letters = 0;

	if (!n || n >= KBD_WORD_BYTES)
		return 0;
	while (n) {
		if (!(k = kbd_utf8_get(s, n, &cp)) || cp > 0xFFFF || !kbd_is_word_char(cp))
			return 0;
		s += k, n -= (size_t) k;
		++letters;
	}
	return letters <= KBD_WORD_MAX;
}

static int find(const kbd_learned *h, const char *word) {
	int i;

	for (i = 0; i < h->count; ++i)
		if (same(h->w[i].word, word))
			return i;
	return -1;
}

/* The entry a new word replaces: the least used, the oldest of those. */
static int weakest(const kbd_learned *h) {
	int i, w = 0;

	for (i = 1; i < h->count; ++i)
		if (h->w[i].uses < h->w[w].uses || (h->w[i].uses == h->w[w].uses && h->w[i].last < h->w[w].last))
			w = i;
	return w;
}

int kbd_learn(kbd_learned *h, const char *word) {
	int i;

	if (!is_word(word))
		return KBD_E_FORMAT;
	if ((i = find(h, word)) >= 0) {
		if (h->w[i].uses < 0xFFFF)
			++h->w[i].uses;
		/* "The" at a sentence's start and "the": keep the plainer spelling. */
		if (capitals(word) < capitals(h->w[i].word))
			strcpy(h->w[i].word, word);
	} else {
		i = h->count < KBD_LEARNED_MAX ? h->count++ : weakest(h);
		strcpy(h->w[i].word, word);
		h->w[i].uses = 1;
	}
	h->w[i].last = ++h->clock;
	return KBD_OK;
}

int kbd_unlearn(kbd_learned *h, const char *word) {
	int i = find(h, word);

	if (i < 0)
		return KBD_E_NOTFOUND;
	h->w[i] = h->w[--h->count];
	return KBD_OK;
}

/* ---- Text form ---- */

/* One line: "uses last word". Returns 1 and fills e if it is well formed. */
static int parse_line(const char *s, size_t n, kbd_learned_word *e) {
	char line[KBD_WORD_BYTES + 32], *p, *end;
	unsigned long uses, last;

	if (n >= sizeof(line))
		return 0;
	memcpy(line, s, n);
	line[n] = 0;
	if (n && line[n - 1] == '\r')
		line[n - 1] = 0;
	uses = strtoul(line, &end, 10);
	if (end == line || *end != ' ' || !uses || uses > 0xFFFF)
		return 0;
	last = strtoul(p = end + 1, &end, 10);
	if (end == p || *end != ' ' || last > 0xFFFFFFFFul || !is_word(end + 1))
		return 0;
	strcpy(e->word, end + 1);
	e->uses = (uint16_t) uses;
	e->last = (uint32_t) last;
	return 1;
}

int kbd_learned_load(kbd_learned *h, const char *text, size_t n) {
	size_t at = 0;

	kbd_learned_init(h);
	while (at < n) {
		const char *nl = memchr(text + at, '\n', n - at);
		size_t len = nl ? (size_t) (nl - (text + at)) : n - at;
		kbd_learned_word e;

		/* Lines that do not parse, and repeats, are left out. */
		if (parse_line(text + at, len, &e) && find(h, e.word) < 0) {
			int i = h->count < KBD_LEARNED_MAX ? h->count++ : weakest(h);

			h->w[i] = e;
			if (e.last > h->clock)
				h->clock = e.last;
		}
		at += len + 1;
	}
	return KBD_OK;
}

long kbd_learned_save(const kbd_learned *h, char *out, size_t size) {
	size_t at = 0;
	int i;

	for (i = 0; i < h->count; ++i) {
		int k = snprintf(out + at, size - at, "%u %lu %s\n", (unsigned) h->w[i].uses,
		                 (unsigned long) h->w[i].last, h->w[i].word);

		if (k < 0 || (size_t) k >= size - at)
			return KBD_E_SPACE;
		at += (size_t) k;
	}
	if (at < size)
		out[at] = 0;
	return (long) at;
}

/* A save cut off between its two steps left only "<path>.part": read that. */
int kbd_learned_load_file(kbd_learned *h, const char *path) {
	FILE *f = fopen(path, "rb");
	char part[256], *buf;
	size_t n;

	kbd_learned_init(h);
	if (!f && snprintf(part, sizeof(part), "%s.part", path) < (int) sizeof(part))
		f = fopen(part, "rb");
	if (!f)
		return KBD_E_IO;
	buf = malloc(FILE_MAX);
	n = buf ? fread(buf, 1, FILE_MAX, f) : 0;
	fclose(f);
	if (!buf)
		return KBD_E_IO;
	kbd_learned_load(h, buf, n);
	free(buf);
	return KBD_OK;
}

/* Written whole to "<path>.part", then put in place, so a power cut leaves
 * the old file or the new one (or, between the two steps, only the .part). */
int kbd_learned_save_file(const kbd_learned *h, const char *path) {
	char part[256];
	char *buf;
	long n;
	FILE *f;
	int ok;

	if (snprintf(part, sizeof(part), "%s.part", path) >= (int) sizeof(part))
		return KBD_E_IO;
	if (!(buf = malloc(FILE_MAX)))
		return KBD_E_IO;
	n = kbd_learned_save(h, buf, FILE_MAX);
	ok = n >= 0 && (f = fopen(part, "wb")) != NULL;
	if (ok) {
		ok = fwrite(buf, 1, (size_t) n, f) == (size_t) n;
		ok = !fclose(f) && ok;
	}
	free(buf);
	if (!ok) {
		remove(part);
		return KBD_E_IO;
	}
	remove(path);                 /* FAT's rename does not replace a file */
	return rename(part, path) ? KBD_E_IO : KBD_OK;
}
