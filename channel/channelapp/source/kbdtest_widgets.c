// The keyboard test's own look (kbdtest_widgets.h): sdk/kbd's boards on HBC's
// tiny buttons, with a row of function buttons under the keys and a status
// line. The keyboard test uses it when the Wii Menu's art is not on the card.

#include <stdio.h>
#include <string.h>
#include <stdlib.h>

#include <ogcsys.h>
#include <ogc/lwp_watchdog.h>

#include "../config.h"
#include "controls.h"
#include "theme.h"
#include "font.h"
#include "widgets.h"
#include "view.h"
#include "dialogs.h"
#include "loader.h"
#include "panic.h"
#include "kbdtest_widgets.h"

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

// What kbdtest_widgets_run was given, for as long as it runs.
static kbd *k;
static const char *dict_name;
static const kbd_learned *learned;

// The board's buttons, sized to fit: the keys, the candidates and the
// bottom row, from the theme's tiny button.
static gfx_entity key_e, key_f, cand_e, cand_f, fn_e, fn_f;

static u32 now_ms(void) {
	return (u32) ticks_to_millisecs(gettime());
}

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

// The caption of key i of the board shown (the label the keyboard gives it).
static void key_caption(int i, char *s, size_t size) {
	if (kbd_key_label(k, k->board, i, s, size) <= 0)
		snprintf(s, size, "?");
}

// The keys of the board shown, in rows: QWERTY 11, 10, 10, 10, 9;
// symbols 10, 10; the phone pad 3 a row, wider.
static void show_keys(view *v) {
	const kbd_key *keys;
	int n = kbd_board_keys(k->board, kbd_layer(k), k->page, &keys), i;
	int per_row = k->board == KBD_PHONE || k->board == KBD_DIGITS ? 3 : k->board == KBD_SYMBOLS ? 10 : 11;
	u16 kw = (view_width - 2 * KT_MARGIN - (per_row - 1) * KT_GAP) / per_row;
	static const int qwerty_rows[] = { 11, 10, 10, 10, 9 };

	if (k->board == KBD_PHONE || k->board == KBD_DIGITS)
		kw = 140;
	sized(&key_e, theme_gfx[THEME_BUTTON_TINY], kw, KT_KEY_H);
	sized(&key_f, theme_gfx[THEME_BUTTON_TINY_FOCUS], kw, KT_KEY_H);
	for (i = 0; i < KT_KEYS; ++i)
		widget_free(&v->widgets[KT_KEY + i]);
	for (i = 0; i < n && i < KT_KEYS; ++i) {
		int row = 0, col = i, in_row = per_row;
		char cap[24];
		s16 x0;

		if (k->board == KBD_QWERTY)
			for (row = 0; col >= qwerty_rows[row]; ++row)
				col -= qwerty_rows[row];
		else
			row = i / per_row, col = i % per_row;
		if (k->board == KBD_QWERTY)
			in_row = qwerty_rows[row];
		x0 = (view_width - in_row * kw - (in_row - 1) * KT_GAP) / 2;
		if (!keys[i].ch && keys[i].act == KBD_NONE && keys[i].phone < 0)
			continue;   // an empty place of the QWERTY grid
		key_caption(i, cap, sizeof(cap));
		button(&v->widgets[KT_KEY + i], x0 + col * (kw + KT_GAP), KT_Y_KEYS + row * (KT_KEY_H + KT_GAP),
			   &key_e, &key_f, cap);
	}
}

// The text with | at the cursor and [ ] around the span being formed; the
// end of it when it is long.
static void show_text(view *v) {
	char s[96];
	const kbd_text *t = &k->text;
	size_t from = t->len > 60 ? t->len - 60 : 0, i;
	int at = 0;

	while (from && ((u8) t->buf[from] & 0xC0) == 0x80)
		++from;
	for (i = from; i <= t->len && at + 6 < (int) sizeof(s); ++i) {
		if (k->composing && i == k->compose)
			s[at++] = '[';
		if (k->composing && i == t->cursor && i != k->compose)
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

	snprintf(s, sizeof(s), "%s%s%s%s | dictionary: %s | learned words: %d",
			 k->board == KBD_QWERTY ? "QWERTY" : k->board == KBD_SYMBOLS ? "Symbols" : k->board == KBD_DIGITS ? "Digits" : "Phone pad",
			 k->board == KBD_PHONE ? (k->predict ? " (T9)" : " (multi-tap)") : "",
			 k->shift ? ", shift" : "", k->caps ? ", caps" : "",
			 dict_name[0] ? dict_name : "none (HOME > HBC > Save Wii Menu art)", learned->count);
	label(v, KT_STATUS, KT_Y_STATUS, s, FONT_HINT);
}

static void show_candidates(view *v) {
	int i;

	for (i = 0; i < KT_CANDS; ++i) {
		widget *w = &v->widgets[KT_CAND + i];

		widget_free(w);
		if (i < k->cands)
			button(w, KT_MARGIN + i * (cand_e.w + KT_GAP), KT_Y_CAND, &cand_e, &cand_f, k->cand[i].word);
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

// The D-pad: the nearest visible button that way from the focused one, with
// the pulse of the controller that moved it (view_dpad_focused).
static void move_focus(view *v, int dx, int dy) {
	const widget *from = v->focus >= 0 ? &v->widgets[v->focus] : NULL;
	s8 was = v->focus;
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
	view_dpad_focused(v, was);
}

// A on widget `at`.
static int press(int at) {
	u32 t = now_ms();

	if (at >= KT_CAND && at < KT_CAND + KT_CANDS)
		return kbd_pick(k, at - KT_CAND);
	if (at >= KT_KEY && at < KT_KEY + KT_KEYS)
		return kbd_press(k, at - KT_KEY, t);
	if (at >= KT_FN && at < KT_FN + KT_FNS) {
		kbd_action a = fns[at - KT_FN].act;

		// The symbols board's second page: #+= again.
		if (a == KBD_TO_SYMBOLS && k->board == KBD_SYMBOLS)
			a = KBD_NEXT_PAGE;
		return kbd_do(k, a);
	}
	return KBD_EV_NONE;
}

static void run_loop(view *v, void (*each_frame)(void)) {
	while (true) {
		u32 bd, bh, bu;
		int ev;

		view_plot(v, 0, &bd, &bh, &bu);
		loader_signal_threads();
		if ((bd & PADS_1) || main_exit_asked() || loader_handshaked())
			break;
		ev = kbd_tick(k, now_ms());
		if (bd & PADS_UP)
			move_focus(v, 0, -1);
		if (bd & PADS_DOWN)
			move_focus(v, 0, 1);
		if (bd & PADS_LEFT)
			move_focus(v, -1, 0);
		if (bd & PADS_RIGHT)
			move_focus(v, 1, 0);
		if (bd & PADS_B)
			ev = kbd_do(k, KBD_BACKSPACE);
		if (bd & PADS_PLUS)
			ev = k->board == KBD_PHONE ? kbd_set_phone_mode(k, k->mode < KBD_MODE_UPPER ? k->mode + 1 : KBD_MODE_INITIAL)
				: kbd_do(k, KBD_SHIFT);   // our addition: Abc, abc, ABC round on the pad
		if (bd & PADS_MINUS)
			ev = kbd_do(k, KBD_NEXT_WORD);
		if (bd & PADS_A) {
			s8 at = v->focus >= 0 ? v->focus : view_widget_at_ir(v);

			if (at >= 0)
				ev = press(at);
		}
		each_frame();
		if (ev == KBD_EV_OK || ev == KBD_EV_CANCEL)
			break;
		if (ev == KBD_EV_CHANGED)
			show_all(v);
	}
}

void kbdtest_widgets_run(kbd *kb, const char *dict, const kbd_learned *lw, void (*each_frame)(void)) {
	u16 fw = (view_width - 2 * KT_MARGIN - (KT_FNS - 1) * KT_GAP) / KT_FNS;
	u16 cw = (view_width - 2 * KT_MARGIN - (KT_CANDS - 1) * KT_GAP) / KT_CANDS;
	view *v;
	int i;

	k = kb;
	dict_name = dict;
	learned = lw;
	sized(&cand_e, theme_gfx[THEME_BUTTON_TINY], cw, KT_KEY_H);
	sized(&cand_f, theme_gfx[THEME_BUTTON_TINY_FOCUS], cw, KT_KEY_H);
	sized(&fn_e, theme_gfx[THEME_BUTTON_TINY], fw, KT_KEY_H);
	sized(&fn_f, theme_gfx[THEME_BUTTON_TINY_FOCUS], fw, KT_KEY_H);

	v = view_new(KT_WIDGETS, NULL, 0, 0, TEX_LAYER_DIALOGS, 0);
	label(v, KT_HINT, 20, "Keyboard test   A: press   B: delete   +: shift   -: next word   1: back", FONT_HINT);
	for (i = 0; i < KT_FNS; ++i)
		button(&v->widgets[KT_FN + i], KT_MARGIN + i * (fw + KT_GAP), KT_Y_FN, &fn_e, &fn_f, fns[i].caption);
	show_all(v);
	dialog_fade(v, true);
	view_set_focus(v, KT_KEY);

	run_loop(v, each_frame);

	dialog_fade(v, false);
	view_free(v);
	k = NULL;
}
