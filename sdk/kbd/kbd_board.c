/*
 * kbd_board.c - the US boards and the keyboard's state (kbd.h). Public domain.
 *
 * The boards of the US Wii Menu: QWERTY (with shift and caps lock), ten pages of
 * symbols, the phone pad (four modes: Abc, abc, ABC, 123) and the number entry. The phone pad types by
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

#define N A(KBD_NONE)

/* T_key_00 to T_key_49: rows of 11, 10, 10, 10, then 9 panes around the space bar. The
 * US Wii Menu uses only [ ] left of it (T_key_44, 45) and ' ` / @ right (46-49);
 * T_key_41-43 stay empty (ch 0, act KBD_NONE: the UI hides them).
 *
 * One table per layer (KBD_LAYER_*), the four columns of the Wii Menu's own table
 * (wii-ipl src/keyboard/tiPkData.cpp csUSKeyboard, wc[0..3]): plain; Caps, which
 * changes the letters only; Shift, capitals and the shifted punctuation; Shift with
 * Caps, small letters and the shifted punctuation. */
static const kbd_key qwerty[KBD_LAYERS][50] = {
	[KBD_LAYER_PLAIN] = {
		C('1'), C('2'), C('3'), C('4'), C('5'), C('6'), C('7'), C('8'), C('9'), C('0'), C('-'),
		C('q'), C('w'), C('e'), C('r'), C('t'), C('y'), C('u'), C('i'), C('o'), C('p'),
		C('a'), C('s'), C('d'), C('f'), C('g'), C('h'), C('j'), C('k'), C('l'), C(':'),
		C('z'), C('x'), C('c'), C('v'), C('b'), C('n'), C('m'), C(','), C('.'), C('='),
		N, N, N, C('['), C(']'), C('\''), C('`'), C('/'), C('@'),
	},
	[KBD_LAYER_CAPS] = {
		C('1'), C('2'), C('3'), C('4'), C('5'), C('6'), C('7'), C('8'), C('9'), C('0'), C('-'),
		C('Q'), C('W'), C('E'), C('R'), C('T'), C('Y'), C('U'), C('I'), C('O'), C('P'),
		C('A'), C('S'), C('D'), C('F'), C('G'), C('H'), C('J'), C('K'), C('L'), C(':'),
		C('Z'), C('X'), C('C'), C('V'), C('B'), C('N'), C('M'), C(','), C('.'), C('='),
		N, N, N, C('['), C(']'), C('\''), C('`'), C('/'), C('@'),
	},
	[KBD_LAYER_SHIFT] = {
		C('!'), C('\\'), C('#'), C('$'), C('%'), C('^'), C('&'), C('*'), C('('), C(')'), C('_'),
		C('Q'), C('W'), C('E'), C('R'), C('T'), C('Y'), C('U'), C('I'), C('O'), C('P'),
		C('A'), C('S'), C('D'), C('F'), C('G'), C('H'), C('J'), C('K'), C('L'), C(';'),
		C('Z'), C('X'), C('C'), C('V'), C('B'), C('N'), C('M'), C('<'), C('>'), C('+'),
		N, N, N, C('{'), C('}'), C('"'), C('?'), C('~'), C('|'),
	},
	[KBD_LAYER_SHIFT_CAPS] = {
		C('!'), C('\\'), C('#'), C('$'), C('%'), C('^'), C('&'), C('*'), C('('), C(')'), C('_'),
		C('q'), C('w'), C('e'), C('r'), C('t'), C('y'), C('u'), C('i'), C('o'), C('p'),
		C('a'), C('s'), C('d'), C('f'), C('g'), C('h'), C('j'), C('k'), C('l'), C(';'),
		C('z'), C('x'), C('c'), C('v'), C('b'), C('n'), C('m'), C('<'), C('>'), C('+'),
		N, N, N, C('{'), C('}'), C('"'), C('?'), C('~'), C('|'),
	},
};

/* T_SGNkey_00 to T_SGNkey_19, KBD_SYMBOL_PAGES pages in the Wii's own order: the US
 * table of wii-ipl src/keyboard/tiSwData.cpp (csSignKeyUS). */
static const kbd_key symbols[KBD_SYMBOL_PAGES][20] = {
	{
		C(0x002E), C(0x002C), C(0x2018), C(0x003A), C(0x003B),
		C(0x201E), C(0x201C), C(0x201D), C(0x0027), C(0x0022),
		C(0x003F), C(0x0021), C(0x0028), C(0x0029), C(0x005F),
		C(0x00BF), C(0x00A1), C(0x00AB), C(0x00BB), C(0x0026),
	},
	{
		C(0x005B), C(0x005D), C(0x007B), C(0x007D), C(0x00B7),
		C(0x003C), C(0x003E), C(0x002B), C(0x002D), C(0x00D7),
		C(0x00F7), C(0x003D), C(0x00B1), C(0x221E), C(0x0025),
		C(0x005C), C(0x002F), C(0x007C), C(0x00A7), C(0x0040),
	},
	{
		C(0x005E), C(0x007E), C(0x2122), C(0x00A9), C(0x00AE),
		C(0x00BA), C(0x00AA), C(0x266D), C(0x266A), C(0x002A),
		C(0x2190), C(0x2192), C(0x2191), C(0x2193), C(0x0023),
		C(0x0024), C(0x00A2), C(0x20AC), C(0x00A3), C(0x00A5),
	},
	{
		C(0x00E0), C(0x00E1), C(0x00E2), C(0x00E4), C(0x00E5),
		C(0x00E6), C(0x00E3), C(0x00E7), C(0x00E8), C(0x00E9),
		C(0x00EA), C(0x00EB), C(0x00EC), C(0x00ED), C(0x00EE),
		C(0x00EF), C(0x00F1), C(0x00F2), C(0x00F3), C(0x00F4),
	},
	{
		C(0x00F6), C(0x0153), C(0x00F8), C(0x00F5), C(0x00DF),
		C(0x00F9), C(0x00FA), C(0x00FB), C(0x00FC), C(0x00FD),
		C(0x00FF), C(0x00C0), C(0x00C1), C(0x00C2), C(0x00C4),
		C(0x00C5), C(0x00C6), C(0x00C3), C(0x00C7), C(0x00C8),
	},
	{
		C(0x00C9), C(0x00CA), C(0x00CB), C(0x00CC), C(0x00CD),
		C(0x00CE), C(0x00CF), C(0x00D1), C(0x00D2), C(0x00D3),
		C(0x00D4), C(0x00D6), C(0x0152), C(0x00D8), C(0x00D5),
		C(0x00D9), C(0x00DA), C(0x00DB), C(0x00DC), C(0x00DD),
	},
	{
		C(0x0178), C(0x03B1), C(0x03B2), C(0x03B3), C(0x03B4),
		C(0x03B5), C(0x03B6), C(0x03B7), C(0x03B8), C(0x03B9),
		C(0x03BA), C(0x03BB), C(0x03BC), C(0x03BD), C(0x03BE),
		C(0x03BF), C(0x03C0), C(0x03C1), C(0x03C3), C(0x03C4),
	},
	{
		C(0x03C5), C(0x03C6), C(0x03C7), C(0x03C8), C(0x03C9),
		C(0x0391), C(0x0392), C(0x0393), C(0x0394), C(0x0395),
		C(0x0396), C(0x0397), C(0x0398), C(0x0399), C(0x039A),
		C(0x039B), C(0x039C), C(0x039D), C(0x039E), C(0x039F),
	},
	{
		C(0x03A0), C(0x03A1), C(0x03A3), C(0x03A4), C(0x03A5),
		C(0x03A6), C(0x03A7), C(0x03A8), C(0x03A9), C(0x037E),
		C(0x0384), C(0x0385), C(0x0386), C(0x0387), C(0x0388),
		C(0x0389), C(0x038A), C(0x038C), C(0x038E), C(0x038F),
	},
	{
		C(0x0390), C(0x03AA), C(0x03AB), C(0x03AC), C(0x03AD),
		C(0x03AE), C(0x03AF), C(0x03B0), C(0x03C2), C(0x03CA),
		C(0x03CB), C(0x03CC), C(0x03CD), C(0x03CE), C(0x25CE),
		C(0x2606), C(0x25CB), C(0x25C7), C(0x25A1), C(0x25B3),
	},
};

/* 1-9, then Eng (the dictionary), 0, More (the symbols). Digit keys (the 123 tab) type
 * their digits; the others work by the current phone mode. */
static const kbd_key phone[12] = {
	P(1), P(2), P(3), P(4), P(5), P(6), P(7), P(8), P(9), A(KBD_LANGUAGE), P(0), A(KBD_TO_SYMBOLS),
};

/* The number entry (Address Book): W_CPkey_00-08 are 1-9, W_CPkey_10 the 0, then the delete key, then
 * the Wii Menu's dot key (W_CPkey_11, an IP address's): a number field without kbd_text.dot refuses
 * it, and a UI shows it only for a field that takes it. */
static const kbd_key digits[12] = {
	C('1'), C('2'), C('3'), C('4'), C('5'), C('6'), C('7'), C('8'), C('9'), C('0'), A(KBD_BACKSPACE), C('.'),
};

int kbd_board_keys(kbd_board b, int layer, int page, const kbd_key **keys) {
	switch (b) {
	case KBD_QWERTY:
		*keys = qwerty[layer >= 0 && layer < KBD_LAYERS ? layer : KBD_LAYER_PLAIN];
		return 50;
	case KBD_SYMBOLS:
		*keys = symbols[page >= 0 && page < KBD_SYMBOL_PAGES ? page : 0];
		return 20;
	case KBD_PHONE:
		*keys = phone;
		return 12;
	case KBD_DIGITS:
		*keys = digits;
		return 12;
	}
	*keys = NULL;
	return 0;
}

int kbd_layer(const kbd *k) {
	return (k->caps ? KBD_LAYER_CAPS : 0) | (k->shift != KBD_CASE_LOWER || k->shift_held ? KBD_LAYER_SHIFT : 0);
}

static void refresh(kbd *k);
static void settle(kbd *k);

/* The case a phone mode types in (KBD_CASE_*). */
static int mode_shift(int mode) {
	return mode == KBD_MODE_INITIAL ? KBD_CASE_INITIAL : mode == KBD_MODE_UPPER ? KBD_CASE_UPPER : KBD_CASE_LOWER;
}

int kbd_set_phone_mode(kbd *k, int mode) {
	if (mode < 0 || mode >= KBD_MODES)
		return KBD_EV_NONE;
	settle(k);
	k->mode = mode;
	k->shift = mode_shift(mode);
	refresh(k);
	return KBD_EV_CHANGED;
}

int kbd_set_lexicon(kbd *k, const kbd_lexicon *lex) {
	settle(k);
	k->lex = lex;
	refresh(k);
	return KBD_EV_CHANGED;
}

int kbd_symbol_pages(void) {
	return KBD_SYMBOL_PAGES;
}

static const char *const phone_letters[10] = {
	"_0", ".,?@", "ABC", "DEF", "GHI", "JKL", "MNO", "PQRS", "TUV", "WXYZ"
};

int kbd_key_label(const kbd *k, kbd_board b, int i, char *out, size_t size) {
	const kbd_key *keys;
	int n = kbd_board_keys(b, kbd_layer(k), k->page, &keys), len = 0;

	out[0] = 0;
	if (i < 0 || i >= n || size < 8)
		return 0;
	if (keys[i].ch) {
		len = kbd_utf8_put(keys[i].ch, out);
	} else if (keys[i].phone >= 0) {
		int d = keys[i].phone;

		if (k->mode == KBD_MODE_123) {
			out[0] = (char) ('0' + d);
			len = 1;
		} else {
			const char *t = phone_letters[d];

			for (; t[len] && (size_t) len + 1 < size; ++len)
				out[len] = (char) (k->mode == KBD_MODE_LOWER && t[len] >= 'A' && t[len] <= 'Z' ? t[len] + 32 : t[len]);
		}
	}
	out[len] = 0;
	return len;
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

/* Multi-tap: the same key again steps through its characters (step +1 forward,
 * -1 back, round at either end); a new key starts at its first, or at its
 * last going back. */
static int press_tap(kbd *k, int digit, int step, uint32_t now) {
	uint16_t t[64];
	char s[4];
	int n;

	if (k->composing == KBD_PHONE_TAP && k->tap_key == digit && now - k->tap_time < KBD_TAP_MS) {
		n = kbd_taps(k->lex, digit, k->tap_upper, t, 64);
		k->tap_index = n > 0 ? (k->tap_index + step + n) % n : 0;
	} else {
		settle(k);
		k->composing = KBD_PHONE_TAP;
		k->compose = k->text.cursor;
		k->tap_key = digit;
		k->tap_upper = k->shift != KBD_CASE_LOWER;
		n = kbd_taps(k->lex, digit, k->tap_upper, t, 64);
		k->tap_index = step < 0 && n > 0 ? n - 1 : 0;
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
	if (k->board == KBD_PHONE && k->mode == KBD_MODE_INITIAL && !kbd_is_word_char(cp)) {
		k->shift = KBD_CASE_INITIAL;     /* Abc: a capital again for the next word */
		refresh(k);
		return KBD_EV_CHANGED;
	}
	if (k->shift == KBD_CASE_INITIAL && kbd_lower(cp) != cp)
		k->shift = KBD_CASE_LOWER;
	refresh(k);
	return KBD_EV_CHANGED;
}

/* Key i of the board shown; step: which way a multi-tap key goes (+1 or -1). */
static int press_key(kbd *k, int i, int step, uint32_t now_ms) {
	const kbd_key *keys;
	int n = kbd_board_keys(k->board, kbd_layer(k), k->page, &keys);

	if (i < 0 || i >= n)
		return KBD_EV_NONE;
	if (keys[i].phone >= 0 && k->board == KBD_PHONE && k->mode == KBD_MODE_123) {
		int shift = k->shift;                 /* the 123 tab: digits only */

		k->shift = KBD_CASE_LOWER;
		settle(k);
		i = kbd_type(k, (uint32_t) ('0' + keys[i].phone), now_ms);
		k->shift = shift;
		return i;
	}
	if (keys[i].phone >= 0)   /* T9 takes a key the same either way */
		return k->predict && k->lex ? press_t9(k, keys[i].phone) : press_tap(k, keys[i].phone, step, now_ms);
	if (keys[i].ch) {
		/* The layer's table already holds the case: its character goes in as it is.
		 * A key uses up Shift (the next letter); a lock (the phone pad's ABC) stays. */
		int r, shift = k->shift;

		k->shift = KBD_CASE_LOWER;
		r = kbd_type(k, keys[i].ch, now_ms);
		k->shift = shift == KBD_CASE_UPPER ? shift : KBD_CASE_LOWER;
		return r;
	}
	return kbd_do(k, keys[i].act, now_ms);
}

int kbd_press(kbd *k, int i, uint32_t now_ms) {
	return press_key(k, i, 1, now_ms);
}

int kbd_press_back(kbd *k, int i, uint32_t now_ms) {
	return press_key(k, i, -1, now_ms);
}

int kbd_hold_shift(kbd *k, int held) {
	held = held != 0;
	if (held == k->shift_held || (held && k->board != KBD_QWERTY))
		return KBD_EV_NONE;
	k->shift_held = held;
	if (!held && k->board == KBD_QWERTY)
		k->shift = KBD_CASE_LOWER;   /* the Wii Menu's release: Shift off */
	return KBD_EV_CHANGED;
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
	/* Shift and Caps turn each other off, as the Wii Menu's keys do (B held
	 * is the one way to both: kbd_hold_shift). */
	case KBD_SHIFT:
		k->caps = 0;
		k->shift = k->shift ? KBD_CASE_LOWER : KBD_CASE_INITIAL;
		break;
	case KBD_CAPS:
		k->shift = KBD_CASE_LOWER;
		k->caps = !k->caps;
		break;
	case KBD_LANGUAGE:                 /* the UI's dictionary dialog */
		return KBD_EV_NONE;
	default:
		/* Everything else moves away from the span: it settles first. */
		settle(k);
		switch (a) {
		case KBD_DELETE: kbd_text_delete(&k->text); break;
		case KBD_LEFT: kbd_text_left(&k->text); break;
		case KBD_RIGHT: kbd_text_right(&k->text); break;
		case KBD_HOME: kbd_text_home(&k->text); break;
		case KBD_END: kbd_text_end(&k->text); break;
		case KBD_UP: kbd_text_up(&k->text); break;
		case KBD_DOWN: kbd_text_down(&k->text); break;
		/* The symbols page stays across boards: the window opens again on the
		 * page it was left on, as the Wii Menu keeps it (MemoSetting's
		 * uSignPage). */
		/* QWERTY starts without Shift: the phone pad's case (ABC) is no Shift of its own, from the symbols too. */
		case KBD_TO_QWERTY: k->board = KBD_QWERTY; k->shift = KBD_CASE_LOWER; break;
		case KBD_TO_SYMBOLS: k->board = KBD_SYMBOLS; break;
		case KBD_TO_PHONE: k->board = KBD_PHONE; k->shift = mode_shift(k->mode); break;
		case KBD_TO_DIGITS: k->board = KBD_DIGITS; break;
		case KBD_NEXT_PAGE: k->page = (k->page + 1) % KBD_SYMBOL_PAGES; break;
		case KBD_PREV_PAGE: k->page = (k->page + KBD_SYMBOL_PAGES - 1) % KBD_SYMBOL_PAGES; break;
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
	return kbd_tap_end(k);
}

int kbd_tap_end(kbd *k) {
	if (k->composing != KBD_PHONE_TAP)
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
	kbd_type(k, ' ', 0);   /* the word went in (perhaps cut to the limit), whether the space fits or not */
	return KBD_EV_CHANGED;
}

/* Byte `at` of the text, at most its length, back to a character's start. */
static size_t char_start(const kbd_text *t, size_t at) {
	if (at > t->len)
		at = t->len;
	while (at && at < t->len && ((uint8_t) t->buf[at] & 0xC0) == 0x80)
		--at;
	return at;
}

int kbd_set_cursor(kbd *k, size_t at) {
	at = char_start(&k->text, at);
	if (at == k->text.cursor && !k->composing)
		return KBD_EV_NONE;   /* the caret stays (Up on the first row at the start): nothing changes */
	settle(k);
	k->text.cursor = at;
	refresh(k);
	return KBD_EV_CHANGED;
}

int kbd_cut(kbd *k, size_t len) {
	len = char_start(&k->text, len);
	if (len >= k->text.len)
		return KBD_EV_NONE;
	if (k->composing && k->text.cursor > len)
		settle(k);   // the span loses its end: what is left of it is ordinary text
	k->text.len = len;
	k->text.buf[len] = 0;
	if (k->text.cursor > len)
		k->text.cursor = len;
	refresh(k);
	return KBD_EV_CHANGED;
}
