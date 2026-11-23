/*
 * kbd_board.c - the US boards and the keyboard's state (kbd.h). Public domain.
 *
 * Three boards, as the Wii's own keyboard has them: QWERTY (with shift and
 * caps lock), two pages of symbols, and the phone pad. The phone pad types by
 * multi-tap (press 2 three times for c) or, with prediction on, by T9 (press
 * 4 6 6 3 for good, home, gone). Either way the letter or word being formed
 * is provisional: a span of the text that each press replaces.
 */

#include <string.h>

#include "kbd.h"

/* ---- The boards, in the order of the Wii's panes ---- */

#define C(ch) { (ch), KBD_NONE, -1 }
#define A(act) { 0, (act), -1 }
#define P(digit) { 0, KBD_NONE, (digit) }

/* T_key_00 to T_key_49: rows of 11, 10, 10, 10, then 9 around the space bar. */
static const kbd_key qwerty[2][50] = {
	{
		C('1'), C('2'), C('3'), C('4'), C('5'), C('6'), C('7'), C('8'), C('9'), C('0'), C('-'),
		C('q'), C('w'), C('e'), C('r'), C('t'), C('y'), C('u'), C('i'), C('o'), C('p'),
		C('a'), C('s'), C('d'), C('f'), C('g'), C('h'), C('j'), C('k'), C('l'), C('\''),
		C('z'), C('x'), C('c'), C('v'), C('b'), C('n'), C('m'), C(','), C('.'), C('/'),
		C(';'), C('='), C('['), C(']'), C('\\'), C('`'), C('!'), C('?'), C('@'),
	}, {
		C('!'), C('@'), C('#'), C('$'), C('%'), C('^'), C('&'), C('*'), C('('), C(')'), C('_'),
		C('Q'), C('W'), C('E'), C('R'), C('T'), C('Y'), C('U'), C('I'), C('O'), C('P'),
		C('A'), C('S'), C('D'), C('F'), C('G'), C('H'), C('J'), C('K'), C('L'), C('"'),
		C('Z'), C('X'), C('C'), C('V'), C('B'), C('N'), C('M'), C('<'), C('>'), C('?'),
		C(':'), C('+'), C('{'), C('}'), C('|'), C('~'), C('!'), C('?'), C('@'),
	}
};

/* T_SGNkey_00 to T_SGNkey_19, two pages. */
static const kbd_key symbols[2][20] = {
	{
		C(0x2026), C(0x2018), C(0x2019), C(0x201C), C(0x201D), C(0xAB), C(0xBB), C(0xA1), C(0xBF), C(0x20AC),
		C(0xA3), C(0xA5), C(0xA2), C(0xA9), C(0xAE), C(0x2122), C(0xB0), C(0xB1), C(0xD7), C(0xF7),
	}, {
		C(0xA7), C(0x2022), C(0xB7), C(0xBC), C(0xBD), C(0xBE), C(0xB9), C(0xB2), C(0xB3), C(0xB5),
		C(0xAC), C(0xA6), C(0xB6), C(0x266A), C(0x2605), C(0x2606), C(0x2192), C(0x2190), C(0x2191), C(0x2193),
	}
};

/* 1-9, then a <-> A, 0 (space), symbols. */
static const kbd_key phone[12] = {
	P(1), P(2), P(3), P(4), P(5), P(6), P(7), P(8), P(9), A(KBD_CASE), P(0), A(KBD_TO_SYMBOLS),
};

int kbd_board_keys(kbd_board b, int shifted, int page, const kbd_key **keys) {
	switch (b) {
	case KBD_QWERTY:
		*keys = qwerty[shifted ? 1 : 0];
		return 50;
	case KBD_SYMBOLS:
		*keys = symbols[page ? 1 : 0];
		return 20;
	case KBD_PHONE:
		*keys = phone;
		return 12;
	}
	*keys = NULL;
	return 0;
}

/* ---- Candidates ---- */

static int query_case(const uint16_t *text, int n) {
	int i, upper = 0;

	for (i = 0; i < n; ++i)
		upper += kbd_lower(text[i]) != text[i];
	if (n >= 2 && upper == n)
		return KBD_CASE_UPPER;
	return n && kbd_lower(text[0]) != text[0] ? KBD_CASE_INITIAL : KBD_CASE_LOWER;
}

/* Candidates for the word before the cursor (or the T9 keys pressed). */
static void refresh(kbd *k) {
	kbd_query q;
	size_t at, end = k->text.cursor;

	k->cands = 0;
	if (!k->lex)
		return;
	if (!k->predict && k->lex->dict)
		return;                          /* prediction switched off (the Wii's button) */
	if (k->composing == KBD_PHONE_T9) {
		k->cands = kbd_predict(k->lex, &k->typed, k->cand, KBD_CANDIDATES);
		return;
	}
	memset(&q, 0, sizeof(q));
	for (at = kbd_text_word_start(&k->text); at < end && q.len < KBD_WORD_MAX;) {
		uint32_t cp;
		int n = kbd_utf8_get(k->text.buf + at, end - at, &cp);

		if (n <= 0 || cp > 0xFFFF)
			return;
		q.text[q.len++] = (uint16_t) cp;
		at += (size_t) n;
	}
	if (at < end || !q.len)
		return;                          /* nothing typed, or a word too long */
	q.completions = 1;
	q.letter_case = query_case(q.text, q.len);
	k->cands = kbd_predict(k->lex, &q, k->cand, KBD_CANDIDATES);
}

/* Learns the word that ends at the cursor (two letters or more). */
static void learn_word(kbd *k) {
	char w[KBD_WORD_BYTES];
	size_t from = kbd_text_word_start(&k->text), n = k->text.cursor - from;
	uint32_t cp;
	int first;

	if (!k->learn || !k->learned || !n || n >= sizeof(w))
		return;
	memcpy(w, k->text.buf + from, n);
	w[n] = 0;
	first = kbd_utf8_get(w, n, &cp);
	if (first > 0 && (size_t) first < n)  /* more than one character */
		kbd_learn(k->learned, w);
}

/* ---- The provisional span ---- */

/* Shows UTF-8 s as the span being formed. */
static int show(kbd *k, const char *s) {
	return kbd_text_replace(&k->text, k->compose, s) == KBD_OK;
}

/* The span becomes ordinary text. */
static void settle(kbd *k) {
	if (k->composing == KBD_PHONE_TAP && k->tap_upper && k->shift == KBD_CASE_INITIAL)
		k->shift = KBD_CASE_LOWER;
	if (k->composing == KBD_PHONE_T9 && k->shift == KBD_CASE_INITIAL)
		k->shift = KBD_CASE_LOWER;
	k->composing = 0;
	memset(&k->typed, 0, sizeof(k->typed));
}

/* The first n characters of UTF-8 s. */
static void first_chars(const char *s, int n, char *out, size_t size) {
	size_t at = 0, len = strlen(s);
	uint32_t cp;
	int k;

	while (n-- > 0 && at < len && (k = kbd_utf8_get(s + at, len - at, &cp)) > 0 && at + (size_t) k < size)
		at += (size_t) k;
	memcpy(out, s, at);
	out[at] = 0;
}

/* T9: the chosen exact candidate; else what the best longer word starts
 * with; else the first letter of each key. */
static void show_t9(kbd *k) {
	char s[KBD_WORD_BYTES];
	int i;

	if (k->cands && k->cand[k->choice].exact) {
		show(k, k->cand[k->choice].word);
		return;
	}
	if (k->cands) {
		first_chars(k->cand[0].word, k->typed.len, s, sizeof(s));
	} else {
		size_t at = 0;

		for (i = 0; i < k->typed.len; ++i) {
			uint16_t t[64];
			int n = kbd_taps(k->lex, k->typed.keys[i], k->shift == KBD_CASE_UPPER ||
			                 (k->shift == KBD_CASE_INITIAL && i == 0), t, 64);

			if (n > 0 && at + 3 < sizeof(s))
				at += (size_t) kbd_utf8_put(t[0], s + at);
		}
		s[at] = 0;
	}
	show(k, s);
}

static int press_t9(kbd *k, int digit) {
	if (digit == 0) {                  /* the space key ends the word */
		settle(k);
		return kbd_type(k, ' ', 0);
	}
	if (k->composing != KBD_PHONE_T9) {
		settle(k);
		k->composing = KBD_PHONE_T9;
		k->compose = k->text.cursor;
		k->typed.by_keys = 1;
		k->typed.completions = 1;
	}
	if (k->typed.len == KBD_WORD_MAX)
		return KBD_EV_NONE;
	k->typed.keys[k->typed.len++] = (uint8_t) digit;
	k->typed.letter_case = k->shift;
	k->choice = 0;
	refresh(k);
	show_t9(k);
	return KBD_EV_CHANGED;
}

static int press_tap(kbd *k, int digit, uint32_t now) {
	uint16_t t[64];
	char s[4];
	int n;

	if (k->composing == KBD_PHONE_TAP && k->tap_key == digit && now - k->tap_time < KBD_TAP_MS) {
		n = kbd_taps(k->lex, digit, k->tap_upper, t, 64);
		k->tap_index = n > 0 ? (k->tap_index + 1) % n : 0;
	} else {
		settle(k);
		k->composing = KBD_PHONE_TAP;
		k->compose = k->text.cursor;
		k->tap_key = digit;
		k->tap_index = 0;
		k->tap_upper = k->shift != KBD_CASE_LOWER;
		n = kbd_taps(k->lex, digit, k->tap_upper, t, 64);
	}
	k->tap_time = now;
	if (n <= 0)
		return KBD_EV_NONE;
	s[kbd_utf8_put(t[k->tap_index], s)] = 0;
	if (!show(k, s))
		settle(k);                     /* the text is full */
	refresh(k);
	return KBD_EV_CHANGED;
}

/* ---- Input ---- */

void kbd_init(kbd *k, char *buf, size_t cap, const char *initial, const kbd_lexicon *lex) {
	memset(k, 0, sizeof(*k));
	kbd_text_init(&k->text, buf, cap, initial);
	k->lex = lex;
	k->learn = 1;
	k->predict = lex && lex->dict;
}

int kbd_type(kbd *k, uint32_t cp, uint32_t now_ms) {
	(void) now_ms;
	settle(k);
	if (k->shift != KBD_CASE_LOWER && kbd_upper(cp) != cp)
		cp = kbd_upper(cp);
	if (!kbd_is_word_char(cp))
		learn_word(k);
	if (kbd_text_insert(&k->text, cp) != KBD_OK)
		return KBD_EV_NONE;
	if (k->shift == KBD_CASE_INITIAL && kbd_lower(cp) != cp)
		k->shift = KBD_CASE_LOWER;
	refresh(k);
	return KBD_EV_CHANGED;
}

int kbd_press(kbd *k, int i, uint32_t now_ms) {
	const kbd_key *keys;
	int n = kbd_board_keys(k->board, k->shift != KBD_CASE_LOWER, k->page, &keys);

	if (i < 0 || i >= n)
		return KBD_EV_NONE;
	if (keys[i].phone >= 0)
		return k->predict && k->lex ? press_t9(k, keys[i].phone) : press_tap(k, keys[i].phone, now_ms);
	if (keys[i].ch) {
		/* Shifted boards already hold the capitals. */
		int r, shift = k->shift;

		k->shift = KBD_CASE_LOWER;
		r = kbd_type(k, keys[i].ch, now_ms);
		k->shift = shift == KBD_CASE_UPPER ? shift : KBD_CASE_LOWER;
		return r;
	}
	return kbd_do(k, keys[i].act, now_ms);
}

/* Backspace inside the provisional span. */
static int backspace_span(kbd *k) {
	if (k->composing == KBD_PHONE_T9 && k->typed.len > 1) {
		--k->typed.len;
		k->choice = 0;
		refresh(k);
		show_t9(k);
		return KBD_EV_CHANGED;
	}
	show(k, "");                       /* the last key, or the multi-tap letter */
	k->composing = 0;
	memset(&k->typed, 0, sizeof(k->typed));
	refresh(k);
	return KBD_EV_CHANGED;
}

static int next_word(kbd *k) {
	int i;

	if (k->composing != KBD_PHONE_T9 || !k->cands)
		return KBD_EV_NONE;
	for (i = k->choice + 1; i < k->cands && !k->cand[i].exact; ++i)
		;
	k->choice = i < k->cands ? i : 0;
	show_t9(k);
	return KBD_EV_CHANGED;
}

int kbd_do(kbd *k, kbd_action a, uint32_t now_ms) {
	switch (a) {
	case KBD_NONE:
		return KBD_EV_NONE;
	case KBD_BACKSPACE:
		if (k->composing)
			return backspace_span(k);
		if (kbd_text_backspace(&k->text) != KBD_OK)
			return KBD_EV_NONE;
		break;
	case KBD_SPACE:
		return kbd_type(k, ' ', now_ms);
	case KBD_ENTER:                    /* in a one-line field, Enter accepts */
		if (k->multiline)
			return kbd_type(k, '\n', now_ms);
		/* fall through */
	case KBD_ACCEPT:
		settle(k);
		learn_word(k);
		return KBD_EV_OK;
	case KBD_DISMISS:
		settle(k);
		return KBD_EV_CANCEL;
	case KBD_NEXT_WORD:
		return next_word(k);
	case KBD_SHIFT:
		k->shift = k->shift ? KBD_CASE_LOWER : KBD_CASE_INITIAL;
		break;
	case KBD_CAPS:
		k->shift = k->shift == KBD_CASE_UPPER ? KBD_CASE_LOWER : KBD_CASE_UPPER;
		break;
	case KBD_CASE:
		k->shift = (k->shift + 1) % 3;
		break;
	default:
		/* Everything else moves away from the span: it settles first. */
		settle(k);
		switch (a) {
		case KBD_DELETE: kbd_text_delete(&k->text); break;
		case KBD_LEFT: kbd_text_left(&k->text); break;
		case KBD_RIGHT: kbd_text_right(&k->text); break;
		case KBD_HOME: kbd_text_home(&k->text); break;
		case KBD_END: kbd_text_end(&k->text); break;
		case KBD_TO_QWERTY: k->board = KBD_QWERTY; k->page = 0; break;
		case KBD_TO_SYMBOLS: k->board = KBD_SYMBOLS; k->page = 0; break;
		case KBD_TO_PHONE: k->board = KBD_PHONE; k->page = 0; break;
		case KBD_NEXT_PAGE: k->page ^= 1; break;
		case KBD_PREDICT: k->predict = !k->predict && k->lex; break;
		default: return KBD_EV_NONE;
		}
	}
	refresh(k);
	return KBD_EV_CHANGED;
}

int kbd_tick(kbd *k, uint32_t now_ms) {
	if (k->composing != KBD_PHONE_TAP || now_ms - k->tap_time < KBD_TAP_MS)
		return KBD_EV_NONE;
	settle(k);
	return KBD_EV_CHANGED;
}

int kbd_pick(kbd *k, int i) {
	size_t from;

	if (i < 0 || i >= k->cands)
		return KBD_EV_NONE;
	from = k->composing == KBD_PHONE_T9 ? k->compose : kbd_text_word_start(&k->text);
	if (kbd_text_replace(&k->text, from, k->cand[i].word) != KBD_OK)
		return KBD_EV_NONE;
	settle(k);
	return kbd_type(k, ' ', 0);
}
