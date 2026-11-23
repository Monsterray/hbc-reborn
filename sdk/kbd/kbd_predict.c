/*
 * kbd_predict.c - word candidates from a lexicon (kbd.h). Public domain.
 *
 * Ranking. The dictionary stores no frequencies, but its graph lists the
 * words of one key sequence most common first ("4663": good, home, gone,
 * hood), so the order a walk meets them in is the ranking. On top of it:
 * words as long as what was typed before longer ones, and the user's own
 * words (kbd_learned) before the dictionary's, most used first.
 *
 * The walk. A DAWG cell's implicit sibling is the cell after its subtree, so
 * walking a subtree finds it on the way; only a subtree the walk does not
 * enter is scanned (kbd_dawg_skip). Each search is bounded (STEP_LIMIT), so a
 * damaged or hostile file costs at most that much time.
 */

#include <string.h>

#include "kbd_int.h"

#define STEP_LIMIT 2000000u   /* bytes read per search; a real one reads < 100,000 */

typedef enum { WORDS, SUFFIXES, PREFIXES } part;

typedef struct {
	const kbd_lexicon *lx;
	const kbd_query *q;
	uint16_t typed[KBD_WORD_MAX];   /* q->text, folded */
	kbd_candidate *out;
	int max, n;
	uint32_t order, steps;
	int stop;
	uint16_t word[KBD_WORD_MAX];    /* the walk's current word */
} search;

/* ---- Ranking and the candidate list ---- */

static int better(const kbd_candidate *a, const kbd_candidate *b) {
	if (a->exact != b->exact)
		return a->exact > b->exact;
	if (a->uses != b->uses)
		return a->uses > b->uses;
	if (a->letters != b->letters)      /* (only completions differ in length) */
		return a->letters < b->letters;
	return a->order < b->order;
}

/* Is UTF-8 s the word w[0..n) (case aside)? */
static int same_word(const char *s, const uint16_t *w, int n) {
	size_t len = strlen(s);
	int i = 0, k;
	uint32_t cp;

	while (len && (k = kbd_utf8_get(s, len, &cp)) > 0) {
		if (i == n || kbd_lower(cp) != kbd_lower(w[i]))
			return 0;
		s += k;
		len -= (size_t) k;
		++i;
	}
	return i == n && !len;
}

static int is_blocked(const kbd_lexicon *lx, const uint16_t *w, int n) {
	uint16_t b[KBD_WORD_MAX];
	uint32_t i;
	int len, k;

	if (!lx->dict)
		return 0;
	for (i = 0; i < lx->dict->blocked_count; ++i) {
		if ((len = kbd_dict_blocked(lx->dict, i, b, KBD_WORD_MAX)) != n)
			continue;
		for (k = 0; k < n && kbd_lower(w[k]) == kbd_lower(b[k]); ++k)
			;
		if (k == n)
			return 1;
	}
	return 0;
}

/* Writes w as UTF-8 in the case the query asks for. */
static int encode(const kbd_query *q, const uint16_t *w, int n, char *out) {
	int i, at = 0;

	for (i = 0; i < n; ++i) {
		uint32_t cp = w[i];
		int k;

		if (q->letter_case == KBD_CASE_UPPER || (q->letter_case == KBD_CASE_INITIAL && i == 0))
			cp = kbd_upper(cp);
		if (at + 3 >= KBD_WORD_BYTES || !(k = kbd_utf8_put(cp, out + at)))
			return 0;
		at += k;
	}
	out[at] = 0;
	return 1;
}

/* Offers the word w[0..n) found in `from`, with the user's uses of it. */
static void offer(search *s, const uint16_t *w, int n, int from, uint16_t uses) {
	kbd_candidate c;
	int i, at;

	if (!s->max)
		return;
	memset(&c, 0, sizeof(c));
	c.letters = (uint8_t) n;
	c.exact = n == s->q->len;
	c.from = (uint8_t) from;
	c.uses = uses;
	c.order = s->order++;
	if (s->n == s->max && !better(&c, &s->out[s->n - 1]))
		return;
	if (from != KBD_FROM_BLOCKED && !s->lx->blocked_words && is_blocked(s->lx, w, n))
		return;
	if (!encode(s->q, w, n, c.word))
		return;
	for (i = 0; i < s->n; ++i) {
		if (same_word(s->out[i].word, w, n)) {
			if (!better(&c, &s->out[i]))
				return;
			memmove(&s->out[i], &s->out[i + 1], (size_t) (s->n - i - 1) * sizeof(c));
			--s->n;
			break;
		}
	}
	for (at = s->n; at > 0 && better(&c, &s->out[at - 1]); --at)
		;
	if (s->n == s->max)
		--s->n;                      /* the last one drops out */
	memmove(&s->out[at + 1], &s->out[at], (size_t) (s->n - at) * sizeof(c));
	s->out[at] = c;
	++s->n;
}

/* ---- Matching ---- */

/* Does letter cp fit position i of what was typed? Past the end, any letter
 * does (a completion). */
static int fits(const search *s, int i, uint32_t cp, int key) {
	if (i >= s->q->len)
		return 1;
	if (s->q->by_keys)
		return key == s->q->keys[i];
	return kbd_fold(cp) == s->typed[i];
}

/* A whole word from a list (learned or extra): offered if it fits. */
static void try_word(search *s, const uint16_t *w, int n, int from, uint16_t uses) {
	int i;

	if (n < s->q->len || (n > s->q->len && !s->q->completions))
		return;
	for (i = 0; i < n; ++i)
		if (!fits(s, i, w[i], s->q->by_keys ? kbd_key_of(s->lx, w[i]) : 0))
			return;
	offer(s, w, n, from, uses);
}

/* ---- The dictionary walk ---- */

static uint32_t walk(search *s, const kbd_dawg *g, part p, uint32_t at, int depth, int need_end);

/* A word ends at depth `len` of part p. */
static void word_end(search *s, part p, int len) {
	const kbd_dict *z = s->lx->dict;

	if (p == PREFIXES) {
		/* "l'" typed and more after it: the rest is a word of the main list. */
		if (len < s->q->len)
			walk(s, &z->words, WORDS, z->words.graph, len, 0);
		return;
	}
	if (len >= s->q->len)
		offer(s, s->word, len, KBD_FROM_DICT, 0);
	/* "john" and more typed after it: perhaps a suffix ('s, .com). */
	if (p == WORDS && len < s->q->len && z->suffixes.letters)
		walk(s, &z->suffixes, SUFFIXES, z->suffixes.graph, len, 0);
}

/* Walks the sibling list at `at`, which holds letter `depth` of a word.
 * Returns the byte after the list's first run of implicit siblings (the
 * parent's implicit sibling) when need_end, else 0; also 0 on damage. */
static uint32_t walk(search *s, const kbd_dawg *g, part p, uint32_t at, int depth, int need_end) {
	uint32_t run_end = 0;
	int first_run = 1;

	while (at && !s->stop) {
		kbd_cell c;
		uint32_t end = 0;            /* the byte after this cell's subtree, once known */
		int want_end;

		if (s->steps >= STEP_LIMIT || !kbd_dawg_cell(g, at, &c) || c.letter >= g->letters) {
			s->stop = s->steps >= STEP_LIMIT;
			return 0;
		}
		s->steps += c.next - at;
		want_end = c.sibling_implicit || (first_run && need_end);
		if (!c.child_implicit)
			end = c.next;
		if (depth < KBD_WORD_MAX && fits(s, depth, g->alpha[c.letter], g->key[c.letter])) {
			s->word[depth] = g->alpha[c.letter];
			if (c.terminal)
				word_end(s, p, depth + 1);
			if (c.child && (depth + 1 < s->q->len || s->q->completions)) {
				uint32_t e = walk(s, g, p, c.child, depth + 1, c.child_implicit && want_end);

				if (c.child_implicit && want_end)
					end = e;
			}
		}
		if (want_end && !end && !kbd_dawg_skip(g, at, &end, &s->steps))
			return 0;
		if (first_run && !c.sibling_implicit) {
			run_end = end;
			first_run = 0;
		}
		at = c.sibling_implicit ? end : c.sibling;
	}
	return need_end ? run_end : 0;
}

/* ---- The sources ---- */

static void from_learned(search *s) {
	const kbd_learned *h = s->lx->learned;
	int i;

	for (i = 0; h && i < h->count; ++i) {
		uint16_t w[KBD_WORD_MAX];
		const char *p = h->w[i].word;
		size_t len = strlen(p);
		uint32_t cp;
		int n = 0, k;

		while (len && n < KBD_WORD_MAX && (k = kbd_utf8_get(p, len, &cp)) > 0 && cp <= 0xFFFF) {
			w[n++] = (uint16_t) cp;
			p += k;
			len -= (size_t) k;
		}
		if (!len)
			try_word(s, w, n, KBD_FROM_LEARNED, h->w[i].uses ? h->w[i].uses : 1);
	}
}

static void from_extra(search *s) {
	int e;
	uint32_t i;

	for (e = 0; e < s->lx->extras && e < KBD_EXTRA_MAX; ++e) {
		const kbd_words *list = s->lx->extra[e];

		for (i = 0; list && i < list->count; ++i) {
			uint16_t w[KBD_WORD_MAX];
			int n = kbd_words_get(list, i, w, KBD_WORD_MAX);

			if (n > 0)
				try_word(s, w, n, KBD_FROM_EXTRA, 0);
		}
	}
}

static void from_blocked(search *s) {
	const kbd_dict *z = s->lx->dict;
	uint32_t i;

	for (i = 0; z && s->lx->blocked_words && i < z->blocked_count; ++i) {
		uint16_t w[KBD_WORD_MAX];
		int n = kbd_dict_blocked(z, i, w, KBD_WORD_MAX);

		if (n > 0)
			try_word(s, w, n, KBD_FROM_BLOCKED, 0);
	}
}

int kbd_predict(const kbd_lexicon *lx, const kbd_query *q, kbd_candidate *out, int max) {
	search s;
	int i;

	if (!lx || !q || q->len < 1 || q->len > KBD_WORD_MAX || max < 0)
		return 0;
	memset(&s, 0, sizeof(s));
	s.lx = lx;
	s.q = q;
	s.out = out;
	s.max = max;
	for (i = 0; i < q->len; ++i)
		s.typed[i] = (uint16_t) kbd_fold(q->text[i]);
	/* The learned words first: a word found again later keeps their uses. */
	from_learned(&s);
	if (lx->dict) {
		walk(&s, &lx->dict->words, WORDS, lx->dict->words.graph, 0, 0);
		if (lx->dict->prefixes.letters)
			walk(&s, &lx->dict->prefixes, PREFIXES, lx->dict->prefixes.graph, 0, 0);
	}
	from_extra(&s);
	from_blocked(&s);
	return s.n;
}

/* ---- Keys ---- */

int kbd_key_of(const kbd_lexicon *lx, uint32_t cp) {
	const kbd_dawg *g = lx && lx->dict ? &lx->dict->words : NULL;
	uint32_t lower = kbd_lower(cp);
	int i;

	for (i = 0; g && i < g->letters; ++i)
		if (g->alpha[i] == lower)
			return g->key[i];
	return kbd_us_key(cp);
}

/* The US cycles, in the order of the Wii's own English ones (record 30). */
static const char *const us_taps[10] = {
	" 0", ".,?!1@'\"-()/:_;+&%*=<>$[]{}\\~^#", "abc2", "def3", "ghi4", "jkl5", "mno6", "pqrs7",
	"tuv8", "wxyz9"
};

int kbd_taps(const kbd_lexicon *lx, int key, int upper, uint16_t *out, int max) {
	const char *t;
	int n;

	if (lx && lx->dict && lx->dict->taps)
		return kbd_dict_taps(lx->dict, key, upper, out, max);
	if (key < 0 || key > 9)
		return KBD_E_NOTFOUND;
	t = us_taps[key];
	if ((int) strlen(t) > max)
		return KBD_E_SPACE;
	for (n = 0; t[n]; ++n)
		out[n] = (uint16_t) (upper ? kbd_upper((uint8_t) t[n]) : (uint8_t) t[n]);
	return n;
}
