/*
 * kbd_host - sdk/kbd on a PC, for tests/host/test_kbd.py. Public domain.
 *
 *   kbd_host predict [OPTIONS]   a query per stdin line (letters, or digits
 *                                with --keys); prints the candidates, best
 *                                first, as word/exact/from/uses, tab-separated
 *   kbd_host taps [OPTIONS] KEY UPPER
 *                                the multi-tap cycle, as hex code points
 *   kbd_host fuzz LIST           damaged dictionaries, one process for all
 *                                (see fuzz() below)
 *   kbd_host script [OPTIONS]    drives a keyboard, a command per stdin line:
 *                                press I T, back I T (kbd_press_back), type HEX,
 *                                do NAME, tick T, pick I, hold 1|0 (kbd_hold_shift),
 *                                mode M, lexicon dict|none, cursor B (kbd_set_cursor),
 *                                cut B (kbd_cut); label I (the key's label
 *                                and the page) and layer (kbd_layer) print only that;
 *                                after each prints the
 *                                event, "text" with | at the cursor and [ at
 *                                the provisional span, and the candidates
 *
 * OPTIONS: --dict FILE.zsd  --extra FILE.znd (up to 4)  --learned FILE
 *          --blocked  --keys  --max N  --cap BYTES  --max-chars N
 *          --no-learn  --multiline  --digits  --dot (with --digits: '.' too)
 *          --save FILE (learned words, at the end)  --refuse (refuse_past_limit)
 *          --over N (a kbd_text.over hook: the characters past N, as kbdui's rows)
 *          --under N (an over hook the other way: the characters short of N)
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "kbd.h"

static void *load(const char *path, size_t *n) {
	FILE *f = fopen(path, "rb");
	char *d;
	long len;

	if (!f) {
		perror(path);
		exit(2);
	}
	fseek(f, 0, SEEK_END);
	len = ftell(f);
	fseek(f, 0, SEEK_SET);
	d = malloc(len ? (size_t) len : 1);
	if (!d || fread(d, 1, (size_t) len, f) != (size_t) len)
		exit(2);
	fclose(f);
	*n = (size_t) len;
	return d;
}

/* The files the options load live as long as the program; freed at exit, so
   LeakSanitizer (on Linux) has nothing to report. */
static void *kept[2 + KBD_EXTRA_MAX];
static size_t nkept;

static void free_kept(void) {
	while (nkept)
		free(kept[--nkept]);
}

static void *load_kept(const char *path, size_t *n) {
	void *d = load(path, n);

	if (nkept == sizeof(kept) / sizeof(kept[0]))
		exit(2);
	if (!nkept)
		atexit(free_kept);
	return kept[nkept++] = d;
}

typedef struct {
	kbd_dict dict;
	kbd_words extra[KBD_EXTRA_MAX];
	kbd_learned learned;
	kbd_lexicon lx;
	int keys, max, learn, multiline, digits, dot, refuse;
	size_t cap, max_chars, over, under;
	const char *save;
} setup;

/* kbd_text.over: how many characters text t is past *ctx. */
static unsigned over_chars(void *ctx, const kbd_text *t) {
	size_t n = 0, i;

	for (i = 0; i < t->len; ++i)
		n += ((unsigned char) t->buf[i] & 0xC0) != 0x80;
	return n > *(size_t *) ctx ? (unsigned) (n - *(size_t *) ctx) : 0;
}

/* The other way round: how many characters text t is short of *ctx, a limit a
 * deletion can take the text further past. */
static unsigned under_chars(void *ctx, const kbd_text *t) {
	size_t n = 0, i;

	for (i = 0; i < t->len; ++i)
		n += ((unsigned char) t->buf[i] & 0xC0) != 0x80;
	return n < *(size_t *) ctx ? (unsigned) (*(size_t *) ctx - n) : 0;
}

static int options(setup *s, int argc, char **argv, int i) {
	memset(s, 0, sizeof(*s));
	s->max = KBD_CANDIDATES;
	s->cap = 256;
	s->learn = 1;
	kbd_learned_init(&s->learned);
	for (; i < argc && !strncmp(argv[i], "--", 2); ++i) {
		const char *o = argv[i], *v = i + 1 < argc ? argv[i + 1] : NULL;
		size_t n;
		void *d;

		if (!strcmp(o, "--dict") && v) {
			d = load_kept(v, &n);
			printf("dict %d\n", kbd_dict_open(&s->dict, d, n));
			if (s->dict.words.letters)
				s->lx.dict = &s->dict;
			++i;
		} else if (!strcmp(o, "--extra") && v && s->lx.extras < KBD_EXTRA_MAX) {
			d = load_kept(v, &n);
			if (kbd_words_open(&s->extra[s->lx.extras], d, n) == KBD_OK) {
				s->lx.extra[s->lx.extras] = &s->extra[s->lx.extras];
				++s->lx.extras;
			}
			++i;
		} else if (!strcmp(o, "--learned") && v) {
			printf("learned %d\n", kbd_learned_load_file(&s->learned, v));
			++i;
		} else if (!strcmp(o, "--save") && v) {
			s->save = v;
			++i;
		} else if (!strcmp(o, "--max") && v) {
			s->max = atoi(v);
			++i;
		} else if (!strcmp(o, "--cap") && v) {
			s->cap = (size_t) atoi(v);
			++i;
		} else if (!strcmp(o, "--max-chars") && v) {
			s->max_chars = (size_t) atoi(v);
			++i;
		} else if (!strcmp(o, "--over") && v) {
			s->over = (size_t) atoi(v);
			++i;
		} else if (!strcmp(o, "--under") && v) {
			s->under = (size_t) atoi(v);
			++i;
		} else if (!strcmp(o, "--blocked")) {
			s->lx.blocked_words = 1;
		} else if (!strcmp(o, "--keys")) {
			s->keys = 1;
		} else if (!strcmp(o, "--no-learn")) {
			s->learn = 0;
		} else if (!strcmp(o, "--multiline")) {
			s->multiline = 1;
		} else if (!strcmp(o, "--digits")) {
			s->digits = 1;
		} else if (!strcmp(o, "--dot")) {
			s->dot = 1;
		} else if (!strcmp(o, "--refuse")) {   /* kbd_text.refuse_past_limit */
			s->refuse = 1;
		} else {
			fprintf(stderr, "unknown option %s\n", o);
			exit(2);
		}
	}
	s->lx.learned = &s->learned;
	return i;
}

static void print_cands(const kbd_candidate *c, int n) {
	int i;

	for (i = 0; i < n; ++i)
		printf("%s%s/%d/%d/%d", i ? "\t" : "", c[i].word, c[i].exact, c[i].from, c[i].uses);
	printf("\n");
}

static void chomp(char *line) {
	line[strcspn(line, "\r\n")] = 0;
}

/* A query line: letters, or digits by keys; "=word" asks for exact words only. */
static void query(kbd_query *q, const char *line, int keys) {
	size_t at = line[0] == '=', n = strlen(line);
	uint32_t cp;
	int k;

	memset(q, 0, sizeof(*q));
	q->by_keys = keys;
	q->completions = line[0] != '=';
	while (at < n && q->len < KBD_WORD_MAX && (k = kbd_utf8_get(line + at, n - at, &cp)) > 0) {
		if (keys)
			q->keys[q->len] = (uint8_t) (cp - '0');
		q->text[q->len++] = (uint16_t) cp;
		at += (size_t) k;
	}
}

static int predict(setup *s) {
	char line[512];
	kbd_candidate *c = malloc(sizeof(*c) * (size_t) (s->max > 0 ? s->max : 1));

	while (fgets(line, sizeof(line), stdin)) {
		kbd_query q;

		chomp(line);
		query(&q, line, s->keys);
		print_cands(c, kbd_predict(&s->lx, &q, c, s->max));
	}
	free(c);
	return 0;
}

/* fuzz LIST: each LIST line "zsd FILE" or "znd FILE" (a dictionary, or a word
 * list as --extra), each file in a buffer of its own size. The stdin queries
 * go through kbd_predict with it (--blocked, KBD_CANDIDATES at most) by
 * letters and by keys, then kbd_taps(2, upper); one line per file:
 * "I open RC cands BY_LETTERS BY_KEYS taps N", the candidates summed over
 * the queries. One process for every damaged copy. */
static int fuzz(const char *list) {
	static char queries[64][512];
	char line[600], kind[8], path[512];
	int nq = 0, files = 0;
	FILE *f = fopen(list, "r");

	if (!f) {
		perror(list);
		return 2;
	}
	while (nq < 64 && fgets(queries[nq], sizeof(queries[nq]), stdin))
		chomp(queries[nq++]);
	while (fgets(line, sizeof(line), f)) {
		kbd_candidate c[KBD_CANDIDATES];
		kbd_dict dict;
		kbd_words words;
		kbd_learned learned;
		kbd_lexicon lx;
		kbd_query q;
		uint16_t t[64];
		int rc, i, keys, sum[2] = { 0, 0 };
		size_t n;
		void *d;

		chomp(line);
		if (sscanf(line, "%7s %511[^\n]", kind, path) != 2 || (strcmp(kind, "zsd") && strcmp(kind, "znd"))) {
			fprintf(stderr, "bad line: %s\n", line);
			return 2;
		}
		d = load(path, &n);
		memset(&dict, 0, sizeof(dict));
		memset(&lx, 0, sizeof(lx));
		kbd_learned_init(&learned);
		lx.learned = &learned;
		lx.blocked_words = 1;
		if (!strcmp(kind, "zsd")) {
			rc = kbd_dict_open(&dict, d, n);
			if (dict.words.letters)
				lx.dict = &dict;
		} else if ((rc = kbd_words_open(&words, d, n)) == KBD_OK) {
			lx.extra[0] = &words;
			lx.extras = 1;
		}
		for (keys = 0; keys < 2; ++keys)
			for (i = 0; i < nq; ++i) {
				query(&q, queries[i], keys);
				sum[keys] += kbd_predict(&lx, &q, c, KBD_CANDIDATES);
			}
		printf("%d open %d cands %d %d taps %d\n", files++, rc, sum[0], sum[1],
		       kbd_taps(lx.dict ? &lx : NULL, 2, 1, t, 64));
		free(d);
	}
	fclose(f);
	return 0;
}

static const struct {
	const char *name;
	kbd_action act;
} actions[] = {
	{ "backspace", KBD_BACKSPACE }, { "delete", KBD_DELETE }, { "enter", KBD_ENTER },
	{ "space", KBD_SPACE }, { "left", KBD_LEFT }, { "right", KBD_RIGHT }, { "home", KBD_HOME },
	{ "end", KBD_END }, { "shift", KBD_SHIFT }, { "caps", KBD_CAPS }, { "qwerty", KBD_TO_QWERTY },
	{ "symbols", KBD_TO_SYMBOLS }, { "phone", KBD_TO_PHONE }, { "page", KBD_NEXT_PAGE },
	{ "prevpage", KBD_PREV_PAGE }, { "digits", KBD_TO_DIGITS }, { "language", KBD_LANGUAGE },
	{ "predict", KBD_PREDICT }, { "next", KBD_NEXT_WORD }, { "ok", KBD_ACCEPT },
	{ "cancel", KBD_DISMISS }, { "up", KBD_UP }, { "down", KBD_DOWN },
};

static void print_state(const kbd *k, int ev) {
	size_t i;

	printf("%d \"", ev);
	for (i = 0; i <= k->text.len; ++i) {
		if (k->composing && i == k->compose)
			putchar('[');
		if (i == k->text.cursor)
			putchar('|');
		if (i == k->text.len)
			break;
		if (k->text.buf[i] == '\n')
			printf("\\n");
		else
			putchar(k->text.buf[i]);
	}
	printf("\" ");
	print_cands(k->cand, k->cands);
}

static int script(setup *s) {
	char line[256], *buf = malloc(s->cap ? s->cap : 1);
	kbd_lexicon bare;   /* the learned words only (another language with no word list) */
	kbd k;

	memset(&bare, 0, sizeof(bare));
	bare.learned = &s->learned;
	kbd_init(&k, buf, s->cap, &(kbd_field) { .lex = &s->lx, .learned = s->learn ? &s->learned : NULL,
		.multiline = s->multiline, .max_chars = s->max_chars, .digits = s->digits, .dot = s->dot,
		.refuse_past_limit = s->refuse, .over = s->over ? over_chars : s->under ? under_chars : NULL,
		.over_ctx = s->over ? &s->over : &s->under });
	while (fgets(line, sizeof(line), stdin)) {
		char cmd[32], arg[64];
		unsigned long t = 0;
		int ev = -1, n;
		size_t a;

		chomp(line);
		n = sscanf(line, "%31s %63s %lu", cmd, arg, &t);
		if (n < 1)
			continue;
		if (!strcmp(cmd, "press") && n >= 2)
			ev = kbd_press(&k, atoi(arg), (uint32_t) t);
		else if (!strcmp(cmd, "back") && n >= 2)
			ev = kbd_press_back(&k, atoi(arg), (uint32_t) t);
		else if (!strcmp(cmd, "hold") && n >= 2)
			ev = kbd_hold_shift(&k, atoi(arg));
		else if (!strcmp(cmd, "type") && n >= 2)
			ev = kbd_type(&k, (uint32_t) strtoul(arg, NULL, 16));
		else if (!strcmp(cmd, "tick") && n >= 2)
			ev = kbd_tick(&k, (uint32_t) strtoul(arg, NULL, 10));
		else if (!strcmp(cmd, "tapend"))   /* kbd_tap_end: the key the letter is on was left */
			ev = kbd_tap_end(&k);
		else if (!strcmp(cmd, "pick") && n >= 2)
			ev = kbd_pick(&k, atoi(arg));
		else if (!strcmp(cmd, "cursor") && n >= 2)   /* kbd_set_cursor to byte ARG */
			ev = kbd_set_cursor(&k, (size_t) strtoul(arg, NULL, 10));
		else if (!strcmp(cmd, "cut") && n >= 2)   /* kbd_cut at byte ARG */
			ev = kbd_cut(&k, (size_t) strtoul(arg, NULL, 10));
		else if (!strcmp(cmd, "limit") && n >= 2) {   /* max_chars to ARG: the text typed so far may be past it */
			k.text.max_chars = (size_t) strtoul(arg, NULL, 10);
			ev = KBD_EV_NONE;
		} else if (!strcmp(cmd, "mode") && n >= 2)
			ev = kbd_set_phone_mode(&k, atoi(arg));
		else if (!strcmp(cmd, "lexicon") && n >= 2)   /* "dict": the options' word sources; "none": no word list */
			ev = kbd_set_lexicon(&k, !strcmp(arg, "dict") ? &s->lx : &bare);
		else if (!strcmp(cmd, "label") && n >= 2) {   /* the label of key i, and the page */
			char lab[16];

			kbd_key_label(&k, k.board, atoi(arg), lab, sizeof(lab));
			printf("label %s page %d/%d\n", lab, k.page + 1, kbd_symbol_pages());
			continue;
		} else if (!strcmp(cmd, "hits")) {   /* kbd_text.limit_hits */
			printf("hits %u\n", k.text.limit_hits);
			continue;
		} else if (!strcmp(cmd, "layer")) {   /* the QWERTY layer Shift, a held Shift and Caps select */
			printf("layer %d\n", kbd_layer(&k));
			continue;
		} else if (!strcmp(cmd, "do") && n >= 2)
			for (a = 0; a < sizeof(actions) / sizeof(actions[0]); ++a)
				if (!strcmp(arg, actions[a].name))
					ev = kbd_do(&k, actions[a].act);
		if (ev < 0) {
			fprintf(stderr, "bad command: %s\n", line);
			return 2;
		}
		print_state(&k, ev);
	}
	if (s->save)
		printf("save %d\n", kbd_learned_save_file(&s->learned, s->save));
	free(buf);
	return 0;
}

static int taps(setup *s, int argc, char **argv, int i) {
	uint16_t t[64];
	int n, k;

	if (i + 2 > argc)
		return 2;
	n = kbd_taps(s->lx.dict ? &s->lx : NULL, atoi(argv[i]), atoi(argv[i + 1]), t, 64);
	for (k = 0; k < n; ++k)
		printf("%s%04x", k ? " " : "", t[k]);
	printf("\n");
	return n < 0;
}

/* board B LAYER PAGE: one "ch(hex) action phone" line per key. */
static int board(int argc, char **argv, int i) {
	const kbd_key *keys;
	int n, k;

	if (i + 3 > argc)
		return 2;
	n = kbd_board_keys((kbd_board) atoi(argv[i]), atoi(argv[i + 1]), atoi(argv[i + 2]), &keys);
	for (k = 0; k < n; ++k)
		printf("%x %d %d\n", (unsigned) keys[k].ch, (int) keys[k].act, keys[k].phone);
	return 0;
}

int main(int argc, char **argv) {
	setup s;
	int i;

	if (argc < 2)
		return 2;
	if (!strcmp(argv[1], "fuzz") && argc == 3)
		return fuzz(argv[2]);
	i = options(&s, argc, argv, 2);
	if (!strcmp(argv[1], "predict"))
		return predict(&s);
	if (!strcmp(argv[1], "script"))
		return script(&s);
	if (!strcmp(argv[1], "board"))
		return board(argc, argv, i);
	if (!strcmp(argv[1], "taps"))
		return taps(&s, argc, argv, i);
	return 2;
}
