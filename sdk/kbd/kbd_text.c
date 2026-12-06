/*
 * kbd_text.c - a UTF-8 text buffer with a cursor (kbd.h). Public domain.
 *
 * The buffer always holds valid UTF-8 and a NUL, and the cursor always sits
 * on a character boundary: every change goes through these functions.
 */

#include <string.h>

#include "kbd.h"

/* The length of the valid UTF-8 at the start of s[0..n). */
static size_t valid_prefix(const char *s, size_t n) {
	size_t at = 0;
	uint32_t cp;
	int k;

	while (at < n && (k = kbd_utf8_get(s + at, n - at, &cp)) > 0)
		at += (size_t) k;
	return at;
}

static size_t count_chars(const char *s, size_t n) {
	size_t at = 0, chars = 0;
	uint32_t cp;
	int k;

	while (at < n && (k = kbd_utf8_get(s + at, n - at, &cp)) > 0) {
		at += (size_t) k;
		++chars;
	}
	return chars;
}

int kbd_text_init(kbd_text *t, char *buf, size_t cap, const char *initial) {
	size_t n = initial ? strlen(initial) : 0;

	memset(t, 0, sizeof(*t));
	if (!buf || !cap)
		return KBD_E_SPACE;
	t->buf = buf;
	t->cap = cap;
	if (n > cap - 1)
		n = cap - 1;
	n = valid_prefix(initial ? initial : "", n);   /* never a cut character */
	memmove(buf, initial ? initial : "", n);
	buf[n] = 0;
	t->len = t->cursor = n;
	return n == (initial ? strlen(initial) : 0) ? KBD_OK : KBD_E_SPACE;
}

size_t kbd_text_chars(const kbd_text *t) {
	return count_chars(t->buf, t->len);
}

int kbd_text_replace(kbd_text *t, size_t from, const char *s) {
	size_t n = strlen(s), gone, chars;

	if (from > t->cursor || valid_prefix(s, n) != n ||
			(t->digits && strspn(s, t->dot ? "0123456789." : "0123456789") != n))
		return KBD_E_FORMAT;
	gone = t->cursor - from;
	if (t->len - gone + n > t->cap - 1)
		return KBD_E_SPACE;
	if (t->max_chars) {
		chars = kbd_text_chars(t) - count_chars(t->buf + from, gone) + count_chars(s, n);
		if (chars > t->max_chars)
			return KBD_E_SPACE;
	}
	memmove(t->buf + from + n, t->buf + t->cursor, t->len - t->cursor + 1);
	memcpy(t->buf + from, s, n);
	t->len = t->len - gone + n;
	t->cursor = from + n;
	return KBD_OK;
}

int kbd_text_insert(kbd_text *t, uint32_t cp) {
	char s[5];
	int k = kbd_utf8_put(cp, s);

	if (!k)
		return KBD_E_FORMAT;
	s[k] = 0;
	return kbd_text_replace(t, t->cursor, s);
}

/* The start of the character before byte `at`. */
static size_t back(const kbd_text *t, size_t at) {
	if (!at)
		return 0;
	do
		--at;
	while (at && ((uint8_t) t->buf[at] & 0xC0) == 0x80);
	return at;
}

/* The end of the character at byte `at`. */
static size_t forward(const kbd_text *t, size_t at) {
	uint32_t cp;
	int k = kbd_utf8_get(t->buf + at, t->len - at, &cp);

	return at + (size_t) (k > 0 ? k : at < t->len);
}

int kbd_text_backspace(kbd_text *t) {
	return t->cursor ? kbd_text_replace(t, back(t, t->cursor), "") : KBD_E_NOTFOUND;
}

int kbd_text_delete(kbd_text *t) {
	if (t->cursor == t->len)
		return KBD_E_NOTFOUND;
	t->cursor = forward(t, t->cursor);
	return kbd_text_backspace(t);
}

void kbd_text_left(kbd_text *t) {
	t->cursor = back(t, t->cursor);
}

void kbd_text_right(kbd_text *t) {
	if (t->cursor < t->len)
		t->cursor = forward(t, t->cursor);
}

void kbd_text_home(kbd_text *t) {
	t->cursor = 0;
}

void kbd_text_end(kbd_text *t) {
	t->cursor = t->len;
}

/* The start of the line that holds byte `at` (a '\n' byte is never part of a
 * longer character, so lines are found by bytes). */
static size_t line_start(const kbd_text *t, size_t at) {
	while (at && t->buf[at - 1] != '\n')
		--at;
	return at;
}

/* The end of that line: its '\n', or the end of the text. */
static size_t line_end(const kbd_text *t, size_t at) {
	while (at < t->len && t->buf[at] != '\n')
		++at;
	return at;
}

/* `col` characters into the line that starts at `from`, or its end. */
static size_t line_column(const kbd_text *t, size_t from, size_t col) {
	size_t end = line_end(t, from);

	while (col-- && from < end)
		from = forward(t, from);
	return from;
}

void kbd_text_up(kbd_text *t) {
	size_t start = line_start(t, t->cursor);

	if (start)
		t->cursor = line_column(t, line_start(t, start - 1), count_chars(t->buf + start, t->cursor - start));
}

void kbd_text_down(kbd_text *t) {
	size_t start = line_start(t, t->cursor), end = line_end(t, t->cursor);

	if (end < t->len)
		t->cursor = line_column(t, end + 1, count_chars(t->buf + start, t->cursor - start));
}

size_t kbd_text_word_start(const kbd_text *t) {
	size_t at = t->cursor;

	while (at) {
		size_t prev = back(t, at);
		uint32_t cp;

		if (kbd_utf8_get(t->buf + prev, at - prev, &cp) <= 0 || !kbd_is_word_char(cp))
			break;
		at = prev;
	}
	return at;
}
