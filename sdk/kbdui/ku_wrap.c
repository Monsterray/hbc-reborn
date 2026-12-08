/*
 * ku_wrap.c - the text box's rows: where the Wii Menu's input form breaks
 * its text (word wrap, and a character at the box's edge), as byte offsets
 * of the text, for drawing, the caret, and moving by rows. Pure C, tested on
 * a PC (tests/host/test_kbdui.py). Public domain.
 *
 * The Menu lays its text out as it draws it (4.3U, textinput::textdrawer::
 * Base::draw 0x81435408 calls the input form's doBeforeDrawProcess
 * 0x8141FAB0 before each character): doWordWrap (0x8141F690) at the start of
 * each word, then isOverLine (0x8141F9E4) for the character itself; either
 * one feeds the line (doLineFeed 0x8141FC7C: the pen back to the row's start,
 * one line down). The research note word_wrap_2026-12-07.md has the
 * disassembly read line by line. The widths are the pane's own units, as
 * the Menu's are with the text pane's scale (1 for T_2l_TextBox).
 */

#include <string.h>

#include "ku_int.h"

/* The text, read one code point at a time. */
typedef struct {
	const char *s;
	size_t len;
	uint32_t mask;
	ku_advance_fn adv;
	void *ctx;
	float width;
} wrap_in;

/* The code point at byte i and its length in bytes (a bad byte is one U+FFFD). */
static int get(const wrap_in *w, size_t i, uint32_t *c) {
	int k = kbd_utf8_get(w->s + i, w->len - i, c);

	if (k <= 0) {
		*c = 0xFFFD;
		k = 1;
	}
	if (w->mask)
		*c = w->mask;
	return k;
}

/* calcRect's width: the character's advance (with the pane's spacing). */
static float measure(const wrap_in *w, uint32_t c) {
	return w->adv ? w->adv(w->ctx, c) : 0;
}

/* findURL's boundary: an 'h' starts a URL only at the word's start or after
 * a character that is no ASCII letter or digit. */
static int alnum(uint32_t c) {
	return (c >= '0' && c <= '9') || (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z');
}

/* "http://" or "https://", in any case, at byte i of the text. */
static int url_at(const wrap_in *w, size_t i) {
	static const char *const schemes[] = { "http://", "https://" };   // pppURLCheck 0x816152A8
	size_t k, j;

	for (k = 0; k < 2; ++k) {
		size_t n = strlen(schemes[k]);

		for (j = 0; j < n && i + j < w->len; ++j) {
			char c = w->s[i + j];

			if ((c >= 'A' && c <= 'Z' ? c + 32 : c) != schemes[k][j])
				break;
		}
		if (j == n)
			return 1;
	}
	return 0;
}

/* findURL (0x8141F4D4) on the word at bytes [from, to). */
static int is_url(const wrap_in *w, size_t from, size_t to) {
	int boundary = 1;
	size_t i = from;

	while (i < to) {
		uint32_t c;
		int k = get(w, i, &c);

		if ((c == 'h' || c == 'H') && boundary && !w->mask && url_at(w, i))
			return 1;
		boundary = !alnum(c);
		i += (size_t) k;
	}
	return 0;
}

/* doWordWrap's state through one layout: preDraw (0x8141F4C4) sets both. */
typedef struct {
	size_t next;     /* muWordWrapCounter: the byte the next word starts at */
	int hyphen;      /* mbHyphen: the word scanned had a hyphen after its first character */
	int after_hyphen;   /* the word starts after a hyphen (its counter came from one) */
} wrap_state;

/* doWordWrap at byte i, the start of a word, the pen at x: 1 when a line feed
 * goes before it. */
static int word_wraps(const wrap_in *w, wrap_state *st, size_t i, float x) {
	float ww = 0;
	size_t j = i, hyph = 0;
	int over = 0, after = st->after_hyphen;

	st->after_hyphen = 0;
	do {
		uint32_t c;
		int k = get(w, j, &c);

		if (c == ' ' || c == '\n')
			break;
		ww += measure(w, c);
		// The word crosses the edge from where it starts; not checked at a row's start.
		if (x != KU_ROW_X0 && x + ww >= w->width)
			over = 1;
		if (j != i && c == '-') {
			hyph = j;
			st->hyphen = 1;
		}
		j += (size_t) k;
	} while (j < w->len);
	if (j == i)
		st->hyphen = 0;
	// A word as wide as the box or wider moves only when it has a hyphen or follows one.
	if (ww >= w->width)
		over = st->hyphen || after;
	if (!over) {
		st->hyphen = 0;
		st->next = j + 1;
		return 0;
	}
	if (is_url(w, i, j)) {
		st->next = j + 1;
		return 0;
	}
	if (!hyph) {
		st->hyphen = 0;
		st->next = j + 1;
		return 1;
	}
	// It stays; its part after the hyphen is the next word.
	st->next = hyph + 1;
	st->after_hyphen = 1;
	return 0;
}

static void push(ku_row *rows, int max, int *n, size_t start, size_t end, int brk, int word) {
	if (*n < max) {
		rows[*n].start = (uint16_t) start;
		rows[*n].end = (uint16_t) end;
		rows[*n].brk = (uint8_t) brk;
		rows[*n].word = (uint8_t) word;
	}
	++*n;
}

int ku_wrap_rows(const char *s, size_t len, uint32_t mask, float width, int wrap, ku_advance_fn adv, void *ctx,
                 ku_row *rows, int max) {
	wrap_in w = { s, len, mask, adv, ctx, width };
	wrap_state st = { 0, 0, 0 };
	size_t i = 0, row = 0;
	float x = KU_ROW_X0;
	int n = 0;

	++ku_count.wrap;
	if (len > KU_TEXT_BYTES)
		len = w.len = KU_TEXT_BYTES;
	while (i < len) {
		uint32_t c;
		int k = get(&w, i, &c);
		float a = measure(&w, c);

		if (adv && wrap && i >= st.next && word_wraps(&w, &st, i, x)) {
			push(rows, max, &n, row, i, KU_ROW_WRAP, 1);
			row = i;
			x = KU_ROW_X0;
		}
		if (adv && x + a >= width) {
			// isOverLine, at a row's start too: a character wider than the box gets a row of its own.
			push(rows, max, &n, row, i, KU_ROW_WRAP, 0);
			row = i;
			x = KU_ROW_X0;
		}
		if (c == '\n') {   // the Menu draws its return mark (U+E056), then feeds the line
			push(rows, max, &n, row, i, KU_ROW_LF, 0);
			row = i + 1;
			x = KU_ROW_X0;
		} else {
			x += a;
		}
		i += (size_t) k;
	}
	push(rows, max, &n, row, len, KU_ROW_END, 0);
	return n;
}

int ku_row_of(const ku_row *rows, int n, size_t at) {
	int r;

	for (r = 0; r < n; ++r)
		if (rows[r].start <= at && (at < (size_t) rows[r].end + (rows[r].brk == KU_ROW_LF) ||
				(rows[r].brk == KU_ROW_END && at == rows[r].end)))
			return r;
	return n - 1;
}

/* The text box's advance: the art's, on the box's text pane. */
typedef struct {
	const kbdui_art *art;
	const lg_pane *p;
	void *ctx;     /* the font's (ku_font_ctx: the letters measure in the letter font) */
} box_metrics;

static float box_advance(void *ctx, uint32_t code) {
	const box_metrics *m = ctx;

	return m->art->advance(m->ctx, m->p, code);
}

lg_pane *ku_box_measured(kbdui *ui, int part) {
	lg_layout *l = ku_layout(ui, part);

	return ku_rows_part(part) && ui->art->advance && l ? lg_find(l, KU_BOX_TEXT) : NULL;
}

/* The text of part's box as ku_box_rows reads and measures it: the measured
 * box's pane with the art's advance, else nothing measured (adv NULL, only
 * the line feeds break). */
static wrap_in box_in(kbdui *ui, int part, box_metrics *m) {
	const kbd_text *t = &ui->k.text;
	wrap_in w = { t->buf, t->len > KU_TEXT_BYTES ? KU_TEXT_BYTES : t->len, ui->cfg->secret ? KU_SECRET_CHAR : 0,
	              NULL, m, 0 };

	m->art = ui->art;
	m->p = ku_box_measured(ui, part);
	m->ctx = ku_font_ctx(ui, part);
	if (m->p) {
		w.adv = box_advance;
		w.width = m->p->size[0];
	}
	return w;
}

int ku_box_rows(kbdui *ui, int part, ku_row *rows, int max) {
	box_metrics m;
	wrap_in w = box_in(ui, part, &m);

	// Word wrap or not: isOverLine runs either way, so without it a row breaks at the character.
	return ku_wrap_rows(w.s, w.len, w.mask, w.width, w.adv && ui->cfg->wrap, w.adv, w.ctx, rows, max);
}

float ku_box_pen(kbdui *ui, int part, const ku_row *row, size_t at) {
	box_metrics m;
	wrap_in w = box_in(ui, part, &m);
	float x = KU_ROW_X0;
	size_t i = row->start;

	while (i < at && i < row->end && i < w.len) {
		uint32_t c;
		int k = get(&w, i, &c);

		x += measure(&w, c);
		i += (size_t) k;
	}
	return x;
}

/* The start of the character before byte `at`. */
static size_t back_one(const wrap_in *w, size_t at) {
	if (at)
		--at;
	while (at && ((uint8_t) w->s[at] & 0xC0) == 0x80)
		--at;
	return at;
}

size_t ku_box_pos(kbdui *ui, int part, const ku_row *row, float x) {
	box_metrics m;
	wrap_in w = box_in(ui, part, &m);
	float pen = KU_ROW_X0;
	size_t i = row->start;

	while (i < row->end && i < w.len) {
		uint32_t c;
		int k = get(&w, i, &c);
		float a = measure(&w, c);

		// x on this character's [left, right): it, or the one after it from its middle (lbl_81694D3C 0.5); x
		// before the row's first character (left of the pen's start): the row's start.
		if (x < pen + a)
			return x >= pen + a * 0.5f ? i + (size_t) k : i;
		pen += a;
		i += (size_t) k;
	}
	// Past the row's last character. The next row starts by a word that moved: before the space that ends this
	// row (calcCursorPos's i - 1 at the word's start, 0x8142074c); by a character over the edge: that character
	// (the row's end); a line feed: the line feed itself; the text's end: the end.
	if (row->brk == KU_ROW_WRAP && row->word && row->end)
		return back_one(&w, row->end);
	return row->end;
}

int ku_box_cut(kbdui *ui, int part, const ku_row *rows, int n, unsigned limit, size_t *at) {
	box_metrics m;
	wrap_in w = box_in(ui, part, &m);
	const ku_row *last;
	size_t i, end;
	float x;

	if (!limit || n <= (int) limit || (int) limit > KU_ROWS_MAX)
		return 0;
	last = &rows[limit - 1];
	*at = last->end;
	// A line feed: it and everything after it go. A character over the edge: it and everything after it.
	if (last->brk != KU_ROW_WRAP || !last->word || !w.adv)
		return 1;
	// A word that moved to row limit + 1: the part of it that still fits the last row stays (the loop at
	// 0x814272e4: each character from the word's start while the pen stays short of the edge), all of it but its
	// last character when it would all fit (form+0x1B4 - 1).
	for (end = last->end; end < w.len && w.s[end] != ' ' && w.s[end] != '\n'; ++end)
		;
	x = ku_box_pen(ui, part, last, last->end);
	for (i = last->end; i < end;) {
		uint32_t c;
		int k = get(&w, i, &c);
		float a = measure(&w, c);

		if (x + a >= w.width) {
			*at = i;
			return 1;
		}
		x += a;
		i += (size_t) k;
	}
	*at = back_one(&w, end);
	return 1;
}
