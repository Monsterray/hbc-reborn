/*
 * kbd_text.c - a UTF-8 text buffer with a cursor (kbd.h). Public domain.
 *
 * The buffer always holds valid UTF-8 and a NUL, and the cursor always sits
 * on a character boundary: every change goes through these functions.
 */

#include <stdlib.h>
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
	const char *s = initial ? initial : "";
	size_t n = strlen(s);
	int k = 0, e = KBD_OK, r = KBD_OK;
	uint32_t cp;

	t->buf = buf;
	t->cap = cap;
	t->len = t->cursor = 0;
	if (!buf || !cap)
		return KBD_E_SPACE;
	buf[0] = 0;
	// As typed, one character at a time: the limits' one rule.
	while (n && (k = kbd_utf8_get(s, n, &cp)) > 0) {
		char c[5];

		memcpy(c, s, (size_t) k);
		c[k] = 0;
		if ((e = kbd_text_replace(t, t->len, c)) == KBD_E_SPACE)
			break;
		if (e != KBD_OK)
			r = e;   // a digits field's refusal: left out
		s += k;
		n -= (size_t) k;
	}
	t->limit_hits = 0;
	return e == KBD_E_SPACE ? KBD_E_SPACE : n ? KBD_E_FORMAT : r;
}

size_t kbd_text_chars(const kbd_text *t) {
	return count_chars(t->buf, t->len);
}

/* How many bytes of s[0..n) fit in what is left of the limits (*bytes, and
 * *chars when limited): whole characters only, stopping at the first that
 * does not fit. Takes what it keeps off the budgets; *full once one did not. */
static size_t fit(const char *s, size_t n, size_t *bytes, size_t *chars, int limited, int *full) {
	size_t at = 0;
	uint32_t cp;
	int k;

	while (!*full && at < n && (k = kbd_utf8_get(s + at, n - at, &cp)) > 0) {
		if ((size_t) k > *bytes || (limited && !*chars)) {
			*full = 1;
			break;
		}
		*bytes -= (size_t) k;
		*chars -= limited;
		at += (size_t) k;
	}
	return at;
}

/* The limit: the result held to cap - 1 bytes and max_chars characters. Every
 * change of the text comes through here, so this is the one place the rule
 * past the limit lives (kbd_text.refuse_past_limit). */
int kbd_text_replace(kbd_text *t, size_t from, const char *s) {
	size_t n = strlen(s), gone, bytes, chars, head, mid, tail, was_len = 0, was_cursor = 0;
	char *was = NULL;
	unsigned before = 0;
	int full = 0;

	if (from > t->cursor || valid_prefix(s, n) != n ||
			(t->digits && strspn(s, t->dot ? "0123456789." : "0123456789") != n))
		return KBD_E_FORMAT;
	gone = t->cursor - from;
	// What the text would be: head [0, from), then s, then the tail [cursor, len). The Wii Menu puts all of
	// it in and then cuts the text to its limit (inputform::Base's setLength, 4.3U 0x81426d9c and 0x81426e44):
	// whatever goes past the limit falls off the end, at a character. Typed mid-text the new character stays
	// and the last one goes; at the end the new one is the one cut, as if refused.
	bytes = t->cap - 1;
	chars = t->max_chars;
	head = fit(t->buf, from, &bytes, &chars, t->max_chars != 0, &full);
	mid = fit(s, n, &bytes, &chars, t->max_chars != 0, &full);
	tail = fit(t->buf + t->cursor, t->len - t->cursor, &bytes, &chars, t->max_chars != 0, &full);
	if (full && t->refuse_past_limit) {
		// kbdui's other rule, the option: a change that does not fit is refused whole. A text already past
		// max_chars (set so, as a prefilled field's) takes a change that leaves it no longer, uncut: a Backspace
		// deletes it back under the limit. The bytes cannot be past it already (the buffer holds no more).
		size_t had = count_chars(t->buf, t->len);
		size_t will = had - count_chars(t->buf + from, gone) + count_chars(s, n);

		if (from + n + (t->len - t->cursor) > t->cap - 1 || will > had) {
			++t->limit_hits;
			return KBD_E_SPACE;
		}
		head = from;
		mid = n;
		tail = t->len - t->cursor;
		full = 0;
	}
	if (full) {
		++t->limit_hits;
		// Nothing would change (a character typed at the end of a full text): refused, as before.
		if (head == from && !mid && !gone && tail == t->len - t->cursor)
			return KBD_E_SPACE;
	}
	// The caller's limit (over) is measured on the text itself, so the change is made and undone from a copy
	// (no memory for the copy: refused, as past the limit).
	if (t->over && t->refuse_past_limit) {
		if (!(was = malloc(t->len + 1)))
			return KBD_E_SPACE;
		memcpy(was, t->buf, t->len + 1);
		was_len = t->len;
		was_cursor = t->cursor;
		before = t->over(t->over_ctx, t);
	}
	// The tail moves first: s may be longer than what it replaces and overwrite the tail's start. A head cut
	// short (a text already past its limit) leaves nothing of s or the tail (fit stops at the first that does
	// not fit): the text is its own start, cut in place.
	if (head == from) {
		memmove(t->buf + from + mid, t->buf + t->cursor, tail);
		memcpy(t->buf + from, s, mid);
	}
	t->len = head + mid + tail;
	t->buf[t->len] = 0;
	t->cursor = head + mid;   // after what went in of s: the end when s was cut too
	if (was) {
		int refused = t->over(t->over_ctx, t) > before;

		if (refused) {
			memcpy(t->buf, was, was_len + 1);
			t->len = was_len;
			t->cursor = was_cursor;
			++t->limit_hits;
		}
		free(was);
		if (refused)
			return KBD_E_SPACE;
	}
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

/* Byte `at`, at most the length, back to a character's start. */
static size_t char_start(const kbd_text *t, size_t at) {
	return at >= t->len ? t->len : back(t, at + 1);
}

void kbd_text_set_cursor(kbd_text *t, size_t at) {
	t->cursor = char_start(t, at);
}

int kbd_text_truncate(kbd_text *t, size_t len) {
	if ((len = char_start(t, len)) == t->len)
		return KBD_E_NOTFOUND;
	t->len = len;
	t->buf[len] = 0;
	if (t->cursor > len)
		t->cursor = len;
	return KBD_OK;
}

int kbd_text_backspace(kbd_text *t) {
	return t->cursor ? kbd_text_replace(t, back(t, t->cursor), "") : KBD_E_NOTFOUND;
}

int kbd_text_delete(kbd_text *t) {
	size_t at = t->cursor;
	int r;

	if (at == t->len)
		return KBD_E_NOTFOUND;
	t->cursor = forward(t, at);
	if ((r = kbd_text_backspace(t)) != KBD_OK)
		t->cursor = at;   // refused (the over hook): the cursor stays too
	return r;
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
