// A command-line front end to sdk/kbdui's logic for tests/host/test_kbdui.py.
//   kbdui_host presets                each preset's effective options and config (kbdui_preset_options,
//                                     kbdui_options_effective, ku_config_of): "preset NAME MENU OPTIONS CONFIG", where
//                                     OPTIONS is "base=B box=X first=F switch=S linefeed=L predict=P dict=D symbols=Y
//                                     learn=N dot=O bars=R wrap=W right=G repeat=T secret=C cancel=Q limit=M rows=W"
//                                     and CONFIG "parts=HEX boards=HEX saved=F digits=D" ("-" for an empty MENU)
//   kbdui_host options P KEY=VAL...   preset P's options with KEY=VAL changed (the names above; first=-1 for
//                                     KBDUI_FIRST_SAVED), as presets prints them: "options OPTIONS CONFIG", or
//                                     "options error R"
//   kbdui_host width FONT SIZE TEXT...   each TEXT's width in a font (a BRFNT/BRFNA file) drawn SIZE layout units
//                                     wide, as lytgx advances the pen (no character spacing): "width TEXT W"
//   kbdui_host wrap WIDTH WRAP MASK TEXT [FONT FONT_W CHAR_SPACE]   the text box's rows (ku_wrap_rows) of TEXT
//                                     (%HH a byte) in a box WIDTH wide, word wrap WRAP (0/1), each character as
//                                     code point MASK (0: itself): every code point 10 units wide, or its advance
//                                     in FONT at a font size FONT_W across with that spacing: "rows N", then
//                                     "row START END end|lf|wrap" for each
//   kbdui_host kinds                  each kind and state: "kind state file|- button|toggle|shift_caps|arrow"
//   kbdui_host table                  every cell of ku_next: "MACHINE STATE NEXT..." (an input each, - none)
//   kbdui_host seq KIND INPUT...      the states the transition table (ku_next) takes a pane of KIND through
//                 from rest, one an input (press in out finished close on off release show hide): "STATE ..."
//                 (- for no change)
//   kbdui_host run ARC [aspect:16x9] TOKEN...   a keyboard on ARC (an unpacked U8 archive), for a 4:3 console
//                 or (aspect:16x9 first) a 16:9 one (kbdui_art.aspect), one update per token:
//     start:P[:LIMIT[:INITIAL]]   kbdui_start with preset P's options (kbdui_preset_set), the opt: changes, a
//                 limit of LIMIT characters (if given) and the initial text INITIAL (the learned words "the then
//                 there they" predict; %HH in it is the byte HH, for UTF-8)
//     preset:P[:INITIAL]   the same with the preset's own limit
//     opt:KEY=VAL every later start's option KEY changed after its preset (the names of "presets"); opt: alone
//                 drops the changes
//     dicts:G:MASK:SAVED   the next start's dictionaries: group G (kbdui_group), a word list (an empty
//                 one) for each dictionary d with bit d of MASK set, the group's first first, and the saved
//                 choice SAVED (-1 for none) in the memo. Before it: the US group, no word lists, no saved choice.
//     hint:TEXT   the next start's hint ("hint:" for none)
//     memo:D:P:PG:B:M   the next start's memo (dictionary, predict, page, board, mode); memo:get takes the
//                 keyboard's (kbdui_memo_get, as an app saves it). Before it: kbdui_memo_default.
//     memo        prints the keyboard's memo: "memo D P PG B M"
//     pack:HEX    kbdui_memo_unpack of the bytes HEX: "unpack R D P PG B M", then kbdui_memo_pack of the result:
//                 "pack HEX"
//     hint        prints what the box's hint shows (kbdui_hint): "hint "...""
//     options     prints the keyboard's options (kbdui_options_get): "options OPTIONS"
//     learned     prints how many words are learned (four at first): "learned N"
//     suspend:H   kbdui_suspend (H 1: hidden)    resume   kbdui_resume    (each prints the state, suspended S)
//     controls:C  the next start's controls (kbdui_controls: 0 kbdui's, 1 the Wii Menu's)
//     appear:1    later starts leave the keyboard APPEARING for the tokens after (the clock is theirs); appear:0
//                 (the default) runs each start's appear through: one update 500 ms on, nothing pressed or pointed

//     u d l r a b + - 2   a button: down and held for one update          p:X:Y   the pointer at (X, Y), layout units; p:- none
//     down:K      button K goes down and stays held, through every later update (wait too), until up:K
//     up:K        button K is let go: one update without it
//     wait:MS     the clock MS on, one update   close   kbdui_close as Cancel   stop   kbdui_stop
//     scene       the frame's draw steps:  "item PART PANE kind fill x y w h alpha vtx tint white clip x y w h text"
//     nav         each button, its rectangle in the plane and where each D-pad way goes from it:
//                 "nav PART NAME x y w h UP DOWN LEFT RIGHT" (- for nowhere)
//     text:P:PANE what pane PANE of part P (KBDUI_PART_*) is set to show:  "text PANE "..."" (any kind of
//                 pane, so the small layouts' empty panes show what a part writes; a line feed as \n)
//     advance:fake  advance:FONT   the art's advance (kbdui_art.advance) from then on: every code point 10 of the
//                 pane's units, or lytgx's lg_text_advance in FONT (a BRFNT/BRFNA file); before it, none (the text
//                 box does not wrap)
//     nocaret     the art's caret metric (kbdui_art.caret) taken away from then on: no caret is drawn
//     advance2:FONT   the letter font (kbdui_art.font2) the letter boxes draw and measure with: lg_text_advance in FONT
//     rows        the text box's rows at the last sync and the caret in what it shows: "rows N S-E:B ... caret C"
//                 (B e for the text's end, l a line feed, w a wrap; N 0 without word wrap)
//     st:P:PANE   the animation state of pane PANE of part P:  "st PANE STATE"
//     shown:P:PANE  whether the part hides pane PANE of part P (lg_hide):  "shown PANE 1|0" (- for no such pane)
//     cands:W,W,...  the keyboard's candidates replaced (a test's list; the strip lays it out on the next update)
//     strip       the strip's line: "strip count C first F last L whole W left L right R scrolling S offset O"
//     box         the text box's window (kbdui_textbox): "box rows N held H first F caret C scroll S scrolling A up U
//                 down D", or "box -"
//     hold:MS     A held (not pressed) for MS, one update each 1/60 s: "hold FRAMES starts F,..." (the frames,
//                 from the hold's first, at which a strip scroll or a text box scroll started; - for none), then
//                 the state
//     fb          the feedback (kbdui_feedback_next) drained after every start, update and close since the last
//                 fb, oldest first: "fb NAME:ARG ..." (kbdui_feedback_name), or "fb -" for none
//     rumbles     how many of the events drained since the last rumbles rumble (kbdui_feedback_rumbles): "rumbles N"
//     count       the calls since the last count, then zeroed (kbdui's ku_count, lytgx's lg_count; this program's
//                 own queries left out): "count updates U find F relayout R refresh S wrap W alloc A"
//   kbdui_host user LEARNED MEMO FROM|- TOKEN...   the user's files (kbdui_user): loaded, the tokens, saved:
//     learn:WORD (kbd_learn)  memo:D:P:PG:B:M (the memo as a keyboard leaves it)  save (a save now);
//     "load D P PG B M WORD,..." after the load, "save R" after each save
//   kbdui_host pages AREA MARGIN W,W,...   the strip's page rule on those word widths, for each first word:
//                 "base B next N prev P line BEGIN END WHOLE"
//   After each token: "state S focus NAME X Y ch CH board B shift S mode M page P predict P anims R D
//   modal M buttons N ok O dict D cursor C layer L text "..." cands W,W,..." (cursor: kbd's, a byte offset;
//   layer: kbd_layer)
// Text metrics are a stand-in: every code point is 10 of the text pane's own units wide (the caret; the
// advance after advance:fake). Exit 2 with no arguments.

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../../../sdk/kbdui/ku_int.h"

#define CHAR_W 10.0f

static uint8_t *slurp(const char *path, size_t *n) {
	FILE *f = fopen(path, "rb");
	uint8_t *d;
	long len;

	if (!f)
		return NULL;
	fseek(f, 0, SEEK_END);
	len = ftell(f);
	fseek(f, 0, SEEK_SET);
	d = malloc(len + 1);
	if (!d || fread(d, 1, len, f) != (size_t) len)
		exit(3);
	fclose(f);
	*n = len;
	return d;
}

static int fake_caret(void *ctx, lg_layout *l, const char *pane, int pos, lg_rect *out) {
	lg_pane *p = lg_find(l, pane);
	uint32_t codes[256];
	int n, i, line = 0, col = 0;
	float lh;
	lg_rect r;

	(void) ctx;
	if (!p)
		return -1;
	n = lg_text_codes(p, codes, 256);
	for (i = 0; i < pos && i < n; ++i) {   // its line and column: lytgx draws a line at each '\n'
		if (codes[i] == '\n') {
			++line;
			col = 0;
		} else {
			++col;
		}
	}
	r = lg_pane_rect(p);
	lh = p->p.font_size[1] + p->p.line_space;   // a line's height, as the text box's rows (37 in T_2l_TextBox)
	if (lh <= 0 || lh * p->m[4] > r.h)
		lh = r.h / p->m[4];   // a layout's pane with no font size: the whole pane, one line
	// The pane's own units, as the font's advances, from where lg_text_offset moves the pen.
	out->x = r.x + p->m[0] * (p->text_off[0] + CHAR_W * col);
	out->y = r.y + p->m[4] * (p->text_off[1] + lh * line);
	out->w = 0;
	out->h = p->m[4] * lh;
	return 0;
}

// The text box's advance as a stand-in: every code point CHAR_W of the pane's own units, as fake_caret.
static float fake_advance(void *ctx, const lg_pane *p, uint32_t code) {
	(void) ctx;
	(void) p;
	(void) code;
	return CHAR_W;
}

// The advance in a real font (advance:FONT): lytgx's own measure, as the Wii's draw moves the pen.
static float font_advance(void *ctx, const lg_pane *p, uint32_t code) {
	return lg_text_advance(ctx, p, code);
}

// ku_wrap_rows' measure for the wrap command: the advance in a stand-in text pane (font size, spacing).
typedef struct {
	const wf_font *f;
	lg_pane p;
} wrap_metrics;

static float wrap_advance(void *ctx, uint32_t code) {
	wrap_metrics *m = ctx;

	return m->f ? lg_text_advance(m->f, &m->p, code) : CHAR_W;
}

// %HH in a token is byte HH (UTF-8 and line feeds whatever the console's code page does to argv).
static void unescape(const char *in, char *out, size_t size) {
	size_t n = 0;
	unsigned hex;

	for (; *in && n + 1 < size; ++in)
		if (*in == '%' && in[1] && in[2] && sscanf(in + 1, "%2x", &hex) == 1) {
			out[n++] = (char) hex;
			in += 2;
		} else {
			out[n++] = *in;
		}
	out[n] = 0;
}

/* x with lytgx's and kbdui's call counts (the count token) left as they were: the harness's own queries. */
#define QUIET(x) do { lg_counts lc_ = lg_count; ku_counts kc_ = ku_count; x; lg_count = lc_; ku_count = kc_; } while (0)

static void print_state(kbdui *ui) {
	const kbd *k = kbdui_kbd(ui);
	kbdui_focus_info f;
	int run, done, i;

	char text[2 * KU_TEXT_BYTES] = "";
	const char *t;
	size_t at = 0;

	for (t = kbdui_text(ui); *t; ++t)   // a line feed as \n: one line a state
		at += (size_t) snprintf(text + at, sizeof(text) - at, *t == '\n' ? "\\n" : "%c", *t);
	kbdui_anims(ui, &run, &done);
	if (kbdui_focus(ui, &f))
		snprintf(f.name, sizeof(f.name), "-");
	printf("state %d focus %s %.1f %.1f ch %s board %d shift %d mode %d page %d predict %d anims %d %d modal %d "
		   "buttons %d ok %d dict %d cursor %u layer %d text \"%s\" cands ",
		   kbdui_state(ui), f.name, f.x, f.y, f.ch[0] ? f.ch : "-", k->board, k->shift, k->mode, k->page, k->predict,
		   run, done, kbdui_modal(ui), ui->n, kbdui_pressed_ok(ui), kbdui_dictionary(ui), (unsigned) k->text.cursor,
		   kbd_layer(k), text);
	for (i = 0; i < k->cands; ++i)
		printf("%s%s", i ? "," : "", k->cand[i].word);
	printf("%s\n", k->cands ? "" : "-");
}

static void scene_item(void *ctx, const kbdui_scene_item *it) {
	const char *s = it->text;

	(void) ctx;
	printf("item %s %s %d %d %.2f %.2f %.2f %.2f %.3f %08x %08x %d,%d,%d,%d clip %.2f %.2f %.2f %.2f \"",
		   it->part, it->pane, it->kind, it->fill, it->r.x, it->r.y, it->r.w, it->r.h, it->alpha, (unsigned) it->vtx,
		   (unsigned) it->tint, it->white[0], it->white[1], it->white[2], it->white[3], it->clip.x, it->clip.y,
		   it->clip.w, it->clip.h);
	for (; s && *s; ++s)   // a line feed as \n: one line an item
		printf(*s == '\n' ? "\\n" : "%c", *s);
	printf("\"\n");
}

// The KBDUI_IN_* bit of a button token ("u", "+", ...), 0 for none.
static uint32_t button_bit(const char *a) {
	static const char keys[] = "udlrab+-2";
	static const uint32_t bits[] = { KBDUI_IN_UP, KBDUI_IN_DOWN, KBDUI_IN_LEFT, KBDUI_IN_RIGHT, KBDUI_IN_A, KBDUI_IN_B,
		KBDUI_IN_PLUS, KBDUI_IN_MINUS, KBDUI_IN_TWO };
	const char *at = a[0] ? strchr(keys, a[0]) : NULL;

	return at && !a[1] ? bits[at - keys] : 0;
}

// Each button and where the D-pad goes from it: "nav PART NAME x y w h UP DOWN LEFT RIGHT" (the rectangle in the
// plane; a button's name, or - for none). The focus is left as it was.
static void nav(kbdui *ui) {
	static const int dirs[4][2] = { { 0, -1 }, { 0, 1 }, { -1, 0 }, { 1, 0 } };
	int keep = ui->focus, i, d;

	for (i = 0; i < ui->n; ++i) {
		lg_rect r = ku_button_rect(&ui->b[i], ku_layout(ui, ui->b[i].part));

		printf("nav %d %s %.1f %.1f %.1f %.1f", ui->b[i].part, ui->b[i].name, r.x, r.y, r.w, r.h);
		ui->focus = i;
		for (d = 0; d < 4; ++d) {
			int to = ku_focus_step(ui, dirs[d][0], dirs[d][1]);

			printf(" %s", to >= 0 ? ui->b[to].name : "-");
		}
		printf("\n");
	}
	ui->focus = keep;
}

/* The feedback drained after every start, update and close, as the fb token prints it: " name:arg" each; and how
 * many of those events rumble (kbdui_feedback_rumbles), as the rumbles token prints it. */
static char fb_seen[4096];
static int rumbles_seen;

static void fb_drain(kbdui *ui) {
	kbdui_feedback fb;
	size_t at = strlen(fb_seen);

	while (kbdui_feedback_next(ui, &fb)) {
		rumbles_seen += kbdui_feedback_rumbles(&fb) != 0;
		if (at < sizeof(fb_seen))
			at += (size_t) snprintf(fb_seen + at, sizeof(fb_seen) - at, " %s:%d", kbdui_feedback_name(fb.kind), fb.arg);
	}
}

/* user LEARNED MEMO FROM|- TOKEN...: kbdui_user_load (FROM: the learned_from file, - for none), each token, then
 * kbdui_user_save. Prints "load D P PG B M WORD,..." after the load and "save R" after each save. */
static int user(int argc, char **argv) {
	static kbdui_user u;
	int i;

	kbdui_user_load(&u, argv[2], argv[3], strcmp(argv[4], "-") ? argv[4] : NULL);
	printf("load %d %d %d %d %d ", u.memo.dictionary, u.memo.predict, u.memo.page, u.memo.board, u.memo.mode);
	for (i = 0; i < u.learned.count; ++i)
		printf("%s%s", i ? "," : "", u.learned.w[i].word);
	printf("\n");
	for (i = 5; i < argc; ++i) {
		const char *a = argv[i];

		if (!strncmp(a, "learn:", 6)) {
			if (kbd_learn(&u.learned, a + 6) != KBD_OK)
				return 2;
		} else if (!strncmp(a, "memo:", 5)) {
			kbdui_memo *m = &u.memo;
			int board;

			if (sscanf(a + 5, "%d:%d:%d:%d:%d", &m->dictionary, &m->predict, &m->page, &board, &m->mode) != 5)
				return 2;
			m->board = (kbd_board) board;
		} else if (!strcmp(a, "save")) {
			printf("save %d\n", kbdui_user_save(&u));
		} else {
			return 2;
		}
	}
	printf("save %d\n", kbdui_user_save(&u));
	return 0;
}

// ---- Options by name ----

#define OPTS_MAX 16

// One option of o set from "KEY=VAL": 0, or -1 for an unknown key.
static int opt_set(kbdui_options *o, const char *kv) {
	const char *eq = strchr(kv, '=');
	size_t k = eq ? (size_t) (eq - kv) : 0;
	int v = eq ? atoi(eq + 1) : 0;

#define IS(name) (k == strlen(name) && !strncmp(kv, name, k))
	if (!eq)
		return -1;
	if (IS("base"))
		o->base = (kbdui_base) v;
	else if (IS("box"))
		o->box = (kbdui_box) v;
	else if (IS("first"))
		o->first = v;
	else if (IS("switch"))
		o->board_switch = (uint8_t) v;
	else if (IS("linefeed"))
		o->linefeed = (uint8_t) v;
	else if (IS("predict"))
		o->predict = (uint8_t) v;
	else if (IS("dict"))
		o->dictionary = (uint8_t) v;
	else if (IS("symbols"))
		o->symbols = (uint8_t) v;
	else if (IS("learn"))
		o->learn = (uint8_t) v;
	else if (IS("dot"))
		o->dot = (uint8_t) v;
	else if (IS("bars"))
		o->separators = (uint8_t) v;
	else if (IS("wrap"))
		o->wrap = (uint8_t) v;
	else if (IS("right"))
		o->space_by_right = (uint8_t) v;
	else if (IS("repeat"))
		o->repeat_typing = (uint8_t) v;
	else if (IS("refuse"))
		o->refuse_past_limit = (uint8_t) v;
	else if (IS("secret"))
		o->secret = (uint8_t) v;
	else if (IS("cancel"))
		o->cancel = eq + 1;
	else if (IS("limit"))
		o->limit = (unsigned) v;
	else if (IS("rows"))
		o->rows = (unsigned) v;
	else
		return -1;
#undef IS
	return 0;
}

static void opt_print(const kbdui_options *o) {
	printf("base=%d box=%d first=%d switch=%d linefeed=%d predict=%d dict=%d symbols=%d learn=%d dot=%d bars=%d "
		   "wrap=%d right=%d repeat=%d refuse=%d secret=%d cancel=%s limit=%u rows=%u", o->base, o->box, o->first,
		   o->board_switch, o->linefeed, o->predict, o->dictionary, o->symbols, o->learn, o->dot, o->separators,
		   o->wrap, o->space_by_right, o->repeat_typing, o->refuse_past_limit, o->secret, o->cancel ? o->cancel : "-",
		   o->limit, o->rows);
}

// "OPTIONS CONFIG" of options o (the effective ones), or "error R".
static int opt_report(const kbdui_options *o) {
	kbdui_options e;
	ku_config c;
	int r = kbdui_options_effective(o, &e);

	if (r != KBDUI_OK || (r = ku_config_of(o, &c)) != KBDUI_OK) {
		printf("error %d\n", r);
		return 1;
	}
	opt_print(&e);
	printf(" parts=%x boards=%x saved=%d digits=%d\n", (unsigned) c.parts, (unsigned) c.boards, c.first_saved,
		   c.digits);
	return 0;
}

int main(int argc, char **argv) {
	static const char *const states[KU_STATES] = { "normal", "focus_in", "focus_out", "roll_over", "pushed",
		"toggle_on", "toggle_off", "on_focus_in", "on_focus_out", "on_normal", "on_pushed", "on_focus_out_off",
		"fade_in", "fade_out", "off" };
	static const char *const inputs[KU_INPUTS] = { "press", "in", "out", "finished", "close", "on", "off",
		"release", "show", "hide" };
	static const char *const machines[KU_MACHINES] = { "button", "toggle", "shift_caps", "arrow" };
	kbdui_art art;
	kbd_learned learned;
	kbd_dict empty;                    // a word list with no words: "has one" for the dialog
	kbd_lexicon lex[KBDUI_DICTS];
	kbdui_dicts dicts;
	kbdui_memo memo;
	kbdui_setting next = { 0 };            // the next start's hint and controls
	const char *opts[OPTS_MAX];            // the opt: changes, made after each start's preset
	int nopts = 0;
	kbdui *ui;
	uint32_t now = 1000, holding = 0;   // holding: the buttons down:K keeps held
	kbdui_input pt = { 0 };             // the pointer, sent with every update as a remote does, until p:-
	size_t n;
	int i, t, first = 3;
	int appear = 0;                     // appear:1: a start leaves the keyboard APPEARING

	if (argc < 2)
		return 2;
	if (!strcmp(argv[1], "user") && argc >= 5)
		return user(argc, argv);
	if (!strcmp(argv[1], "presets")) {
		kbdui_options o;

		for (t = 0; t < KBDUI_PRESETS; ++t) {
			kbdui_preset_options((kbdui_preset) t, &o);
			printf("preset %s %s ", kbdui_preset_name((kbdui_preset) t),
				   *kbdui_preset_menu((kbdui_preset) t) ? kbdui_preset_menu((kbdui_preset) t) : "-");
			opt_report(&o);
		}
		// An unknown preset is refused, and has no name.
		return kbdui_preset_options(KBDUI_PRESETS, &o) == KBDUI_E_UNSUPPORTED && !*kbdui_preset_name(KBDUI_PRESETS) ?
			0 : 1;
	}
	if (!strcmp(argv[1], "options") && argc >= 3) {
		kbdui_options o;

		if (kbdui_preset_options((kbdui_preset) atoi(argv[2]), &o) != KBDUI_OK)
			return 2;
		for (i = 3; i < argc; ++i)
			if (opt_set(&o, argv[i]))
				return 2;
		printf("options ");
		opt_report(&o);   // a refusal is an answer too: "options error R"
		return 0;
	}
	if (!strcmp(argv[1], "width") && argc >= 4) {
		uint8_t *d = slurp(argv[2], &n);
		float size = (float) atof(argv[3]);
		wf_font f;

		if (!d || wf_font_open(&f, d, n) != WF_OK || !f.width)
			return 3;
		for (i = 4; i < argc; ++i) {
			const char *s = argv[i];
			size_t len = strlen(s);
			float w = 0;
			uint32_t cp;
			int k;

			while (len && (k = kbd_utf8_get(s, len, &cp)) > 0) {
				wf_glyph_width gw;

				if (wf_font_width(&f, wf_font_glyph(&f, cp, NULL), &gw) == 0)
					w += gw.advance * size / f.width;
				s += k;
				len -= (size_t) k;
			}
			printf("width %s %.1f\n", argv[i], w);
		}
		free(d);
		return 0;
	}
	if (!strcmp(argv[1], "wrap") && (argc == 6 || argc == 9)) {
		// wrap WIDTH WRAP MASK TEXT [FONT FONT_W CHAR_SPACE]: ku_wrap_rows on TEXT (%HH a byte), every code point
		// CHAR_W wide or in FONT at FONT_W (the pane's font size across) with that spacing; MASK a code point,
		// 0 for none: "rows N" then "row START END BRK" for each (BRK end, lf or wrap)
		static const char *const brk[] = { "end", "lf", "wrap" };
		static ku_row rows[KU_ROWS_MAX];
		static char text[KU_TEXT_BYTES + 1];
		wrap_metrics m;
		wf_font f;
		uint8_t *d = NULL;
		int nr;

		memset(&m, 0, sizeof(m));
		if (argc == 9) {
			if (!(d = slurp(argv[6], &n)) || wf_font_open(&f, d, n) != WF_OK || !f.width)
				return 3;
			m.f = &f;
			m.p.p.kind = WF_TXT;
			m.p.p.font_size[0] = (float) atof(argv[7]);
			m.p.p.char_space = (float) atof(argv[8]);
		}
		unescape(argv[5], text, sizeof(text));
		nr = ku_wrap_rows(text, strlen(text), (uint32_t) strtoul(argv[4], NULL, 0), (float) atof(argv[2]),
		                  atoi(argv[3]), wrap_advance, &m, rows, KU_ROWS_MAX);
		printf("rows %d\n", nr);
		for (i = 0; i < nr && i < KU_ROWS_MAX; ++i)
			printf("row %u %u %s\n", rows[i].start, rows[i].end, brk[rows[i].brk]);
		free(d);
		return 0;
	}
	if (!strcmp(argv[1], "kinds")) {
		for (t = 0; t < KU_KINDS; ++t)
			for (i = 0; i < KU_STATES; ++i) {
				const char *f = ku_state_file(t, (ku_state) i);

				printf("%s %s %s %s\n", ku_kinds[t].name, states[i], f ? f : "-", machines[ku_kinds[t].machine]);
			}
		return 0;
	}
	if (!strcmp(argv[1], "table")) {
		// table: every cell of ku_next, a line per machine and state: "MACHINE STATE" and each input's next state
		// ("-" none, "+" before a KU_KEEP one)
		int m, in, to;

		for (m = 0; m < KU_MACHINES; ++m)
			for (t = 0; t < KU_STATES; ++t) {
				printf("%s %s", machines[m], states[t]);
				for (in = 0; in < KU_INPUTS; ++in) {
					to = ku_next((ku_machine) m, (ku_state) t, (ku_input) in);
					printf(" %s%s", to != KU_STATES && (to & KU_KEEP) ? "+" : "",
						   to == KU_STATES ? "-" : states[to & ~KU_KEEP]);
				}
				printf("\n");
			}
		return 0;
	}
	if (!strcmp(argv[1], "seq") && argc >= 3) {
		// seq KIND INPUT...: the states ku_next takes a pane of the kind through from NORMAL, one an input
		// (as if every state had its file: a FINISHED comes only as an input). A KU_KEEP cell (only the state
		// changes, the animation goes on) prints its state with a "+" before it.
		int k, st = KU_ST_NORMAL;

		for (k = 0; k < KU_KINDS && strcmp(ku_kinds[k].name, argv[2]); ++k)
			;
		if (k == KU_KINDS)
			return 2;
		for (i = 3; i < argc; ++i) {
			int in, to;

			for (in = 0; in < KU_INPUTS && strcmp(inputs[in], argv[i]); ++in)
				;
			if (in == KU_INPUTS)
				return 2;
			to = ku_next(ku_kinds[k].machine, (ku_state) st, (ku_input) in);
			if (to != KU_STATES)
				st = to & ~KU_KEEP;
			printf("%s%s%s", i > 3 ? " " : "", to != KU_STATES && (to & KU_KEEP) ? "+" : "",
				   to == KU_STATES ? "-" : states[st]);
		}
		printf("\n");
		return 0;
	}
	if (!strcmp(argv[1], "pages") && argc == 5) {
		// pages AREA MARGIN W,W,...: the strip's line rule on those widths, for each base: "base B next N prev P
		// line BEGIN END WHOLE" (ku_strip_next_page, ku_strip_prev_page, ku_strip_lay at rest)
		float w[KBD_CANDIDATES], area = (float) atof(argv[2]), margin = (float) atof(argv[3]);
		const char *at = argv[4];
		int n = 0, b;

		while (*at && n < KBD_CANDIDATES) {
			w[n++] = (float) atof(at);
			at = strchr(at, ',') ? strchr(at, ',') + 1 : at + strlen(at);
		}
		for (b = 0; b < n; ++b) {
			ku_strip_line line;

			ku_strip_lay(w, n, b, 0, area, margin, &line);
			printf("base %d next %d prev %d line %d %d %d\n", b, ku_strip_next_page(w, n, b, area, margin),
				   ku_strip_prev_page(w, n, b, area, margin), line.begin, line.end, line.whole);
		}
		return 0;
	}
	if (strcmp(argv[1], "run") || argc < 3)
		return 2;
	memset(&art, 0, sizeof(art));
	if (!(art.arc_data = slurp(argv[2], &n)) || wf_u8_open(&art.arc, art.arc_data, n) != WF_OK) {
		printf("error open\n");
		return 1;
	}
	art.caret = fake_caret;
	art.aspect = LG_ASPECT_4X3;
	if (argc > first && !strcmp(argv[first], "aspect:16x9")) {
		art.aspect = LG_ASPECT_16X9;
		++first;
	}
	if (!(ui = kbdui_new(&art))) {
		printf("error new\n");
		return 1;
	}
	kbd_learned_init(&learned);
	kbd_learn(&learned, "the");
	kbd_learn(&learned, "then");
	kbd_learn(&learned, "there");
	kbd_learn(&learned, "they");
	memset(&empty, 0, sizeof(empty));
	memset(lex, 0, sizeof(lex));
	memset(&dicts, 0, sizeof(dicts));
	for (t = 0; t < KBDUI_DICTS; ++t) {
		lex[t].learned = &learned;
		dicts.lex[t] = &lex[t];
	}
	kbdui_memo_default(&memo);
	for (i = first; i < argc; ++i) {
		const char *a = argv[i];
		kbdui_input in = { 0 };
		int r = 0;

		in.pointer = pt.pointer;
		in.x = pt.x;
		in.y = pt.y;

		if (!strncmp(a, "dicts:", 6)) {
			unsigned group, mask;

			if (sscanf(a + 6, "%u:%u:%d", &group, &mask, &memo.dictionary) != 3) {
				printf("error token %s\n", a);
				return 2;
			}
			dicts.group = (kbdui_group) group;
			dicts.first = group == KBDUI_GROUP_EU ? KBDUI_DICT_EU_ENGLISH : KBDUI_DICT_US_ENGLISH;
			for (t = 0; t < KBDUI_DICTS; ++t)
				lex[t].dict = mask & (1u << t) ? &empty : NULL;
			continue;
		} else if (!strncmp(a, "hint:", 5)) {
			next.hint = a + 5;
			continue;
		} else if (!strncmp(a, "controls:", 9)) {
			next.controls = (kbdui_controls) atoi(a + 9);
			continue;
		} else if (!strncmp(a, "appear:", 7)) {
			appear = atoi(a + 7);
			continue;
		} else if (!strncmp(a, "opt:", 4)) {
			kbdui_options probe;

			if (!a[4]) {
				nopts = 0;
				continue;
			}
			if (nopts == OPTS_MAX || opt_set(&probe, a + 4)) {
				printf("error token %s\n", a);
				return 2;
			}
			opts[nopts++] = a + 4;
			continue;
		} else if (!strcmp(a, "memo:get")) {
			kbdui_memo_get(ui, &memo);
			continue;
		} else if (!strncmp(a, "memo:", 5)) {
			int board;

			if (sscanf(a + 5, "%d:%d:%d:%d:%d", &memo.dictionary, &memo.predict, &memo.page, &board, &memo.mode) != 5) {
				printf("error token %s\n", a);
				return 2;
			}
			memo.board = (kbd_board) board;
			continue;
		} else if (!strcmp(a, "memo")) {
			kbdui_memo m;

			kbdui_memo_get(ui, &m);
			printf("memo %d %d %d %d %d\n", m.dictionary, m.predict, m.page, m.board, m.mode);
			continue;
		} else if (!strncmp(a, "pack:", 5)) {
			uint8_t bytes[16], packed[KBDUI_MEMO_BYTES];
			unsigned b;
			size_t nb = 0;
			kbdui_memo m;

			for (const char *h = a + 5; h[0] && h[1] && nb < sizeof(bytes) && sscanf(h, "%2x", &b) == 1; h += 2)
				bytes[nb++] = (uint8_t) b;
			r = kbdui_memo_unpack(&m, bytes, nb);
			printf("unpack %d %d %d %d %d %d\n", r, m.dictionary, m.predict, m.page, m.board, m.mode);
			kbdui_memo_pack(&m, packed);
			printf("pack ");
			for (t = 0; t < KBDUI_MEMO_BYTES; ++t)
				printf("%02x", packed[t]);
			printf("\n");
			continue;
		} else if (!strcmp(a, "hint")) {
			printf("hint \"%s\"\n", kbdui_hint(ui));
			continue;
		} else if (!strcmp(a, "options")) {
			kbdui_options o;

			kbdui_options_get(ui, &o);
			printf("options ");
			opt_print(&o);
			printf("\n");
			continue;
		} else if (!strcmp(a, "learned")) {
			printf("learned %d\n", learned.count);
			continue;
		} else if (!strncmp(a, "start:", 6) || !strncmp(a, "preset:", 7)) {
			// start:T[:LIMIT[:INITIAL]] or preset:P[:INITIAL]
			kbdui_setting s = next;
			const char *at = strchr(a, ':') + 1, *limit = strchr(at, ':'), *initial = NULL;

			s.initial = "";
			s.dicts = &dicts;
			s.memo = &memo;
			s.learned = &learned;
			if (kbdui_preset_set(&s, (kbdui_preset) atoi(at)))
				printf("preset unknown\n");   // s.opt left as it was: the text base, no options
			for (t = 0; t < nopts; ++t)
				opt_set(&s.opt, opts[t]);
			if (a[0] == 'p') {
				initial = limit;
			} else {
				if (limit && limit[1] && limit[1] != ':')
					s.opt.limit = (unsigned) atoi(limit + 1);
				initial = limit ? strchr(limit + 1, ':') : NULL;
			}
			if (initial) {
				// %HH is byte HH, so a test can give UTF-8 whatever the console's code page does to argv.
				static char text[512];
				size_t n = 0;
				unsigned hex;

				for (++initial; *initial && n + 1 < sizeof(text); ++initial)
					if (*initial == '%' && sscanf(initial + 1, "%2x", &hex) == 1 && initial[1] && initial[2]) {
						text[n++] = (char) hex;
						initial += 2;
					} else {
						text[n++] = *initial;
					}
				text[n] = 0;
				s.initial = text;
			}
			// The caption from a buffer of the caller's that is gone after the start (kbdui copies it).
			static char caption[96];
			if (s.opt.cancel) {
				snprintf(caption, sizeof(caption), "%s", s.opt.cancel);
				s.opt.cancel = caption;
			}
			r = kbdui_start(ui, &s, now);
			memset(caption, '#', sizeof(caption) - 1);
			caption[sizeof(caption) - 1] = 0;
			fb_drain(ui);
			printf("start %d\n", r);
			if (!r && !appear) {
				// The appear (500 ms, no input) run through with one update and nothing pressed or pointed:
				// the keyboard is VISIBLE for the next token.
				now += 500;
				kbdui_update(ui, NULL, now);
				fb_drain(ui);
			}
		} else if (!strncmp(a, "suspend:", 8)) {
			kbdui_suspend(ui, atoi(a + 8));
			printf("suspended %d\n", kbdui_suspended(ui));
		} else if (!strcmp(a, "resume")) {
			kbdui_resume(ui);
			printf("suspended %d\n", kbdui_suspended(ui));
		} else if (!strncmp(a, "advance:", 8)) {
			// advance:fake (CHAR_W a code point) or advance:FONT (lytgx's lg_text_advance in that font): the
			// text box's word wrap measures with it from the next update on (before it: none, no wrap)
			static wf_font font;
			static uint8_t *font_data;

			if (!strcmp(a + 8, "fake")) {
				art.advance = fake_advance;
			} else if ((font_data = slurp(a + 8, &n)) && wf_font_open(&font, font_data, n) == WF_OK && font.width) {
				art.advance = font_advance;
				art.caret_ctx = &font;
			} else {
				printf("error token %s\n", a);
				return 2;
			}
			continue;
		} else if (!strcmp(a, "nocaret")) {
			art.caret = NULL;   // an app's art without the caret's metric: the big box still fits by the advance
			continue;
		} else if (!strncmp(a, "advance2:", 9)) {
			// advance2:FONT: the letter font (kbdui_art.font2) the letter boxes measure with, lytgx's
			// lg_text_advance in FONT (after an advance: that sets the art's advance)
			static wf_font font2;
			static uint8_t *font2_data;

			if (!(font2_data = slurp(a + 9, &n)) || wf_font_open(&font2, font2_data, n) != WF_OK || !font2.width) {
				printf("error token %s\n", a);
				return 2;
			}
			art.font2 = (lg_font *) &font2;   // opaque on the host: kbdui only hands it to caret and advance
			continue;
		} else if (!strcmp(a, "rows")) {
			// the text box's rows at the last sync: "rows N S-E:BRK ..." (BRK e, l or w), "rows 0" without wrap
			printf("rows %d", ui->box.nrows);
			for (t = 0; t < ui->box.nrows; ++t)
				printf(" %u-%u:%c", ui->box.rows[t].start, ui->box.rows[t].end, "elw"[ui->box.rows[t].brk]);
			printf(" caret %d\n", ui->box.caret);
			continue;
		} else if (!strncmp(a, "text:", 5) && strchr(a + 5, ':')) {
			lg_layout *l = ku_layout(ui, atoi(a + 5));
			lg_pane *p = l ? lg_find(l, strchr(a + 5, ':') + 1) : NULL;
			const char *s = p && p->text ? p->text : "";

			printf("text %s \"", strchr(a + 5, ':') + 1);
			for (; *s; ++s)   // a line feed as \n: one line a token
				printf(*s == '\n' ? "\\n" : "%c", *s);
			printf("\"\n");
			continue;
		} else if (!strncmp(a, "shown:", 6) && strchr(a + 6, ':')) {
			lg_layout *l = ku_layout(ui, atoi(a + 6));
			lg_pane *p = l ? lg_find(l, strchr(a + 6, ':') + 1) : NULL;

			printf("shown %s %s\n", strchr(a + 6, ':') + 1, p ? (p->hide ? "0" : "1") : "-");
			continue;
		} else if (!strncmp(a, "st:", 3) && strchr(a + 3, ':')) {
			lg_layout *l = ku_layout(ui, atoi(a + 3));
			const char *pane = strchr(a + 3, ':') + 1;

			printf("st %s %s\n", pane, l ? states[ku_pane_state(&ui->pl, l, pane)] : "-");
			continue;
		} else if (!strcmp(a, "scene")) {
			printf("scene %d\n", kbdui_scene(ui, scene_item, NULL));
			continue;
		} else if (!strcmp(a, "strip")) {
			kbdui_strip_info s;

			if (kbdui_strip(ui, &s))
				printf("strip -\n");
			else
				printf("strip count %d first %d last %d whole %d left %d right %d scrolling %d offset %.2f\n", s.count,
					   s.first, s.last, s.whole, s.left, s.right, s.scrolling, s.offset);
			continue;
		} else if (!strcmp(a, "box")) {
			kbdui_textbox_info b;

			if (kbdui_textbox(ui, &b))
				printf("box -\n");
			else
				printf("box rows %d held %d first %d caret %d scroll %.2f scrolling %d up %d down %d\n", b.rows, b.held,
					   b.first, b.caret_row, b.scroll, b.scrolling, b.up, b.down);
			continue;
		} else if (!strncmp(a, "cands:", 6)) {
			// The keyboard's candidates replaced (the strip finds the new list on the next update).
			kbd *k = &ui->k;
			const char *at = a + 6;

			for (k->cands = 0; *at && k->cands < KBD_CANDIDATES; ++k->cands) {
				const char *end = strchr(at, ',');
				size_t len = end ? (size_t) (end - at) : strlen(at);

				snprintf(k->cand[k->cands].word, sizeof(k->cand[0].word), "%.*s", (int) len, at);
				at += len + (end != NULL);
			}
			k->choice = 0;
			continue;
		} else if (!strncmp(a, "hold:", 5)) {
			// A held (not pressed) for MS, one update a frame (1/60 s): "hold FRAMES starts F,F,..." where F
			// counts the frames from the hold's first at which a strip scroll or a text box scroll started.
			int frames = atoi(a + 5) * 60 / 1000, f, starts = 0;
			uint32_t t = now;

			printf("hold %d starts ", frames);
			for (f = 0; f < frames; ++f) {
				kbdui_strip_info before, after;
				kbdui_textbox_info box_before, box_after;
				int box;

				QUIET(box = !kbdui_textbox(ui, &box_before); kbdui_strip(ui, &before));
				in.held = KBDUI_IN_A | holding;
				now = t + (uint32_t) (f * 1000 / 60);
				kbdui_update(ui, &in, now);
				fb_drain(ui);
				QUIET(kbdui_strip(ui, &after);
					  box = box && !kbdui_textbox(ui, &box_after) && box_after.scrolling && !box_before.scrolling);
				if ((after.scrolling && (!before.scrolling || after.offset == 0)) || box)
					printf("%s%d", starts++ ? "," : "", f);
			}
			printf("%s\n", starts ? "" : "-");
			now += 20;
			r = 0;
		} else if (!strcmp(a, "nav")) {
			nav(ui);
			continue;
		} else if (!strcmp(a, "count")) {
			printf("count updates %lu find %lu relayout %lu refresh %lu wrap %lu alloc %lu\n", ku_count.update,
				   lg_count.find, lg_count.relayout, ku_count.refresh, ku_count.wrap, lg_count.text_alloc);
			memset(&lg_count, 0, sizeof(lg_count));
			memset(&ku_count, 0, sizeof(ku_count));
			continue;
		} else if (!strcmp(a, "fb")) {
			printf("fb%s\n", fb_seen[0] ? fb_seen : " -");
			fb_seen[0] = 0;
			continue;
		} else if (!strcmp(a, "rumbles")) {
			printf("rumbles %d\n", rumbles_seen);
			rumbles_seen = 0;
			continue;
		} else if (!strcmp(a, "close")) {
			kbdui_close(ui, 0);
			fb_drain(ui);
		} else if (!strcmp(a, "stop")) {
			kbdui_stop(ui);
		} else {
			uint32_t bit = button_bit(!strncmp(a, "down:", 5) || !strncmp(a, "up:", 3) ? strchr(a, ':') + 1 : a);

			if (!strncmp(a, "wait:", 5)) {
				now += (uint32_t) atoi(a + 5);
			} else if (!strcmp(a, "p:-")) {
				in.pointer = pt.pointer = 0;   // lost: the remote turned away
			} else if (!strncmp(a, "p:", 2)) {
				pt.pointer = 1;
				pt.x = (float) atof(a + 2);
				pt.y = (float) atof(strchr(a + 2, ':') + 1);
				in = pt;
			} else if (!bit) {
				printf("error token %s\n", a);
				return 2;
			} else if (a[0] == 'u' && a[1] == 'p') {
				holding &= ~bit;
			} else {
				in.down = in.held = bit;   // a press: down and held this frame
				if (!strncmp(a, "down:", 5))
					holding |= bit;
			}
			in.held |= holding;
			r = kbdui_update(ui, &in, now);
			fb_drain(ui);
			now += 20;   // a frame and a bit: the next token is a later frame
		}
		printf("%s -> %d ", a, r);
		QUIET(print_state(ui));
	}
	kbdui_free(ui);
	free(art.arc_data);
	return 0;
}
