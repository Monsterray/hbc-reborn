// The keyboard test: HOME > HBC > Keyboard test. sdk/kbd's core (kbd.h) to
// try what the keyboard does: the US boards, shift and caps lock, the phone
// pad by multi-tap or T9, and the candidate bar, with the Wii's own
// dictionaries when HOME > HBC > Save Wii Menu art put them on the card.
//
// It looks like the Wii Menu's own software keyboard (the "wii" look: its
// layouts from sd:/wiimenu/keyboard/sofkeybd.ash, drawn by sdk/lytgx, in the
// system font sd:/wiimenu/font/wbf1.brfna) when both files are on the card,
// else it is HBC's own buttons (the "widgets" look). The status says which.
//
// The pointer and A press a key; the D-pad moves between keys. B is
// backspace, + shift (abc, Abc, ABC on the phone pad), - the next candidate
// (T9), 2 prediction on or off, 1 goes back. The words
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
#include "../../../sdk/lytgx/lytgx.h"
#include "controls.h"
#include "theme.h"
#include "font.h"
#include "widgets.h"
#include "view.h"
#include "dialogs.h"
#include "loader.h"
#include "panic.h"
#include "kbdtest.h"
#include "kbdtest_layout.h"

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

// ---- The Wii Menu's look ----
//
// The art is the Wii Menu's own software keyboard (sofkeybd.ash) drawn by
// sdk/lytgx under HBC's frame, with the system font. Both files must be on
// the card (HOME > HBC > Save Wii Menu art); without them the test keeps the
// widget look above.

#define ASH_PATH "sd:/wiimenu/keyboard/sofkeybd.ash"
#define FONT_PATH "sd:/wiimenu/font/wbf1.brfna"
#define MAX_ASH (8 * 1024 * 1024)
#define MAX_ASH_UNPACKED (24 * 1024 * 1024)
#define MAX_FONT (4 * 1024 * 1024)
#define WB_MAX 96
#define WB_CANDS 6
#define WL_W 608.0f
#define WL_H 456.0f

#define WA_MAX 24

enum { WB_KEY, WB_ACT, WB_CAND, WB_CASE, WB_CPAGE };

typedef struct {
	lg_pane *p;
	char name[28];
	lg_layout *l;
	int kind, arg;
} wbtn;

static struct {
	u8 *arc_data, *font_data;
	wf_u8 arc;
	lg_font *font;
	lg_layout bg, box, asc, cp, sgn, bar, prd;
	bool open[7];
	gfx_entity ent;
	gfx_queue_entry qe;
	wbtn b[WB_MAX];
	int n, focus, under;
	char focus_name[28];
	bool hl;
	lg_rect hl_rect;
	s32 last_px, last_py;
	// Running animations (the Wii Menu's BRLANs, played by the clock).
	struct {
		lg_anim *a;
		lg_layout *l;
		u32 t0;
		int frames;
		char only[28];
	} an[WA_MAX];
	int an_n, an_done, last_board, last_predict, cand_first, cand_n;
	char cand_w0[KBD_WORD_BYTES];   // the first candidate: a new list starts at page 1
	char an_focus[28];      // the pane whose Focus-IN ran last
	lg_layout *an_focus_l;
	bool an_focus_ok;       // ... and that animation exists (else the tint)
	const lg_pane *sgn_all;   // N_SGNkeytop_all: its alpha fades the dim
	int caret;                // the text box's cursor: code points into what it shows
} *wl;

static lg_layout *const_layouts(int i) {
	lg_layout *all[7];

	all[0] = &wl->bg;
	all[1] = &wl->box;
	all[2] = &wl->asc;
	all[3] = &wl->cp;
	all[4] = &wl->sgn;
	all[5] = &wl->bar;
	all[6] = &wl->prd;
	return all[i];
}

static const char *const wl_names[7] = { "fs_VK_bg_a", "fs_VK_textBox_a", "fs_VK_ascii_keytop_a",
	"fs_VK_cellPhone_a", "fs_signWindow_a", "fs_VK_toolbar_a", "fs_VK_predictInput_a" };

enum { AN_IN, AN_OUT, AN_PUSHED };

// The animation's file for a layout: NAME_Focus-IN (the symbols window's have SGN_).
static bool wl_anim_file(const lg_layout *l, int kind, char *out, size_t size) {
	static const char *const plain[3] = { "Focus-IN", "Focus-OUT", "Pushed" };
	static const char *const sgn[3] = { "SGN_Focus-IN", "SGN_Focus-OUT", "SGN_Pushed" };
	int i;

	for (i = 2; i < 6; ++i)
		if (const_layouts(i) == l)
			break;
	if (i >= 6)
		return false;
	snprintf(out, size, "%s_%s", wl_names[i], (i == 4 ? sgn : plain)[kind]);
	return true;
}

static void wl_anim_drop(int i) {
	lg_anim_free(wl->an[i].a);
	wl->an[i] = wl->an[--wl->an_n];
}

// Starts file `file` on layout l, for the one pane `only` (NULL: every entry),
// replacing a running one on the same pane; frame 0 shows at once. `entry`
// plays another pane's entries on it (the Wii Menu's templates). False if the
// file has nothing for the pane.
static bool wl_anim_start(lg_layout *l, const char *file, const char *only, const char *entry) {
	lg_anim *a;
	int i;

	for (i = 0; i < wl->an_n; ++i)
		if (wl->an[i].l == l && !strcmp(wl->an[i].only, only ? only : ""))
			wl_anim_drop(i--);
	if (wl->an_n >= WA_MAX)
		return false;
	a = entry ? lg_anim_bind_as(l, &wl->arc, file, entry, only) : lg_anim_bind(l, &wl->arc, file, only);
	if (!a)
		return false;
	i = wl->an_n++;
	wl->an[i].a = a;
	wl->an[i].l = l;
	wl->an[i].t0 = now_ms();
	wl->an[i].frames = lg_anim_frames(a);
	snprintf(wl->an[i].only, sizeof(wl->an[i].only), "%s", only ? only : "");
	lg_anim_frame(a, 0);
	return true;
}

// The pane's own entries, else its family's template: the files animate
// P_key_00, W_CPkey_00, W_ChngTag_00 and P_SGNkey_00 for every pane of the family.
static bool wl_pane_anim(lg_layout *l, int kind, const char *pane) {
	char file[48], tmpl[28];
	size_t n = strlen(pane);

	if (!wl_anim_file(l, kind, file, sizeof(file)))
		return false;
	if (wl_anim_start(l, file, pane, NULL))
		return true;
	snprintf(tmpl, sizeof(tmpl), "%s", pane);
	if (n >= 2 && pane[n - 1] >= '0' && pane[n - 1] <= '9' && pane[n - 2] >= '0' && pane[n - 2] <= '9') {
		tmpl[n - 2] = tmpl[n - 1] = '0';
	} else if (!strncmp(pane, "W_CPkey_", 8)) {
		snprintf(tmpl, sizeof(tmpl), "W_CPkey_00");
	} else if (!strncmp(pane, "P_SGNkey_", 9)) {
		snprintf(tmpl, sizeof(tmpl), "P_SGNkey_00");
	} else if (!strncmp(pane, "P_BT_", 5)) {
		snprintf(tmpl, sizeof(tmpl), "P_BT_cancel");
	} else if (!strncmp(pane, "P_kyChng_", 9)) {
		snprintf(tmpl, sizeof(tmpl), "P_kyChng_QWERTY");
	} else {
		return false;
	}
	return strcmp(tmpl, pane) && wl_anim_start(l, file, pane, tmpl);
}

// Every running animation to the frame the clock says; a finished one keeps its last values.
static void wl_anim_tick(u32 now) {
	int i;

	for (i = 0; i < wl->an_n; ++i) {
		float f = (now - wl->an[i].t0) * 0.06f;

		if (f >= wl->an[i].frames) {
			lg_anim_frame(wl->an[i].a, (float) wl->an[i].frames);
			++wl->an_done;
			wl_anim_drop(i--);
		} else {
			lg_anim_frame(wl->an[i].a, f);
		}
	}
}

static void wl_free(void) {
	int i;

	if (!wl)
		return;
	while (wl->an_n)
		wl_anim_drop(wl->an_n - 1);
	for (i = 0; i < 7; ++i)
		if (wl->open[i])
			lg_close(const_layouts(i));
	if (wl->font)
		lg_font_free(wl->font);
	free(wl->arc_data);
	free(wl->font_data);
	free(wl);
	wl = NULL;
}

// sofkeybd.ash unpacked into aligned memory, the font, and the layouts.
static bool wl_load(void) {
	size_t n, fn;
	uint32_t un = 0;
	u8 *raw = load(ASH_PATH, MAX_ASH, &n), *font;
	int i;

	if (!raw)
		return false;
	if (!(wl = calloc(1, sizeof(*wl)))) {
		free(raw);
		return false;
	}
	if (wf_packed(raw, n, &un) == WF_RAW) {
		wl->arc_data = raw;
		un = n;
	} else if (un > 0 && un <= MAX_ASH_UNPACKED && (wl->arc_data = memalign(32, (un + 31) & ~31u)) &&
			   wf_unpack(raw, n, wl->arc_data, un) > 0) {
		free(raw);
	} else {
		free(raw);
		wl_free();
		return false;
	}
	DCFlushRange(wl->arc_data, (un + 31) & ~31u);
	if (wf_u8_open(&wl->arc, wl->arc_data, un) != WF_OK || !(font = load(FONT_PATH, MAX_FONT, &fn))) {
		wl_free();
		return false;
	}
	wl->font_data = font;
	if (!(wl->font = lg_font_load(font, fn))) {
		wl_free();
		return false;
	}
	for (i = 0; i < 7; ++i) {
		if (lg_open(const_layouts(i), &wl->arc, wl_names[i], i == 4 || i == 6) != WF_OK) {
			wl_free();
			return false;
		}
		wl->open[i] = true;
	}
	// The phone pad's tabs inside the picture, the candidates in their slots;
	// the strip and its on/off button stand where the file's animations put them.
	kbdl_phone(&wl->cp);
	kbdl_strip(&wl->prd);
	kbdl_toolbar(&wl->bar);
	wl->focus = -1;
	wl->last_board = -1;
	wl->sgn_all = lg_find(&wl->sgn, "N_SGNkeytop_all");
	return true;
}

// The language the Wii writes on the prediction button: its two letters (EN, DE;
// the German Wii's QWERTY board shows DE), or three on the phone pad (Eng, as the
// file has it).
static const char *lang_code(bool three) {
	static const struct { const char *dict, *two, *three; } names[] = {
		{ "EN", "EN", "Eng" }, { "DE", "DE", "Deu" }, { "FR", "FR", "Fra" }, { "ES", "ES", "Esp" },
		{ "IT", "IT", "Ita" }, { "NL", "NL", "Nld" },
	};
	const char *d = kt->dict_name;
	size_t i;

	for (i = 0; i < sizeof(names) / sizeof(names[0]); ++i)
		if (!strncmp(d, names[i].dict, 2))
			return three ? names[i].three : names[i].two;
	return three ? "---" : "--";
}

// What the Wii writes on the button for the symbols board: the euro, e acute, alpha.
#define LABEL_OTHERS "\xE2\x82\xAC\xC3\xA9\xCE\xB1"

static void wl_add(lg_layout *l, const char *name, int kind, int arg) {
	wbtn *b;
	lg_pane *p = lg_find(l, name);

	if (!p || wl->n >= WB_MAX)
		return;
	b = &wl->b[wl->n++];
	b->p = p;
	b->l = l;
	b->kind = kind;
	b->arg = arg;
	snprintf(b->name, sizeof(b->name), "%s", name);
}

static void wl_addf(lg_layout *l, const char *fmt, int i, int kind, int arg) {
	char nm[28];

	snprintf(nm, sizeof(nm), fmt, i);
	wl_add(l, nm, kind, arg);
}

static void tint_name(lg_layout *l, const char *fmt, int i, u32 c) {
	char nm[28];

	snprintf(nm, sizeof(nm), fmt, i);
	lg_tint(l, nm, c);
}

static void text_name(lg_layout *l, const char *fmt, int i, const char *s) {
	char nm[28];

	snprintf(nm, sizeof(nm), fmt, i);
	lg_text(l, nm, s);
}

#define WL_ON 0x9CE0B8FFu     // the lit shift, caps and tab: green, as the Wii's
#define WL_CURSOR 0xC8203CFFu // the text cursor: the Wii draws a red bar
#define WL_FOCUS 0x8CC0FFFFu
#define WL_WORD 0x2A4A5CFFu   // the candidates (the file's text is white: the Wii colours it in code)

// What the text box shows: the end of the text; wl->caret is the cursor's place in it.
static void wl_text(char *s, size_t size) {
	const kbd_text *t = &kt->k.text;
	size_t from = t->len > 70 ? t->len - 70 : 0, i;
	size_t at = 0;
	int points = 0;

	wl->caret = -1;
	while (from && ((u8) t->buf[from] & 0xC0) == 0x80)
		++from;
	for (i = from; i <= t->len && at + 4 < size; ++i) {
		if (i == t->cursor)
			wl->caret = points;
		if (i < t->len) {
			s[at++] = t->buf[i];
			if (((u8) t->buf[i] & 0xC0) != 0x80)
				++points;
		}
	}
	s[at] = 0;
}

// The strip as the file's animations show it: at rest (prediction on), appearing
// or going away when the button is pressed. `rest`: no motion, as after a new board.
static void wl_prd_anim(bool rest) {
	const char *f = !kt->k.predict ? "fs_VK_predictInput_a_Predict_OFF"
		: rest ? "fs_VK_predictInput_a_normal" : "fs_VK_predictInput_a_predict_ON";

	if (wl_anim_start(&wl->prd, f, NULL, NULL) && rest && !kt->k.predict) {
		wl->an[wl->an_n - 1].t0 -= 1000;   // already played out: hidden
	}
	wl->last_predict = kt->k.predict;
}

// Every layout's overrides and the button table, for the board shown.
static void wl_sync(void) {
	const kbd_key *keys;
	char s[160], tmp[64];
	int board = kt->k.board, n, i, shown;
	const lg_pane *qp = lg_find(&wl->bar, "P_kyChng_QWERTY"), *cpp = lg_find(&wl->bar, "P_kyChng_CP");

	if (board != KBD_SYMBOLS)
		wl->under = board;
	shown = wl->under;
	for (i = 0; i < 7; ++i)
		lg_reset(const_layouts(i));
	wl->n = 0;
	wl->hl = false;
	if (board != wl->last_board) {
		// A new board: its keys start from rest, the symbols window fades in.
		while (wl->an_n)
			wl_anim_drop(wl->an_n - 1);
		for (i = 0; i < 7; ++i)
			lg_anim_clear(const_layouts(i));
		wl->an_focus[0] = 0;
		wl->last_board = board;
		if (board == KBD_SYMBOLS)
			wl_anim_start(&wl->sgn, "fs_signWindow_a_SGN_FADE-IN", NULL, NULL);
		wl_prd_anim(true);
	} else if (kt->k.predict != wl->last_predict) {
		wl_prd_anim(false);
	}

	// Text box.
	lg_hide(&wl->box, "N_txt_scrl", 1);
	lg_text(&wl->box, "T_title_text", "");
	wl_text(s, sizeof(s));
	lg_text(&wl->box, "T_2l_TextBox", s);

	n = kbd_board_keys((kbd_board) shown, kt->k.shift != KBD_CASE_LOWER, kt->k.page, &keys);

	if (shown == KBD_PHONE) {
		// The US/EU group of the Wii's pad: N_CP_onlyEU (the prediction button at
		// the bottom left, the symbols button at the bottom right) over keys 9 and
		// 11; the Japanese group (N_CP_onlyJP, the dakuten mark) is off.
		static const char *const hides[] = { "P_CPkey_dakuten", "N_CP_onlyJP", "N_CP_Bound_ALL",
			"W_CPkey_09", "W_CPkey_11" };
		// Our addition: tabs down the left. abc and ABC set the case, 123 opens the
		// symbols, Aa goes round abc, Abc, ABC. T9 is the prediction button.
		static const char *const tabs[4] = { "abc", "ABC", "123", "Aa" };

		for (i = 0; i < (int) (sizeof(hides) / sizeof(hides[0])); ++i)
			lg_hide(&wl->cp, hides[i], 1);
		for (i = 0; i < 12; ++i) {
			if (i == 9 || i == 11)
				continue;   // the Wii's own buttons stand there
			if (keys[i].phone >= 0 && keys[i].phone != 0) {
				uint16_t t[64];
				int c = kbd_taps(&kt->lex, keys[i].phone, kt->k.shift != KBD_CASE_LOWER, t, 64), j, at;

				at = snprintf(tmp, sizeof(tmp), "%d\n", keys[i].phone);
				// The key's own letters: the cycle up to its digit.
				for (j = 0; j < c && j < 6 && t[j] != (uint16_t) ('0' + keys[i].phone) && at + 4 < (int) sizeof(tmp); ++j)
					if (t[j] != ' ')
						at += kbd_utf8_put(t[j], tmp + at);
				tmp[at] = 0;
			} else if (keys[i].phone == 0) {
				snprintf(tmp, sizeof(tmp), "0\nspace");
			} else {
				tmp[0] = 0;
			}
			text_name(&wl->cp, "T_CPkey_%02d", i, tmp);
			if (keys[i].phone >= 0) {
				char nm[28];

				snprintf(nm, sizeof(nm), "T_CPkey_%02d", i);
				lg_text_scale(&wl->cp, nm, 0.56f);   // two lines in a key: the Wii shrinks them
			}
			wl_addf(&wl->cp, "W_CPkey_%02d", i, WB_KEY, i);
		}
		lg_text(&wl->cp, "T_othersBT_EU", LABEL_OTHERS);
		lg_text(&wl->cp, "N_prdc_EU_lang", lang_code(true));
		lg_hide(&wl->cp, kt->k.predict ? "N_prdc_EU_OFF" : "N_prdc_EU_ON", 1);
		wl_add(&wl->cp, "W_prdcModeBT_EU", WB_ACT, KBD_PREDICT);
		wl_add(&wl->cp, "W_othersBT_EU", WB_ACT, KBD_TO_SYMBOLS);
		wl_add(&wl->cp, "W_CPkey_DELETE", WB_ACT, KBD_BACKSPACE);
		wl_add(&wl->cp, "W_CPkey_LF", WB_ACT, KBD_ENTER);
		for (i = 0; i < 4; ++i) {
			text_name(&wl->cp, "T_ChngTag_%02d", i, tabs[i]);
			if (i == 0 || i == 1)
				wl_addf(&wl->cp, "W_ChngTag_%02d", i, WB_CASE, i == 0 ? KBD_CASE_LOWER : KBD_CASE_UPPER);
			else
				wl_addf(&wl->cp, "W_ChngTag_%02d", i, WB_ACT, i == 2 ? KBD_TO_SYMBOLS : KBD_CASE);
			if (i == 0 ? kt->k.shift == KBD_CASE_LOWER : i == 1 && kt->k.shift == KBD_CASE_UPPER)
				tint_name(&wl->cp, "W_ChngTag_%02d", i, WL_ON);
		}
	} else {
		static const char *const hides[] = { "N_KeyChange_JP", "N_VK_grid", "N_Gkey_kanaBtn",
			"N_modeSelect_all", "N_modeSelect_kr", "P_key_HENKAN", "N_Bound_ALL",
			"T_key_SHIFT", "T_key_CAPS" };

		for (i = 0; i < (int) (sizeof(hides) / sizeof(hides[0])); ++i)
			lg_hide(&wl->asc, hides[i], 1);
		for (i = 0; i < n; ++i) {
			tmp[kbd_utf8_put(keys[i].ch, tmp)] = 0;
			text_name(&wl->asc, "T_key_%02d", i, tmp);
		}
		lg_text(&wl->asc, "T_key_SPACE", "space");
		lg_text(&wl->asc, "T_USEU_Chng_sign", LABEL_OTHERS);
		lg_text(&wl->asc, "T_USEU_prdc_lang", lang_code(false));
		lg_hide(&wl->asc, kt->k.predict ? "P_prdc_OFF" : "P_prdc_ON", 1);
		if (kt->k.shift == KBD_CASE_INITIAL)
			lg_tint(&wl->asc, "P_key_SHIFT", WL_ON);
		if (kt->k.shift == KBD_CASE_UPPER)
			lg_tint(&wl->asc, "P_key_CAPS", WL_ON);
		if (board != KBD_SYMBOLS) {
			for (i = 0; i < n; ++i)
				wl_addf(&wl->asc, "P_key_%02d", i, WB_KEY, i);
			wl_add(&wl->asc, "P_key_DELETE", WB_ACT, KBD_BACKSPACE);
			wl_add(&wl->asc, "P_key_LF", WB_ACT, KBD_ENTER);
			wl_add(&wl->asc, "P_key_SHIFT", WB_ACT, KBD_SHIFT);
			wl_add(&wl->asc, "P_key_CAPS", WB_ACT, KBD_CAPS);
			wl_add(&wl->asc, "P_key_SPACE", WB_ACT, KBD_SPACE);
			wl_add(&wl->asc, "W_USEU_Chng_sign", WB_ACT, KBD_TO_SYMBOLS);
			wl_add(&wl->asc, "W_USEU_prdc_lang", WB_ACT, KBD_PREDICT);
		}
	}

	// The symbols window over the board.
	if (board == KBD_SYMBOLS) {
		lg_hide(&wl->sgn, "N_SGNkeyall_01", 1);
		lg_hide(&wl->sgn, "N_SGN_Bound_ALL", 1);
		n = kbd_board_keys(KBD_SYMBOLS, 0, kt->k.page, &keys);
		for (i = 0; i < n && i < 20; ++i) {
			tmp[kbd_utf8_put(keys[i].ch, tmp)] = 0;
			text_name(&wl->sgn, "T_SGNkey_%02d", i, tmp);
			wl_addf(&wl->sgn, "P_SGNkey_%02d", i, WB_KEY, i);
		}
		lg_text(&wl->sgn, "T_SGNkey_close", "Close");
		// The Wii's own thick arrows (U+E01A, U+E019); the font has no ◀ ▶.
		lg_text(&wl->sgn, "T_SGNkey_prev", "\xee\x80\x9a");
		lg_text(&wl->sgn, "T_SGNkey_next", "\xee\x80\x99");
		lg_text(&wl->sgn, "T_SGN_pageNumber", kt->k.page ? "2/2" : "1/2");
		wl_add(&wl->sgn, "P_SGNkey_close", WB_ACT, wl->under == KBD_PHONE ? KBD_TO_PHONE : KBD_TO_QWERTY);
		wl_add(&wl->sgn, "P_SGNkey_prev", WB_ACT, KBD_NEXT_PAGE);
		wl_add(&wl->sgn, "P_SGNkey_next", WB_ACT, KBD_NEXT_PAGE);
	}

	// The Wii's strip (fs_VK_predictInput_a), where its own animations put it: the
	// words four to a page in its text area, the scroll arrows turning pages, and
	// its on/off button beside it. The words are our addition (sdk/kbd).
	if (kt->k.cands != wl->cand_n || (kt->k.cands && strcmp(kt->k.cand[0].word, wl->cand_w0))) {
		wl->cand_first = 0;
		wl->cand_n = kt->k.cands;
		snprintf(wl->cand_w0, sizeof(wl->cand_w0), "%s", kt->k.cands ? kt->k.cand[0].word : "");
	}
	for (i = 0; i < 20; ++i) {
		int c = wl->cand_first + i;

		if (i < KBDL_SLOTS && c < kt->k.cands) {
			text_name(&wl->prd, "T_prdc_Text_%02d", i, kt->k.cand[c].word);
			tint_name(&wl->prd, "T_prdc_Text_%02d", i, WL_WORD);
			if (board != KBD_SYMBOLS)
				wl_addf(&wl->prd, "T_prdc_Text_%02d", i, WB_CAND, c);
		} else {
			text_name(&wl->prd, "T_prdc_Text_%02d", i, "");
		}
	}
	if (kt->k.cands > KBDL_SLOTS) {
		if (board != KBD_SYMBOLS) {
			wl_add(&wl->prd, "B_prdc_scrl_Left", WB_CPAGE, -1);
			wl_add(&wl->prd, "B_prdc_scrl_Rght", WB_CPAGE, 1);
		}
	} else {
		lg_hide(&wl->prd, "P_scrollBtn_back", 1);
		lg_hide(&wl->prd, "P_prdc_scrl_Left", 1);
		lg_hide(&wl->prd, "P_prdc_scrl_Rght", 1);
	}
	lg_hide(&wl->prd, kt->k.predict ? "P_OnBtn" : "P_OffBtn", 1);
	lg_hide(&wl->prd, "P_JPOffBtn", 1);
	lg_hide(&wl->prd, "P_CNOffBtn", 1);
	lg_hide(&wl->prd, "P_CNOnBtn", 1);
	if (board != KBD_SYMBOLS)
		wl_add(&wl->prd, "W_OnOff_Area", WB_ACT, KBD_PREDICT);

	// The toolbar (the symbols window stands over it).
	lg_text(&wl->bar, "T_BT_cancel", "Cancel");
	lg_text(&wl->bar, "T_BT_confirm", "OK");
	if (shown == KBD_PHONE && qp && cpp) {
		// The lit icon is the file's QWERTY one; swap the two for the phone pad.
		lg_material(&wl->bar, "P_kyChng_QWERTY", cpp->p.material);
		lg_material(&wl->bar, "P_kyChng_CP", qp->p.material);
	}
	if (board != KBD_SYMBOLS) {
		wl_add(&wl->bar, "P_BT_cancel", WB_ACT, KBD_DISMISS);
		wl_add(&wl->bar, "P_BT_confirm", WB_ACT, KBD_ACCEPT);
		wl_add(&wl->bar, "P_kyChng_QWERTY", WB_ACT, KBD_TO_QWERTY);
		wl_add(&wl->bar, "P_kyChng_CP", WB_ACT, KBD_TO_PHONE);
	}

	// Focus: the same button as before, else the first letter key.
	wl->focus = -1;
	for (i = 0; i < wl->n && wl->focus < 0; ++i)
		if (!strcmp(wl->b[i].name, wl->focus_name))
			wl->focus = i;
	for (i = 0; i < wl->n && wl->focus < 0; ++i)
		if (!strcmp(wl->b[i].name, board == KBD_SYMBOLS ? "P_SGNkey_00" : shown == KBD_PHONE ? "W_CPkey_01" : "P_key_11"))
			wl->focus = i;
	if (wl->focus < 0)
		wl->focus = 0;
	if (wl->n) {
		wbtn *f = &wl->b[wl->focus];

		snprintf(wl->focus_name, sizeof(wl->focus_name), "%s", f->name);
		if (f->kind == WB_CAND) {
			wl->hl = true;
			lg_relayout(f->l);
			wl->hl_rect = lg_pane_rect(f->p);
		} else {
			// The file's focus animation; a pane without one gets the tint.
			if (strcmp(f->name, wl->an_focus)) {
				if (wl->an_focus[0])
					wl_pane_anim(wl->an_focus_l, AN_OUT, wl->an_focus);
				wl->an_focus_ok = wl_pane_anim(f->l, AN_IN, f->name);
				snprintf(wl->an_focus, sizeof(wl->an_focus), "%s", f->name);
				wl->an_focus_l = f->l;
			}
			if (!wl->an_focus_ok)
				lg_tint(f->l, f->name, WL_FOCUS);
		}
	}
}

static void wl_center(const wbtn *b, float *x, float *y) {
	lg_rect r;

	lg_relayout(b->l);
	r = lg_pane_rect(b->p);

	*x = r.x + r.w / 2;
	*y = r.y + r.h / 2;
}

static void wl_set_focus(int i) {
	if (i >= 0 && i < wl->n && i != wl->focus) {
		snprintf(wl->focus_name, sizeof(wl->focus_name), "%s", wl->b[i].name);
		wl_sync();
	}
}

static void wl_move(int dx, int dy) {
	float fx, fy, best = 1e9f;
	int i, pick = -1;

	if (wl->focus < 0)
		return;
	wl_center(&wl->b[wl->focus], &fx, &fy);
	for (i = 0; i < wl->n; ++i) {
		float x, y, along, across;

		if (i == wl->focus)
			continue;
		wl_center(&wl->b[i], &x, &y);
		x -= fx;
		y -= fy;
		along = x * dx + y * dy;
		across = x * dy - y * dx;
		if (along <= 1)
			continue;
		if (along + (across < 0 ? -across : across) < best) {
			best = along + (across < 0 ? -across : across);
			pick = i;
		}
	}
	wl_set_focus(pick);
}

static int wl_press(int i) {
	const wbtn *b;
	u32 t = now_ms();
	int g;

	if (i < 0 || i >= wl->n)
		return KBD_EV_NONE;
	b = &wl->b[i];
	if (b->kind != WB_CAND)
		wl_pane_anim(b->l, AN_PUSHED, b->name);
	switch (b->kind) {
	case WB_KEY:
		return kbd_press(&kt->k, b->arg, t);
	case WB_CAND:
		return kbd_pick(&kt->k, b->arg);
	case WB_CPAGE:
		wl->cand_first += b->arg * KBDL_SLOTS;
		if (wl->cand_first >= kt->k.cands)
			wl->cand_first = 0;
		else if (wl->cand_first < 0)
			wl->cand_first = (kt->k.cands - 1) / KBDL_SLOTS * KBDL_SLOTS;
		return KBD_EV_CHANGED;
	case WB_CASE:
		// abc, Abc, ABC: the case key until it is the one asked for.
		for (g = 0; g < 3 && kt->k.shift != b->arg; ++g)
			kbd_do(&kt->k, KBD_CASE, t);
		return KBD_EV_CHANGED;
	default:
		return kbd_do(&kt->k, (kbd_action) b->arg, t);
	}
}

// The layouts, drawn in HBC's frame in the rectangle of the entity.
static void wl_draw(void *ctx, const gfx_rect *r) {
	lg_view v;

	(void) ctx;
	if (!wl || !kt)
		return;
	v.x = r->x;
	v.y = r->y;
	v.w = r->w;
	v.h = r->h;
	v.z = r->z_far;
	v.win_w = WL_W;   // the layout fills the picture, as the Wii Menu stretches it
	v.win_h = WL_H;
	lg_begin(&v);
	lg_draw_fill(&wl->bg, "BC_white");
	lg_draw(&wl->box, wl->font);
	if (wl->caret >= 0) {
		lg_rect c;

		if (!lg_text_caret(&wl->box, wl->font, "T_2l_TextBox", wl->caret, &c))
			lg_fill((lg_rect) { c.x - 1, c.y, 2.5f, c.h }, WL_CURSOR);
	}
	lg_draw(wl->under == KBD_PHONE ? &wl->cp : &wl->asc, wl->font);
	lg_draw(&wl->prd, wl->font);
	if (wl->hl)
		lg_fill(wl->hl_rect, 0x40A0FF50u);
	lg_draw(&wl->bar, wl->font);
	if (kt->k.board == KBD_SYMBOLS) {
		// The window stands over the dimmed board, strip and toolbar: its Close row
		// (y 142..194) is over the toolbar's OK button, so it is drawn last.
		float a;

		lg_relayout(&wl->sgn);
		a = wl->sgn_all ? wl->sgn_all->alpha : 1.0f;
		lg_fill((lg_rect) { -304, -228, 608, 456 }, (u32) (0x6E * a));
		lg_draw(&wl->sgn, wl->font);
	}
	gfx_depth_fill(r);
}

// ---- The test ----

static void run_loop(view *v, bool wii) {
	if (wii)
		wl_sync();
	while (true) {
		u32 bd, bh, bu;
		int ev = KBD_EV_NONE;

		view_plot(v, 0, &bd, &bh, &bu);
		loader_signal_threads();
		if ((bd & PADS_1) || main_exit_asked() || loader_handshaked())
			break;
		ev = kbd_tick(&kt->k, now_ms());
		if (wii)
			wl_anim_tick(now_ms());
		if (wii) {
			s32 px, py;
			f32 roll;

			// The pointer moves the focus when it moves.
			if (controls_ir(&px, &py, &roll) && (px != wl->last_px || py != wl->last_py)) {
				float lx = (px - view_width / 2.0f) * (WL_W / view_width);
				float ly = (py - view_height / 2.0f) * (WL_H / 480.0f);
				int i;

				wl->last_px = px;
				wl->last_py = py;
				for (i = 0; i < 7; ++i)
					lg_relayout(const_layouts(i));
				for (i = wl->n - 1; i >= 0; --i)
					if (lg_hit(wl->b[i].p, lx, ly)) {
						wl_set_focus(i);
						break;
					}
			}
		}
		if (bd & PADS_UP)
			wii ? wl_move(0, -1) : move_focus(v, 0, -1);
		if (bd & PADS_DOWN)
			wii ? wl_move(0, 1) : move_focus(v, 0, 1);
		if (bd & PADS_LEFT)
			wii ? wl_move(-1, 0) : move_focus(v, -1, 0);
		if (bd & PADS_RIGHT)
			wii ? wl_move(1, 0) : move_focus(v, 1, 0);
		if (bd & PADS_B)
			ev = kbd_do(&kt->k, KBD_BACKSPACE, now_ms());
		if (bd & PADS_PLUS)
			ev = kbd_do(&kt->k, kt->k.board == KBD_PHONE ? KBD_CASE : KBD_SHIFT, now_ms());   // our addition: abc, Abc, ABC on the pad
		if (wii && (bd & PADS_2))
			ev = kbd_do(&kt->k, KBD_PREDICT, now_ms());
		if (bd & PADS_MINUS)
			ev = kbd_do(&kt->k, KBD_NEXT_WORD, now_ms());
		if (bd & PADS_A) {
			if (wii) {
				ev = wl_press(wl->focus);
			} else {
				s8 at = v->focus >= 0 ? v->focus : view_widget_at_ir(v);

				if (at >= 0)
					ev = press(at);
			}
		}
		if (ev == KBD_EV_OK || ev == KBD_EV_CANCEL)
			break;
		if (ev == KBD_EV_CHANGED) {
			if (wii)
				wl_sync();
			else
				show_all(v);
		}
	}
}

void show_keyboard_test(void) {
	u16 fw = (view_width - 2 * KT_MARGIN - (KT_FNS - 1) * KT_GAP) / KT_FNS;
	u16 cw = (view_width - 2 * KT_MARGIN - (KT_CANDS - 1) * KT_GAP) / KT_CANDS;
	view *v;
	int i;
	bool wii;

	kt = calloc(1, sizeof(*kt));
	if (!kt)
		return;
	load_dictionaries();
	kbd_learned_load_file(&kt->learned, LEARNED_PATH);
	kt->lex.learned = &kt->learned;
	kbd_init(&kt->k, kt->text, sizeof(kt->text), "", &kt->lex);
	kt->k.learned = &kt->learned;
	wii = wl_load();

	sized(&cand_e, theme_gfx[THEME_BUTTON_TINY], cw, KT_KEY_H);
	sized(&cand_f, theme_gfx[THEME_BUTTON_TINY_FOCUS], cw, KT_KEY_H);
	sized(&fn_e, theme_gfx[THEME_BUTTON_TINY], fw, KT_KEY_H);
	sized(&fn_f, theme_gfx[THEME_BUTTON_TINY_FOCUS], fw, KT_KEY_H);

	v = view_new(KT_WIDGETS, NULL, 0, 0, TEX_LAYER_DIALOGS, 0);
	if (wii) {
		wl->ent.type = GFXE_DRAW;
		wl->ent.draw.fn = wl_draw;
		wl->ent.draw.ctx = NULL;
		wl->ent.w = view_width;
		wl->ent.h = view_height;
		gfx_qe_entity(&wl->qe, &wl->ent, 0, 0, -2, COL_DEFAULT);
		view_set_under(&wl->qe);
		wl->under = KBD_QWERTY;
	} else {
		label(v, KT_HINT, 20, "Keyboard test   A: press   B: delete   +: shift   -: next word   1: back",
			  FONT_HINT);
		for (i = 0; i < KT_FNS; ++i)
			button(&v->widgets[KT_FN + i], KT_MARGIN + i * (fw + KT_GAP), KT_Y_FN, &fn_e, &fn_f,
				   fns[i].caption);
		show_all(v);
	}
	view_show_logo(false);
	view_show_avatar(false);
	open_now = true;
	if (!wii) {
		dialog_fade(v, true);
		view_set_focus(v, KT_KEY);
	}

	run_loop(v, wii);

	kbd_learned_save_file(&kt->learned, LEARNED_PATH);
	if (wii) {
		view_set_under(NULL);
	} else {
		dialog_fade(v, false);
	}
	open_now = false;
	view_show_logo(true);
	view_show_avatar(true);
	view_free(v);
	wl_free();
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
		n += snprintf(buf + n, size - n, "],\"look\":\"%s\",\"anims\":%d,\"anims_done\":%d", wl ? "wii" : "widgets",
					  wl ? wl->an_n : 0, wl ? wl->an_done : 0);
	if (wl && n < size && wl->focus >= 0 && wl->focus < wl->n) {
		const wbtn *b = &wl->b[wl->focus];
		const kbd_key *keys;
		float x, y;
		char ch[8] = "";
		int count = kbd_board_keys(kt->k.board, kt->k.shift != KBD_CASE_LOWER, kt->k.page, &keys);

		wl_center(b, &x, &y);
		if (b->kind == WB_KEY && b->arg < count && keys[b->arg].ch)
			ch[kbd_utf8_put(keys[b->arg].ch, ch)] = 0;
		n += snprintf(buf + n, size - n, ",\"focus\":{\"name\":\"%s\",\"x\":%d,\"y\":%d,\"ch\":\"", b->name,
					  (int) x, (int) y);
		if (n < size)
			n += json_str(buf + n, size - n, ch);
		if (n < size)
			n += snprintf(buf + n, size - n, "\"}");
	}
	if (n < size)
		n += snprintf(buf + n, size - n, "}");
	return n < size ? n : size - 1;
}
