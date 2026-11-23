// The keyboard test: HOME > HBC > Keyboard test. sdk/kbd's core (kbd.h) on
// HBC's own buttons, to try what the keyboard does before its renderer with
// the Wii Menu's art exists: the US boards, shift and caps lock, the phone
// pad by multi-tap or T9, and the candidate bar, with the Wii's own
// dictionaries when HOME > HBC > Save Wii Menu art put them on the card.
//
// The pointer and A press a key; the D-pad moves between keys. B is
// backspace, + shift, - the next candidate (T9), 1 goes back. The words
// typed are learned in sd:/wiimenu/keyboard/learned.txt.

#include <stdio.h>
#include <string.h>
#include <malloc.h>
#include <stdlib.h>

#include <ogcsys.h>
#include <ogc/lwp_watchdog.h>

#include "../config.h"
#include "../../../sdk/kbd/kbd.h"
#include "../../../sdk/wiifmt/wiifmt.h"
#include "controls.h"
#include "theme.h"
#include "font.h"
#include "widgets.h"
#include "view.h"
#include "dialogs.h"
#include "loader.h"
#include "panic.h"
#include "kbdtest.h"

#define DICT_DIR "sd:/wiimenu/keyboard/dict"
#define LEARNED_PATH "sd:/wiimenu/keyboard/learned.txt"
#define MAX_ARC (4 * 1024 * 1024)

#define KT_GAP 4
#define KT_MARGIN 24
#define KT_KEY_H 34
#define KT_CANDS KBD_CANDIDATES
#define KT_KEYS 50                  // the most a board has (QWERTY)
#define KT_FNS 12

// The view's widgets.
#define KT_HINT 0
#define KT_TEXT 1
#define KT_STATUS 2
#define KT_CAND 3
#define KT_KEY (KT_CAND + KT_CANDS)
#define KT_FN (KT_KEY + KT_KEYS)
#define KT_WIDGETS (KT_FN + KT_FNS)

#define KT_Y_TEXT 56
#define KT_Y_STATUS 92
#define KT_Y_CAND 124
#define KT_Y_KEYS 172
#define KT_Y_FN 410

// The row below the keys: what each button does.
static const struct {
	const char *caption;
	kbd_action act;
} fns[KT_FNS] = {
	{ "Shift", KBD_SHIFT }, { "Caps", KBD_CAPS }, { "abc", KBD_TO_QWERTY }, { "#+=", KBD_TO_SYMBOLS },
	{ "Phone", KBD_TO_PHONE }, { "T9", KBD_PREDICT }, { "Next", KBD_NEXT_WORD }, { "<", KBD_LEFT },
	{ ">", KBD_RIGHT }, { "Space", KBD_SPACE }, { "Del", KBD_BACKSPACE }, { "Done", KBD_ACCEPT },
};

// What the keyboard reads, kept for as long as the test is open.
static struct {
	u8 *words_arc, *extra_arc;
	kbd_dict dict;
	kbd_words extra;
	kbd_learned learned;
	kbd_lexicon lex;
	char dict_name[24];
	char text[512];
	kbd k;
} *kt;

// The board's buttons, sized to fit: the keys, the candidates and the
// bottom row, from the theme's tiny button.
static gfx_entity key_e, key_f, cand_e, cand_f, fn_e, fn_f;

static volatile bool open_now, ask;

void kbdtest_ask(void) {
	ask = true;
}

bool kbdtest_asked(void) {
	bool r = ask;

	ask = false;
	return r;
}

// ---- The dictionaries ----

// The whole of a file on the card (memalign'd), or NULL.
static u8 *load(const char *path, size_t max, size_t *size) {
	FILE *f = fopen(path, "rb");
	u8 *d = NULL;
	long n;

	if (!f)
		return NULL;
	if (!fseek(f, 0, SEEK_END) && (n = ftell(f)) > 0 && (size_t) n <= max && !fseek(f, 0, SEEK_SET) &&
			(d = memalign(32, (n + 31) & ~31)) && fread(d, 1, n, f) == (size_t) n) {
		*size = n;
	} else {
		free(d);
		d = NULL;
	}
	fclose(f);
	return d;
}

// The file `name` in the U8 archive DICT_DIR/arc: the archive (keep it while
// the file is used) and where the file is in it.
static u8 *from_arc(const char *arc, const char *name, const u8 **file, size_t *file_size) {
	char path[64];
	size_t size;
	uint32_t n;
	wf_u8 a;
	u8 *d;

	snprintf(path, sizeof(path), DICT_DIR "/%s", arc);
	if (!(d = load(path, MAX_ARC, &size)))
		return NULL;
	if (wf_u8_open(&a, d, size) != WF_OK || wf_u8_find(&a, name, file, &n) != WF_OK) {
		free(d);
		return NULL;
	}
	*file_size = n;
	return d;
}

// The dictionary of the Wii's language: the console's region's set first,
// then the other's (English: ENAM in the NA set, ENUK in the EU one).
static void load_dictionaries(void) {
	static const char *const names[][2] = {
		[CONF_LANG_ENGLISH] = { "ENAM", "ENUK" }, [CONF_LANG_GERMAN] = { NULL, "DE" },
		[CONF_LANG_FRENCH] = { "FRCA", "FREU" }, [CONF_LANG_SPANISH] = { "ESSA", "ESEU" },
		[CONF_LANG_ITALIAN] = { NULL, "IT" }, [CONF_LANG_DUTCH] = { NULL, "NL" },
	};
	static const char *const sets[2] = { "NA", "EU" };
	s32 lang = CONF_GetLanguage();
	int first = CONF_GetRegion() == CONF_REGION_EU, i;

	if (lang < 0 || lang >= (s32) (sizeof(names) / sizeof(names[0])) || (!names[lang][0] && !names[lang][1]))
		lang = CONF_LANG_ENGLISH;
	for (i = 0; i < 2 && !kt->words_arc; ++i) {
		int set = (first + i) % 2;
		const char *lng = names[lang][set];
		char arc[32], name[32];
		const u8 *file;
		size_t size;

		if (!lng)
			continue;
		snprintf(arc, sizeof(arc), "eZTSystem%s.arc", sets[set]);
		snprintf(name, sizeof(name), "eZTSystem%s.zsd", lng);
		kt->words_arc = from_arc(arc, name, &file, &size);
		if (kt->words_arc && kbd_dict_open(&kt->dict, file, size) != KBD_OK) {
			free(kt->words_arc);
			kt->words_arc = NULL;
		}
		if (!kt->words_arc)
			continue;
		snprintf(kt->dict_name, sizeof(kt->dict_name), "%s", lng);
		kt->lex.dict = &kt->dict;
		// Nintendo's own words, from the same set.
		snprintf(arc, sizeof(arc), "eZTNintendo%s.arc", sets[set]);
		snprintf(name, sizeof(name), "eZTNintendo%s.znd", lng);
		kt->extra_arc = from_arc(arc, name, &file, &size);
		if (kt->extra_arc && kbd_words_open(&kt->extra, file, size) == KBD_OK) {
			kt->lex.extra[0] = &kt->extra;
			kt->lex.extras = 1;
		}
	}
}

// ---- The buttons ----

static void sized(gfx_entity *e, const gfx_entity *from, u16 w, u16 h) {
	*e = *from;
	e->w = w;
	e->h = h;
}

// A button drawn from entity e (focused: f), its caption centred.
static void button(widget *w, s16 x, s16 y, const gfx_entity *e, const gfx_entity *f, const char *caption) {
	widget_layer *l;
	int i, c;

	widget_button(w, x, y, 1, BTN_TINY, NULL);
	w->width = e->w;
	w->height = e->h;
	for (i = 0; i < 3; ++i) {
		gfx_queue_entry *q = &w->layers[i].gfx_entries[0];

		gfx_qe_entity(q, (gfx_entity *) (i == 2 ? f : e), 0, 0, q->entity.coords.z, q->entity.color);
	}
	l = &w->layers[3];
	free(l->gfx_entries);
	c = font_get_char_count(FONT_BUTTON, caption, e->w - 4);
	l->gfx_entry_count = c;
	l->gfx_entries = (gfx_queue_entry *) pmalloc((c ? c : 1) * sizeof(gfx_queue_entry));
	font_plot_string(&l->gfx_entries[0], c, FONT_BUTTON, caption, 2, e->h / 2, 1, e->w - 4, FA_CENTERED,
					 FA_EM_CENTERED);
}

static void label(view *v, int i, s16 y, const char *text, font_id font) {
	widget_free(&v->widgets[i]);
	widget_label(&v->widgets[i], KT_MARGIN, y, 1, text, view_width - 2 * KT_MARGIN, FA_LEFT, FA_ASCENDER, font);
}

// The caption of key i of the board shown.
static void key_caption(const kbd_key *key, char *s, size_t size) {
	uint16_t t[64];
	int n, j, at;

	if (key->phone >= 0) {
		// "2 abc": the digit, then the first letters it cycles through.
		at = snprintf(s, size, "%d ", key->phone);
		n = kbd_taps(&kt->lex, key->phone, kt->k.shift != KBD_CASE_LOWER, t, 64);
		for (j = 0; j < n && j < 4 && at + 4 < (int) size; ++j)
			if (t[j] != '0' + key->phone && t[j] != ' ')
				at += kbd_utf8_put(t[j], s + at);
		s[at] = 0;
	} else if (key->ch) {
		s[kbd_utf8_put(key->ch, s)] = 0;
	} else {
		snprintf(s, size, "%s", key->act == KBD_CASE ? "a/A" : key->act == KBD_TO_SYMBOLS ? "#+=" : "?");
	}
}

// The keys of the board shown, in rows: QWERTY 11, 10, 10, 10, 9;
// symbols 10, 10; the phone pad 3 a row, wider.
static void show_keys(view *v) {
	const kbd_key *keys;
	int n = kbd_board_keys(kt->k.board, kt->k.shift != KBD_CASE_LOWER, kt->k.page, &keys), i;
	int per_row = kt->k.board == KBD_PHONE ? 3 : kt->k.board == KBD_SYMBOLS ? 10 : 11;
	u16 kw = (view_width - 2 * KT_MARGIN - (per_row - 1) * KT_GAP) / per_row;
	static const int qwerty_rows[] = { 11, 10, 10, 10, 9 };

	if (kt->k.board == KBD_PHONE)
		kw = 140;
	sized(&key_e, theme_gfx[THEME_BUTTON_TINY], kw, KT_KEY_H);
	sized(&key_f, theme_gfx[THEME_BUTTON_TINY_FOCUS], kw, KT_KEY_H);
	for (i = 0; i < KT_KEYS; ++i)
		widget_free(&v->widgets[KT_KEY + i]);
	for (i = 0; i < n && i < KT_KEYS; ++i) {
		int row = 0, col = i, in_row = per_row;
		char cap[24];
		s16 x0;

		if (kt->k.board == KBD_QWERTY)
			for (row = 0; col >= qwerty_rows[row]; ++row)
				col -= qwerty_rows[row];
		else
			row = i / per_row, col = i % per_row;
		if (kt->k.board == KBD_QWERTY)
			in_row = qwerty_rows[row];
		x0 = (view_width - in_row * kw - (in_row - 1) * KT_GAP) / 2;
		key_caption(&keys[i], cap, sizeof(cap));
		button(&v->widgets[KT_KEY + i], x0 + col * (kw + KT_GAP), KT_Y_KEYS + row * (KT_KEY_H + KT_GAP),
			   &key_e, &key_f, cap);
	}
}

// The text with | at the cursor and [ ] around the span being formed; the
// end of it when it is long.
static void show_text(view *v) {
	char s[96];
	const kbd_text *t = &kt->k.text;
	size_t from = t->len > 60 ? t->len - 60 : 0, i;
	int at = 0;

	while (from && ((u8) t->buf[from] & 0xC0) == 0x80)
		++from;
	for (i = from; i <= t->len && at + 6 < (int) sizeof(s); ++i) {
		if (kt->k.composing && i == kt->k.compose)
			s[at++] = '[';
		if (kt->k.composing && i == t->cursor && i != kt->k.compose)
			s[at++] = ']';
		if (i == t->cursor)
			s[at++] = '|';
		if (i < t->len)
			s[at++] = t->buf[i] == '\n' ? ' ' : t->buf[i];
	}
	s[at] = 0;
	label(v, KT_TEXT, KT_Y_TEXT, s, FONT_LABEL);
}

static void show_status(view *v) {
	char s[128];

	snprintf(s, sizeof(s), "%s%s%s | dictionary: %s | learned words: %d",
			 kt->k.board == KBD_QWERTY ? "QWERTY" : kt->k.board == KBD_SYMBOLS ? "Symbols" : "Phone pad",
			 kt->k.board == KBD_PHONE ? (kt->k.predict ? " (T9)" : " (multi-tap)") : "",
			 kt->k.shift == KBD_CASE_UPPER ? ", caps" : kt->k.shift ? ", shift" : "",
			 kt->dict_name[0] ? kt->dict_name : "none (HOME > HBC > Save Wii Menu art)", kt->learned.count);
	label(v, KT_STATUS, KT_Y_STATUS, s, FONT_HINT);
}

static void show_candidates(view *v) {
	int i;

	for (i = 0; i < KT_CANDS; ++i) {
		widget *w = &v->widgets[KT_CAND + i];

		widget_free(w);
		if (i < kt->k.cands)
			button(w, KT_MARGIN + i * (cand_e.w + KT_GAP), KT_Y_CAND, &cand_e, &cand_f, kt->k.cand[i].word);
	}
}

static void show_all(view *v) {
	show_text(v);
	show_status(v);
	show_candidates(v);
	show_keys(v);
	if (v->focus >= 0 && v->widgets[v->focus].flags & WF_VISIBLE)
		widget_set_flag(&v->widgets[v->focus], WF_FOCUSED, true);
}

// The D-pad: the nearest visible button that way from the focused one.
static void move_focus(view *v, int dx, int dy) {
	const widget *from = v->focus >= 0 ? &v->widgets[v->focus] : NULL;
	f32 fx = from ? from->coords.x + from->width / 2 : view_width / 2;
	f32 fy = from ? from->coords.y + from->height / 2 : KT_Y_KEYS;
	f32 best = 1e9f;
	int i, pick = -1;

	for (i = KT_CAND; i < KT_WIDGETS; ++i) {
		const widget *w = &v->widgets[i];
		f32 x, y, along, across;

		if (i == v->focus || !(w->flags & WF_VISIBLE) || !(w->flags & WF_FOCUSABLE))
			continue;
		x = w->coords.x + w->width / 2 - fx;
		y = w->coords.y + w->height / 2 - fy;
		along = x * dx + y * dy;
		across = x * dy - y * dx;
		if (along <= 0)
			continue;
		if (along + 3 * (across < 0 ? -across : across) < best) {
			best = along + 3 * (across < 0 ? -across : across);
			pick = i;
		}
	}
	if (pick >= 0)
		view_set_focus(v, pick);
}

static u32 now_ms(void) {
	return (u32) ticks_to_millisecs(gettime());
}

// A on widget `at`.
static int press(int at) {
	u32 t = now_ms();

	if (at >= KT_CAND && at < KT_CAND + KT_CANDS)
		return kbd_pick(&kt->k, at - KT_CAND);
	if (at >= KT_KEY && at < KT_KEY + KT_KEYS)
		return kbd_press(&kt->k, at - KT_KEY, t);
	if (at >= KT_FN && at < KT_FN + KT_FNS) {
		kbd_action a = fns[at - KT_FN].act;

		// The symbols board's second page: #+= again.
		if (a == KBD_TO_SYMBOLS && kt->k.board == KBD_SYMBOLS)
			a = KBD_NEXT_PAGE;
		return kbd_do(&kt->k, a, t);
	}
	return KBD_EV_NONE;
}

void show_keyboard_test(void) {
	u16 fw = (view_width - 2 * KT_MARGIN - (KT_FNS - 1) * KT_GAP) / KT_FNS;
	u16 cw = (view_width - 2 * KT_MARGIN - (KT_CANDS - 1) * KT_GAP) / KT_CANDS;
	view *v;
	int i;

	kt = calloc(1, sizeof(*kt));
	if (!kt)
		return;
	load_dictionaries();
	kbd_learned_load_file(&kt->learned, LEARNED_PATH);
	kt->lex.learned = &kt->learned;
	kbd_init(&kt->k, kt->text, sizeof(kt->text), "", &kt->lex);
	kt->k.learned = &kt->learned;

	sized(&cand_e, theme_gfx[THEME_BUTTON_TINY], cw, KT_KEY_H);
	sized(&cand_f, theme_gfx[THEME_BUTTON_TINY_FOCUS], cw, KT_KEY_H);
	sized(&fn_e, theme_gfx[THEME_BUTTON_TINY], fw, KT_KEY_H);
	sized(&fn_f, theme_gfx[THEME_BUTTON_TINY_FOCUS], fw, KT_KEY_H);

	v = view_new(KT_WIDGETS, NULL, 0, 0, TEX_LAYER_DIALOGS, 0);
	label(v, KT_HINT, 20, "Keyboard test   A: press   B: delete   +: shift   -: next word   1: back",
		  FONT_HINT);
	for (i = 0; i < KT_FNS; ++i)
		button(&v->widgets[KT_FN + i], KT_MARGIN + i * (fw + KT_GAP), KT_Y_FN, &fn_e, &fn_f, fns[i].caption);
	show_all(v);
	view_show_logo(false);
	view_show_avatar(false);
	open_now = true;
	dialog_fade(v, true);
	view_set_focus(v, KT_KEY);

	while (true) {
		u32 bd, bh, bu;
		int ev = KBD_EV_NONE;

		view_plot(v, 0, &bd, &bh, &bu);
		loader_signal_threads();
		if ((bd & PADS_1) || main_exit_asked() || loader_handshaked())
			break;
		ev = kbd_tick(&kt->k, now_ms());
		if (bd & PADS_UP)
			move_focus(v, 0, -1);
		if (bd & PADS_DOWN)
			move_focus(v, 0, 1);
		if (bd & PADS_LEFT)
			move_focus(v, -1, 0);
		if (bd & PADS_RIGHT)
			move_focus(v, 1, 0);
		if (bd & PADS_B)
			ev = kbd_do(&kt->k, KBD_BACKSPACE, now_ms());
		if (bd & PADS_PLUS)
			ev = kbd_do(&kt->k, KBD_SHIFT, now_ms());
		if (bd & PADS_MINUS)
			ev = kbd_do(&kt->k, KBD_NEXT_WORD, now_ms());
		if (bd & PADS_A) {
			s8 at = v->focus >= 0 ? v->focus : view_widget_at_ir(v);

			if (at >= 0)
				ev = press(at);
		}
		if (ev == KBD_EV_OK || ev == KBD_EV_CANCEL)
			break;
		if (ev == KBD_EV_CHANGED)
			show_all(v);
	}

	kbd_learned_save_file(&kt->learned, LEARNED_PATH);
	dialog_fade(v, false);
	open_now = false;
	view_show_logo(true);
	view_show_avatar(true);
	view_free(v);
	free(kt->words_arc);
	free(kt->extra_arc);
	free(kt);
	kt = NULL;
}

// ---- Status for the PC ----

// s as a JSON string's contents (quotes, backslashes and controls escaped).
static int json_str(char *buf, int size, const char *s) {
	int n = 0;

	for (; *s && n + 7 < size; ++s) {
		u8 c = (u8) *s;

		if (c == '"' || c == '\\')
			n += snprintf(buf + n, size - n, "\\%c", c);
		else if (c < 0x20)
			n += snprintf(buf + n, size - n, "\\u%04x", c);
		else
			buf[n++] = c;
	}
	buf[n < size ? n : size - 1] = 0;
	return n;
}

int kbdtest_status_json(char *buf, int size) {
	int n, i;

	if (!open_now || !kt)
		return snprintf(buf, size, ",\"keyboard\":{\"open\":false}");
	n = snprintf(buf, size, ",\"keyboard\":{\"open\":true,\"board\":%d,\"shift\":%d,\"predict\":%d,"
				 "\"dictionary\":\"%s\",\"learned\":%d,\"cursor\":%u,\"text\":\"", kt->k.board, kt->k.shift,
				 kt->k.predict, kt->dict_name, kt->learned.count, (unsigned) kt->k.text.cursor);
	if (n < size)
		n += json_str(buf + n, size - n, kt->k.text.buf);
	if (n < size)
		n += snprintf(buf + n, size - n, "\",\"candidates\":[");
	for (i = 0; i < kt->k.cands && n < size; ++i) {
		n += snprintf(buf + n, size - n, "%s\"", i ? "," : "");
		if (n < size)
			n += json_str(buf + n, size - n, kt->k.cand[i].word);
		if (n < size)
			n += snprintf(buf + n, size - n, "\"");
	}
	if (n < size)
		n += snprintf(buf + n, size - n, "]}");
	return n < size ? n : size - 1;
}
