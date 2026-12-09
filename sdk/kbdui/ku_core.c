/*
 * ku_core.c - kbdui's keyboard: the caller contract (start, update, the five
 * states, the result), the refresh pass over the parts, presses, the draw
 * list, the queries and the scene. Plain C on lytgx's tree and sdk/kbd.
 * Public domain.
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "ku_int.h"

/* The parts by KBDUI_PART_*; NULL for those not built yet. */
static const ku_part *const parts[KBDUI_PARTS] = {
	[KBDUI_PART_BG] = &ku_part_bg,
	[KBDUI_PART_TEXTBOX] = &ku_part_textbox,
	[KBDUI_PART_QWERTY] = &ku_part_qwerty,
	[KBDUI_PART_PHONE] = &ku_part_phone,
	[KBDUI_PART_SYMBOLS] = &ku_part_symbols,
	[KBDUI_PART_STRIP] = &ku_part_strip,
	[KBDUI_PART_TOOLBAR] = &ku_part_toolbar,
	[KBDUI_PART_BIGBOX] = &ku_part_bigbox,
	[KBDUI_PART_DICT] = &ku_part_dict,
	[KBDUI_PART_LETTER] = &ku_part_letter,
	[KBDUI_PART_PHOTO_LETTER] = &ku_part_photo_letter,
};

/* The refresh order: the order of the buttons. The first is the focus when
 * nothing else is; the pointer tries the last first. */
static const int sync_order[] = {
	KBDUI_PART_TEXTBOX, KBDUI_PART_LETTER, KBDUI_PART_PHOTO_LETTER, KBDUI_PART_BIGBOX, KBDUI_PART_QWERTY,
	KBDUI_PART_PHONE, KBDUI_PART_SYMBOLS, KBDUI_PART_STRIP, KBDUI_PART_TOOLBAR, KBDUI_PART_DICT,
};

/* The drawing order. The toolbar's back panes (612 x 342 at alpha 180, and
 * 612 x 78) reach up behind the keys, so the toolbar goes before the board, as
 * on the Wii; drawn over it they washed the key plates out to about 20%
 * (lrwii, 2026-11-27). The symbols window stands over everything: its Close
 * row is over the toolbar's OK button. The dictionary dialog too (it covers
 * the strip, the board and the toolbar: recording 2026-11-27, 262 s). */
static const int draw_order[] = {
	KBDUI_PART_BG, KBDUI_PART_TEXTBOX, KBDUI_PART_LETTER, KBDUI_PART_PHOTO_LETTER, KBDUI_PART_BIGBOX,
	KBDUI_PART_TOOLBAR, KBDUI_PART_QWERTY, KBDUI_PART_PHONE, KBDUI_PART_STRIP, KBDUI_PART_SYMBOLS, KBDUI_PART_DICT,
};

/* ---- Helpers the parts share ---- */

lg_layout *ku_layout(kbdui *ui, int part) {
	return part >= 0 && part < KBDUI_PARTS && ui->open[part] ? &ui->lay[part] : NULL;
}

int ku_part_shown(const kbdui *ui, int part) {
	if (part < 0 || part >= KBDUI_PARTS || !ui->open[part] || !ui->cfg || !(ui->cfg->parts & (1u << part)))
		return 0;
	return !parts[part]->shown || parts[part]->shown(ui);
}

int ku_action_allowed(const kbdui *ui, kbd_action a) {
	switch (a) {
	case KBD_TO_QWERTY:
		return (ui->cfg->boards & (1u << KBD_QWERTY)) != 0;
	case KBD_TO_SYMBOLS:
		return (ui->cfg->boards & (1u << KBD_SYMBOLS)) != 0;
	case KBD_TO_PHONE:
		return (ui->cfg->boards & (1u << KBD_PHONE)) != 0;
	case KBD_TO_DIGITS:
		return (ui->cfg->boards & (1u << KBD_DIGITS)) != 0;
	case KBD_SHIFT:
	case KBD_CAPS:
		return !ui->cfg->digits;   // digits have no case (what they type is kbd_text.digits' to refuse)
	case KBD_LANGUAGE:
		return (ui->cfg->parts & (1u << KBDUI_PART_DICT)) != 0;
	case KBD_ENTER:
		return ui->cfg->linefeed;   // the Menu's setLineFeedButton(0) takes the Enter keys away
	case KBD_PREDICT:
		return ui->words;
	default:
		return 1;
	}
}

/* Only while it takes input: the Menu's memo Appear and Disappear states take
 * none, so its first focus points one frame after the appear ends (frames of
 * the 4.3U Menu, fade_in_out_2026-12-06.md). */
int ku_pointing(const kbdui *ui) {
	return ui->state == KBDUI_VISIBLE && !ui->suspended;
}

int ku_board_keys(const kbdui *ui, kbd_board b, const kbd_key **keys) {
	return kbd_board_keys(b, kbd_layer(&ui->k), ui->k.page, keys);
}

const char *ku_lang_label(const kbdui *ui) {
	return ku_dict_available(ui, ui->dict.cur) ? ku_dicts[ui->dict.cur].label : KU_LABEL_NO_DICT;
}

void ku_textf(lg_layout *l, const char *fmt, int i, const char *s) {
	char nm[KBDUI_NAME];

	snprintf(nm, sizeof(nm), fmt, i);
	lg_text(l, nm, s);
}

lg_rect ku_plane_rect(const lg_layout *l, lg_rect r) {
	return (lg_rect) { r.x / l->stretch, r.y, r.w / l->stretch, r.h };
}

void ku_hide_all(lg_layout *l, const char *const *names, int count) {
	int i;

	for (i = 0; i < count; ++i)
		lg_hide(l, names[i], 1);
}

void ku_own_buttons(kbdui *ui, int part, const ku_own *own, int n, int fresh) {
	lg_layout *l = ku_layout(ui, part);
	int i;

	for (i = 0; i < n; ++i) {
		if (fresh)
			ku_pane_set(&ui->pl, l, own[i].kind, own[i].pane, KU_ST_NORMAL, 1, ui->now);
		if (ku_action_allowed(ui, own[i].act))
			ku_button_add(ui, part, own[i].pane, own[i].kind, KU_PRESS_ACTION, own[i].act);
		else
			lg_hide(l, own[i].pane, 1);
	}
}

/* ---- Making and freeing ---- */

kbdui *kbdui_new(const kbdui_art *art) {
	kbdui *ui = calloc(1, sizeof(*ui));
	int i;

	if (!ui)
		return NULL;
	ui->art = art;
	ui->pl.arc = &art->arc;
	for (i = 0; i < KBDUI_PARTS; ++i) {
		if (!parts[i])
			continue;
		if (lg_open(&ui->lay[i], &art->arc, parts[i]->layout, parts[i]->opaque) != WF_OK) {
			lg_close(&ui->lay[i]);
			if (parts[i]->optional)
				continue;   // art without it: the part stays closed
			kbdui_free(ui);
			return NULL;
		}
		ui->open[i] = 1;
		// The Wii Menu's widescreen rule, for every layout alike (Manager::changeAspectRatio).
		lg_set_aspect(&ui->lay[i], art->aspect);
		if (parts[i]->place)
			parts[i]->place(&ui->lay[i]);
	}
	ui->state = KBDUI_HIDDEN;
	ui->tr_fade = 1;
	ui->focus = -1;
	ui->pt_part = -1;
	ui->modal = -1;
	ui->last_board = -1;
	ui->dict.cur = -1;
	return ui;
}

void kbdui_free(kbdui *ui) {
	int i;

	if (!ui)
		return;
	ku_stop_all(&ui->pl);
	for (i = 0; i < KBDUI_PARTS; ++i)
		if (ui->open[i])
			lg_close(&ui->lay[i]);
	free(ui);
}

/* ---- The refresh pass ---- */

/* Every part's overrides and buttons for what the keyboard shows now, then
 * the focus found again. A new board starts its parts from rest, but the rows
 * box's after a start: the Menu's text box (inputform::LayoutByNW4R, a layout
 * of its own) only hears of a board change (tiToolBar.cpp's setQwerty calls
 * notifyChangeMode, 4.3U 0x8142493c, which leaves its panes alone), so its
 * scroll arrows' fades go on. */
ku_counts ku_count;

static void refresh(kbdui *ui) {
	int board = ui->k.board, fresh, keep = -1, i;
	const char *first = NULL;

	++ku_count.refresh;
	if (board != KBD_SYMBOLS)
		ui->under = board;
	for (i = 0; i < KBDUI_PARTS; ++i)
		if (ui->open[i])
			lg_reset(&ui->lay[i]);
	ui->n = 0;
	ui->modal = -1;
	for (i = 0; i < KU_COUNT(sync_order); ++i)
		if (parts[sync_order[i]]->modal && ku_part_shown(ui, sync_order[i]))
			ui->modal = sync_order[i];
	fresh = board != ui->last_board;
	if (fresh) {
		// A new board: every animation stops and every pane is the file's again, the rows box's only at a start.
		if (ui->last_board >= 0)
			keep = ku_box_part(ui);
		for (i = 0; i < KBDUI_PARTS; ++i)
			if (ui->open[i] && i != keep) {
				ku_stop_layout(&ui->pl, &ui->lay[i]);
				lg_anim_clear(&ui->lay[i]);
				ku_focus_forget(ui, i);
			}
		ui->last_board = board;
	}
	for (i = 0; i < KU_COUNT(sync_order); ++i) {
		int p = sync_order[i];

		if (!ku_part_shown(ui, p))
			continue;
		parts[p]->sync(ui, p, fresh && p != keep);
		if (!first && parts[p]->focus && (ui->modal < 0 || ui->modal == p))
			first = parts[p]->focus;
	}
	ku_focus_resolve(ui, first);
}

/* The focused button is left (the pointer to another button or to none, the
 * D-pad a step away): a multi-tap letter being formed on that phone key ends
 * at once. The Menu's phone pad sends onKey(1) on ON_LEFT
 * (cellphonetype::EventHandler::onTiEvent, 4.3U 0x8141b830), and
 * cellphonetype::Base::onKey ends the letter when the key left is the one it
 * is on (0x81417ad4), as it does after 90 frames pointed (KBD_TAP_MS). 1 when
 * the text changed (not refreshed yet). */
static int leave_focus(kbdui *ui) {
	const ku_button *b;
	const kbd_key *keys;
	int count;

	if (ui->k.composing != KBD_PHONE_TAP || ui->focus < 0 || ui->focus >= ui->n)
		return 0;
	b = &ui->b[ui->focus];
	count = ku_board_keys(ui, ui->k.board, &keys);
	if (b->part != KBDUI_PART_PHONE || b->press != KU_PRESS_KEY || b->arg >= count || keys[b->arg].phone != ui->k.tap_key)
		return 0;
	return kbd_tap_end(&ui->k) == KBD_EV_CHANGED;
}

int ku_set_focus(kbdui *ui, int i, int by_pointer) {
	int out = KBDUI_EV_FOCUS;

	// The same button again only when the pointer had left it (KU_PT_OUT): it is pointed again.
	if (i < 0 || i >= ui->n || (i == ui->focus && ui->pt != KU_PT_OUT))
		return 0;
	if (i != ui->focus && leave_focus(ui))
		out |= KBDUI_EV_CHANGED;
	if (ui->pt == KU_PT_OUT)
		ui->pt = KU_PT_AWAY;   // until the focus is pointed (ku_focus_resolve)
	snprintf(ui->focus_name, sizeof(ui->focus_name), "%s", ui->b[i].name);
	refresh(ui);
	// The Menu's point-in: SE_SELECT, the sound and the rumble (tiToolBar.cpp:393-397 and each part's onTiEvent).
	ku_feedback_push(ui, KBDUI_FB_FOCUS, by_pointer);
	return out;
}

/* The pointer on no button: the pointed pane plays its Focus-OUT and nothing
 * is pointed (GUIComponent::updatePointerImpl's onPointOut, ON_LEFT), a
 * multi-tap letter on it ends, and the focus is kept for the D-pad. */
static int point_out(kbdui *ui) {
	int out = KBDUI_EV_FOCUS;

	if (ui->pt == KU_PT_OUT)
		return 0;
	if (leave_focus(ui))
		out |= KBDUI_EV_CHANGED;
	ui->pt = KU_PT_OUT;
	ku_unpoint(ui, 1);
	refresh(ui);   // the tint goes, and the letter's end shows
	return out;
}

const ku_part *ku_dialog(const kbdui *ui) {
	return ui->modal >= 0 && parts[ui->modal]->cancel ? parts[ui->modal] : NULL;
}

/* ---- Presses ---- */

int ku_merge(int a, int b) {
	if (b == KBD_EV_OK || b == KBD_EV_CANCEL)
		return b;
	if (a == KBD_EV_OK || a == KBD_EV_CANCEL)
		return a;
	return a == KBD_EV_CHANGED || b == KBD_EV_CHANGED ? KBD_EV_CHANGED : KBD_EV_NONE;
}

int ku_busy(const kbdui *ui, int p) {
	return parts[p]->busy && ku_part_shown(ui, p) && parts[p]->busy(ui, p);
}

int ku_act(kbdui *ui, kbd_action a) {
	if (!ku_action_allowed(ui, a))
		return KBD_EV_NONE;
	// The row limit is not checked here: every command's change is, after it (ku_controls.c's row_limit).
	// The Eng button: kbd does nothing with it, the dictionary dialog opens.
	if (a == KBD_LANGUAGE)
		return ku_dict_open(ui);
	// The strip does not turn on or off while it scrolls (LayoutByNW4R::startTurnOn).
	if (a == KBD_PREDICT && ku_busy(ui, KBDUI_PART_STRIP))
		return KBD_EV_NONE;
	return kbd_do(&ui->k, a);
}

int ku_press_button(kbdui *ui, int i, int back) {
	const ku_button *b;

	if (i < 0 || i >= ui->n)
		return KBD_EV_NONE;
	b = &ui->b[i];
	// A text box arrow takes A only while there are rows its way (onTiEvent's isAbleToUp/Down, 4.3U 0x814274B0):
	// no Pushed either. A focused arrow stays a button for a while after it is hidden (ku_textbox.c's arrows).
	if (b->press == KU_PRESS_BOX_SCROLL && !ku_box_can_scroll(ui, b->arg))
		return KBD_EV_NONE;
	ku_pane_input(&ui->pl, ku_layout(ui, b->part), b->kind, b->name, KU_IN_PRESS, ui->now);
	switch (b->press) {
	case KU_PRESS_KEY:
		return back ? kbd_press_back(&ui->k, b->arg, ui->now) : kbd_press(&ui->k, b->arg, ui->now);
	case KU_PRESS_CANDIDATE:
		return kbd_pick(&ui->k, b->arg);
	case KU_PRESS_CAND_PAGE:
		return ku_strip_page(ui, b->arg);
	case KU_PRESS_PHONE_MODE:
		return kbd_set_phone_mode(&ui->k, b->arg);
	case KU_PRESS_DICT:
		return ku_dict_pick(ui, b->arg);
	case KU_PRESS_BOX_SCROLL:
		return ku_box_scroll(ui, b->arg);
	case KU_PRESS_ACTION:
		ku_qwerty_cause(ui, b->arg, KU_CAUSE_KEY);   // Shift's or Caps's own key: its OFF is the Menu's event 11
		return ku_act(ui, (kbd_action) b->arg);
	}
	return KBD_EV_NONE;
}

/* ---- The caller contract ---- */

/* APPEARING and DISAPPEARING are the 4.3U Menu's memo AppearMemoState and
 * DisappearMemoState (fade_in_out_2026-12-06.md in the keyboard research):
 * code, not a file. Each lasts 30 frames; at t frames the shown fraction is
 * the smoothstep s(t / 30) = 3u^2 - 2u^3 (hermiteInterporation with both
 * slopes 0), 1 - s for the disappear. A part is then 200 units (y up in the
 * file: down the picture) times 1 - v lower and its alpha the integer
 * 255 v. The toolbar's two areas move a third of that: N_DOWN (the buttons)
 * down with the fade, N_UP (the mask at the top) up without; the background
 * only fades. The symbols window and the dictionary dialog are not drawn.
 * The letters' paper is the Menu's own (AppearMemoState::calc 0x8143E9A4,
 * DisappearMemoState::calc 0x814405F0): its root rises from 0 to 145 (memo)
 * or 151 (photo letter) units times v, never faded. */
#define TR_MS 500          /* 30 frames */
#define TR_DROP 200.0f

static const struct {
	int part;
	const char *pane;      /* NULL: the root */
	float dy;              /* times the drop */
	int fades;
	float rise;            /* the letters: up this far times v */
} tr_parts[] = {
	{ KBDUI_PART_BG, NULL, 0, 1, 0 },
	{ KBDUI_PART_TEXTBOX, NULL, 1, 1, 0 },
	{ KBDUI_PART_BIGBOX, NULL, 1, 1, 0 },
	{ KBDUI_PART_QWERTY, NULL, 1, 1, 0 },
	{ KBDUI_PART_PHONE, NULL, 1, 1, 0 },
	{ KBDUI_PART_STRIP, NULL, 1, 1, 0 },
	{ KBDUI_PART_TOOLBAR, "N_DOWN", 1.0f / 3, 1, 0 },
	{ KBDUI_PART_TOOLBAR, "N_UP", -1.0f / 3, 0, 0 },
	{ KBDUI_PART_LETTER, NULL, 0, 0, 145.0f },        /* 0x81694E5C */
	{ KBDUI_PART_PHOTO_LETTER, NULL, 0, 0, 151.0f },  /* 0x81694E60 */
};

static uint32_t tr_elapsed(const kbdui *ui) {
	uint32_t el = ui->now - ui->tr_t0;

	return el < TR_MS ? el : TR_MS;
}

/* The fraction of the keyboard shown, 0..1. */
static float tr_shown(const kbdui *ui) {
	float s = ku_ease((float) tr_elapsed(ui) / TR_MS);

	return ui->state == KBDUI_APPEARING ? s : ui->state == KBDUI_DISAPPEARING ? 1 - s : 1;
}

/* Every part posed for the clock (the identity outside the two states). */
static void tr_pose(kbdui *ui) {
	float v = tr_shown(ui), dy = -TR_DROP * (1 - v), fade = (float) (int) (255 * v + 0.001f) / 255;
	int i;

	ui->tr_fade = fade;
	for (i = 0; i < KU_COUNT(tr_parts); ++i) {
		lg_layout *l = ku_layout(ui, tr_parts[i].part);

		if (l)
			lg_shift(l, tr_parts[i].pane, 0, dy * tr_parts[i].dy + v * tr_parts[i].rise, tr_parts[i].fades ? fade : 1);
	}
}

/* The caller's string, as many whole characters as fit. */
static void copy_text(const char *in, char *out, size_t size) {
	size_t at = 0, len = strlen(in);
	uint32_t cp;
	int k;

	while (len && (k = kbd_utf8_get(in, len, &cp)) > 0 && at + (size_t) k < size) {
		memcpy(out + at, in, (size_t) k);
		at += (size_t) k;
		in += k;
		len -= (size_t) k;
	}
	out[at] = 0;
}

int kbdui_start(kbdui *ui, const kbdui_setting *s, uint32_t now) {
	static const kbd_action to[] = { [KBD_QWERTY] = KBD_TO_QWERTY, [KBD_SYMBOLS] = KBD_TO_SYMBOLS,
		[KBD_PHONE] = KBD_TO_PHONE, [KBD_DIGITS] = KBD_TO_DIGITS };
	const ku_config *c;
	kbd_board first;
	int i;

	if (!ku_hidden(ui))
		return KBDUI_E_STATE;
	// The field's config, from its options: refused before anything changes.
	if (ku_config_of(&s->opt, &ui->conf) != KBDUI_OK)
		return KBDUI_E_UNSUPPORTED;
	// A letter box in art without its layout: the normal box.
	for (i = KBDUI_PART_LETTER; i <= KBDUI_PART_PHOTO_LETTER; ++i)
		if ((ui->conf.parts & (1u << i)) && !ui->open[i])
			ui->conf.parts = (ui->conf.parts & ~(1u << i)) | 1u << KBDUI_PART_TEXTBOX;
	for (i = 0; i < KBDUI_PARTS; ++i)
		if ((ui->conf.parts & (1u << i)) && !ui->open[i])
			return KBDUI_E_UNSUPPORTED;
	c = ui->cfg = &ui->conf;
	ui->set = *s;
	kbdui_options_effective(&s->opt, &ui->set.opt);
	ui->now = now;
	copy_text(s->hint ? s->hint : "", ui->hint, sizeof(ui->hint));
	// The cancel caption is copied, as the hint is: the caller's string need not outlive the start.
	copy_text(ui->conf.cancel, ui->cancel, sizeof(ui->cancel));
	ui->conf.cancel = ui->set.opt.cancel = ui->cancel;
	ku_memo_start(ui, s->memo);
	// Words are predicted and learned only where the strip shows them, and never in a secret field.
	ui->words = (c->parts & (1u << KBDUI_PART_STRIP)) && !c->secret;
	ui->dict.cur = ui->dict.at_start = ku_dict_start(s->dicts, ui->memo.dictionary);
	ui->dict.phase = KU_DICT_CLOSED;
	// The memo: the phone pad's tab and the symbols page (both kept while other boards show: KBD_TO_PHONE takes
	// the tab's case), prediction, and the board, for a field that opens on the one the user left.
	kbd_init(&ui->k, ui->text, sizeof(ui->text), &(kbd_field) {
		.initial = s->initial,   // kbd_text_init holds it to the field: digits, the limit
		.lex = ui->words && ui->dict.cur >= 0 ? s->dicts->lex[ui->dict.cur] : NULL,
		.learned = ui->words && c->learn ? s->learned : NULL,
		.multiline = c->linefeed, .max_chars = s->opt.limit, .digits = c->digits, .dot = c->dot,
		.refuse_past_limit = c->refuse_past_limit,
		.over = c->rows && c->refuse_past_limit ? ku_box_past : NULL, .over_ctx = ui,   // the row limit's refusal
		.mode = c->boards & (1u << KBD_PHONE) ? ui->memo.mode : 0,
		.page = c->boards & (1u << KBD_SYMBOLS) ? ui->memo.page : 0 });
	if (ku_memo_predicts(ui) && (ui->k.predict != 0) != (ui->memo.predict != 0))
		kbd_do(&ui->k, KBD_PREDICT);
	first = c->first_saved && (c->boards & (1u << ui->memo.board)) ? ui->memo.board : c->first;
	if (first != KBD_QWERTY)
		kbd_do(&ui->k, to[first]);

	// Every run starts from rest: no animation, the first focus, the strip at its first word.
	ku_stop_all(&ui->pl);
	for (i = 0; i < KBDUI_PARTS; ++i)
		if (ui->open[i]) {
			lg_anim_clear(&ui->lay[i]);
			lg_draw_last_clear(&ui->lay[i]);
		}
	ui->under = first;
	ui->suspended = 0;
	ku_controls_reset(ui);
	ui->last_board = -1;
	ui->focus = -1;
	ui->focus_name[0] = 0;
	ku_focus_forget(ui, -1);
	ui->pointer_seen = 0;
	ui->pt = KU_PT_ON;
	ui->box.caret = -1;
	ku_box_reset(ui);
	ui->phone.tab_last = -1;
	memset(&ui->strip, 0, sizeof(ui->strip));
	ui->ok = 0;
	refresh(ui);   // not pointed yet: nothing is until the appear ends (ku_pointing)
	ui->state = KBDUI_APPEARING;
	ui->tr_t0 = now;
	tr_pose(ui);   // t = 0: 200 units down, alpha 0
	ku_feedback_clear(ui);
	ku_feedback_push(ui, KBDUI_FB_OPEN, 0);   // Manager::start's WIPL_SE_SK_OPEN
	return KBDUI_OK;
}

/* What is pointed or pressed goes back to rest (cancelStateFocusIn), and the
 * pane manager starts again: nothing is pointed, nothing on top. The next
 * focus resolve that may point (ku_pointing) points the focus again. */
static void release(kbdui *ui) {
	int i;

	ku_panes_input(&ui->pl, KU_IN_CLOSE, ui->now);
	for (i = 0; i < KBDUI_PARTS; ++i)
		if (ui->open[i])
			lg_draw_last_clear(&ui->lay[i]);
	ku_unpoint(ui, 0);
	ui->pointer_seen = 0;
	ui->pt = KU_PT_ON;
}

void kbdui_close(kbdui *ui, int ok) {
	if (ui->state != KBDUI_APPEARING && ui->state != KBDUI_VISIBLE)
		return;
	ui->ok = ok;
	// Closed while it appears (kbdui's case: the Menu's appear takes no input), the disappear starts where
	// the appear is (1 - s(u) = s(1 - u)), so nothing jumps.
	ui->tr_t0 = ui->state == KBDUI_APPEARING ? ui->now - (TR_MS - tr_elapsed(ui)) : ui->now;
	ui->state = KBDUI_DISAPPEARING;
	ui->suspended = 0;
	// The Menu's onOK and onCancel (tiToolBar.cpp:195-215), and ok() and cancel()'s doSave and sound.
	release(ui);
	ku_memo_take(ui);
	tr_pose(ui);
	ku_feedback_push(ui, ok ? KBDUI_FB_OK : KBDUI_FB_CANCEL, 0);
}

void kbdui_stop(kbdui *ui) {
	ku_stop_all(&ui->pl);
	ui->state = KBDUI_HIDDEN;
	ui->suspended = 0;
	tr_pose(ui);
}

void kbdui_suspend(kbdui *ui, int hidden) {
	if (ui->state != KBDUI_APPEARING && ui->state != KBDUI_VISIBLE)
		return;
	// The Menu's deactivate and sendRelease ("no pointer, no buttons": hover and drag end, and a button held
	// as Shift or repeating is let go).
	if (!ui->suspended) {
		release(ui);
		ku_controls_reset(ui);
	}
	ui->suspended = hidden ? KBDUI_SUSPENDED_HIDDEN : KBDUI_SUSPENDED;
	refresh(ui);   // the focus's tint goes with it
}

void kbdui_resume(kbdui *ui) {
	if (!ui->suspended)
		return;
	ui->suspended = 0;
	if (ui->state == KBDUI_APPEARING || ui->state == KBDUI_VISIBLE)
		refresh(ui);   // the focus pointed again
}

int kbdui_suspended(const kbdui *ui) {
	return ui->suspended;
}

/* A point of the plane on the picture: the projection rect, which is the
 * plane at either aspect. */
static int on_picture(float x, float y) {
	return x >= -KBDUI_W / 2 && x <= KBDUI_W / 2 && y >= -KBDUI_H / 2 && y <= KBDUI_H / 2;
}

int kbdui_update(kbdui *ui, const kbdui_input *in, uint32_t now) {
	int out = 0, ev, i, changed = 0;

	++ku_count.update;
	ui->now = now;
	if (ku_hidden(ui))
		return 0;
	ev = kbd_tick(&ui->k, now);
	// The Menu's Appear runs every part's calc (pane animations go on as it slides in); its Disappear only the
	// text box's, which has none of its own here: every pane stays where it is (OK keeps its pointed pose).
	if (ui->state != KBDUI_DISAPPEARING)
		ku_tick(&ui->pl, now);
	// The five states: the appear and the disappear end after 30 frames (the Menu's t >= 30).
	if (ui->state == KBDUI_APPEARING && tr_elapsed(ui) >= TR_MS) {
		ui->state = KBDUI_VISIBLE;
		out |= KBDUI_EV_STATE;
		tr_pose(ui);
		refresh(ui);   // the focus is pointed now (ku_pointing)
	} else if (ui->state == KBDUI_DISAPPEARING && tr_elapsed(ui) >= TR_MS) {
		ui->state = KBDUI_HIDDEN_AFTER_DISAPPEAR;
		tr_pose(ui);
		return out | KBDUI_EV_STATE;
	}
	tr_pose(ui);
	if (ui->state != KBDUI_VISIBLE) {
		if (ev == KBD_EV_CHANGED) {   // a multi-tap letter's time ends it: the caller hears of it as always
			refresh(ui);
			out |= KBDUI_EV_CHANGED;
		}
		return out;
	}
	// The parts' own timing (a dialog's fade has ended): what they show changed.
	for (i = 0; i < KU_COUNT(sync_order); ++i)
		if (parts[sync_order[i]]->tick && ku_part_shown(ui, sync_order[i]))
			changed |= parts[sync_order[i]]->tick(ui);
	if (changed) {
		refresh(ui);
		out |= KBDUI_EV_CHANGED;
	}
	// Suspended: no input; only what goes on by itself (a multi-tap letter's time ends it).
	if (ui->suspended) {
		if (ev == KBD_EV_CHANGED) {
			refresh(ui);
			out |= KBDUI_EV_CHANGED;
		}
		return out;
	}

	// The pointer moves the focus when it moves. Over no button or off the picture (the Wii Menu sends a point
	// outside its projection rect as none: ipl::keyboard::Manager's input) the pointed pane is left as the
	// Menu's (point_out: Focus-OUT, A presses nothing), and the focus is kept for the D-pad; back on a button,
	// that one is pointed (Focus-IN, FOCUS: SE 4 and the rumble), the same one too. Lost (the remote turned
	// away) is kbdui's choice: the focus stays shown and A presses it, as on the Menu, whose keyboard takes
	// KPAD's projection of the last point while the remote sees nothing (Revolution::getDpdProjectionPos has no
	// validity test), but A held does not repeat and the pointer back starts its pointed time again
	// (GUIComponent::onPointIn), as for a point that left. A caller with no pointer at all never sets
	// pointer_seen: nothing changes.
	if (in && !in->pointer) {
		if (ui->pointer_seen && ui->pt == KU_PT_ON)
			ui->pt = KU_PT_AWAY;   // as it goes: the D-pad may point a pane after
		ui->pointer_seen = 0;
	} else if (in && in->pointer && (!ui->pointer_seen || in->x != ui->last_x || in->y != ui->last_y)) {
		int hit = on_picture(in->x, in->y) ? ku_focus_hit(ui, in->x, in->y) : -1;

		ui->pointer_seen = 1;
		ui->last_x = in->x;
		ui->last_y = in->y;
		if (hit < 0) {
			out |= point_out(ui);
		} else if (hit == ui->focus && ui->pt == KU_PT_AWAY) {
			ui->pt = KU_PT_ON;
			ui->pt_since = ui->now;
		}
		out |= ku_set_focus(ui, hit, 1);
	}
	// The buttons, by the setting's controls (or a dialog's).
	out |= ku_controls_run(ui, in, &ev);
	if (ev == KBD_EV_OK || ev == KBD_EV_CANCEL) {
		kbdui_close(ui, ev == KBD_EV_OK);
		return out | KBDUI_EV_STATE;
	}
	// The text box's calc after the input (the Menu's Base::calc follows updateInput), on the rows of the text as
	// it is now: its scroll goes on, or starts toward the caret an edit or a caret move left out of the window.
	// Then one refresh for both.
	if (ku_box_calc(ui) | (ev == KBD_EV_CHANGED)) {
		refresh(ui);
		out |= KBDUI_EV_CHANGED;
	}
	return out;
}

kbdui_state_t kbdui_state(const kbdui *ui) {
	return ui->state;
}

int ku_hidden(const kbdui *ui) {
	return ui->state == KBDUI_HIDDEN || ui->state == KBDUI_HIDDEN_AFTER_DISAPPEAR;
}

int kbdui_pressed_ok(const kbdui *ui) {
	return ui->ok;
}

const char *kbdui_text(const kbdui *ui) {
	return ui->text;
}

int kbdui_dictionary(const kbdui *ui) {
	return ui->dict.cur;
}

const char *kbdui_hint(const kbdui *ui) {
	return !ku_hidden(ui) && !ui->k.text.len ? ui->hint : "";
}

void kbdui_options_get(const kbdui *ui, kbdui_options *out) {
	*out = ui->set.opt;
}

int kbdui_modal(const kbdui *ui) {
	return ku_hidden(ui) ? -1 : ui->modal;
}

/* ---- Queries ---- */

const kbd *kbdui_kbd(const kbdui *ui) {
	return &ui->k;
}

int kbdui_focus(kbdui *ui, kbdui_focus_info *out) {
	const ku_button *b;
	const kbd_key *keys;
	int count;

	memset(out, 0, sizeof(*out));
	if (ku_hidden(ui) || ui->focus < 0 || ui->focus >= ui->n)
		return -1;
	b = &ui->b[ui->focus];
	snprintf(out->name, sizeof(out->name), "%s", b->name);
	ku_button_centre(b, ku_layout(ui, b->part), &out->x, &out->y);
	count = ku_board_keys(ui, ui->k.board, &keys);
	if (b->press == KU_PRESS_KEY && b->arg < count && keys[b->arg].ch)
		out->ch[kbd_utf8_put(keys[b->arg].ch, out->ch)] = 0;
	return 0;
}

void kbdui_anims(const kbdui *ui, int *running, int *done) {
	*running = ui->pl.n;
	*done = ui->pl.done;
}

/* ---- The draw list and the scene ---- */

/* What a frame draws, in order (ku_gx.c carries it out). */
int ku_draw_list(kbdui *ui, ku_op *ops, int max) {
	int i, n = 0;

	if (ku_hidden(ui) || ui->suspended == KBDUI_SUSPENDED_HIDDEN)
		return 0;
	for (i = 0; i < KU_COUNT(draw_order) && n < max; ++i) {
		int p = draw_order[i];

		if (!ku_part_shown(ui, p))
			continue;
		// The Menu's Appear and Disappear draw neither the symbols window nor the dictionary dialog.
		if (parts[p]->modal && ui->state != KBDUI_VISIBLE)
			continue;
		if (parts[p]->draw) {
			n += parts[p]->draw(ui, p, ops + n, max - n);
		} else {
			memset(&ops[n], 0, sizeof(ops[n]));
			ops[n].op = KU_OP_LAYOUT;
			ops[n].relayout = parts[p]->relayout;
			ops[n++].part = p;
		}
	}
	return n;
}

typedef struct {
	void (*fn)(void *ctx, const kbdui_scene_item *it);
	void *ctx;
	const char *part;
	int count;
} scene_ctx;

/* The whole picture, in the plane. */
static const lg_rect picture = { -KBDUI_W / 2, -KBDUI_H / 2, KBDUI_W, KBDUI_H };

/* A clip of layout l (lg_visit's, in the world) within the picture, in the
 * plane: w or h 0 when nothing of it is on the picture. */
static lg_rect clip_in_plane(const lg_layout *l, const lg_box *c) {
	float x0, y0, x1, y1;

	if (!c)
		return picture;
	x0 = c->x0 / l->stretch > picture.x ? c->x0 / l->stretch : picture.x;
	x1 = c->x1 / l->stretch < picture.x + picture.w ? c->x1 / l->stretch : picture.x + picture.w;
	y0 = c->y0 > picture.y ? c->y0 : picture.y;
	y1 = c->y1 < picture.y + picture.h ? c->y1 : picture.y + picture.h;
	return (lg_rect) { x0, y0, x1 > x0 ? x1 - x0 : 0, y1 > y0 ? y1 - y0 : 0 };
}

static void scene_pane(void *ctx, lg_layout *l, lg_pane *p, const lg_box *clip) {
	scene_ctx *s = ctx;
	kbdui_scene_item it;
	int mat = p->material >= 0 ? p->material : p->p.material, k;
	int16_t c0[4];

	if (p->p.kind != WF_PIC && p->p.kind != WF_WND && p->p.kind != WF_TXT)
		return;   // what lg_draw draws
	memset(&it, 0, sizeof(it));
	it.part = s->part;
	it.pane = p->p.name;
	it.kind = p->p.kind;
	it.r = ku_plane_rect(l, lg_pane_rect(p));
	it.clip = clip_in_plane(l, clip);
	it.alpha = p->alpha;
	it.vtx = p->vtx[0];
	it.tint = p->tint;
	if (mat < 0 || lg_material_colours(l, p, mat, c0, it.white) < 0)
		it.white[0] = it.white[1] = it.white[2] = it.white[3] = -1;
	if (p->p.kind == WF_TXT) {
		uint32_t codes[64];
		int c = lg_text_codes(p, codes, 64), at = 0;

		for (k = 0; k < c && at + 4 < (int) sizeof(it.text); ++k)
			at += kbd_utf8_put(codes[k], it.text + at);
		it.text[at] = 0;
	}
	s->fn(s->ctx, &it);
	++s->count;
}

int kbdui_scene(kbdui *ui, void (*fn)(void *ctx, const kbdui_scene_item *it), void *ctx) {
	ku_op ops[KU_OPS];
	scene_ctx s = { fn, ctx, NULL, 0 };
	int n = ku_draw_list(ui, ops, KU_OPS), i;

	for (i = 0; i < n; ++i) {
		lg_layout *l = ku_layout(ui, ops[i].part);
		kbdui_scene_item it;

		s.part = parts[ops[i].part]->name;
		if (ops[i].op == KU_OP_LAYOUT) {
			lg_visit(l, scene_pane, &s);
			continue;
		}
		memset(&it, 0, sizeof(it));
		it.part = s.part;
		it.white[0] = it.white[1] = it.white[2] = it.white[3] = -1;
		it.alpha = 1;
		it.clip = picture;
		if (ops[i].op == KU_OP_FILL) {
			lg_pane *p = lg_find(l, ops[i].pane);

			if (!p)
				continue;
			it.pane = ops[i].pane;
			it.kind = p->p.kind;
			it.fill = 1;
			it.r = picture;
			if (l->dirty)
				lg_relayout(l);
			it.alpha = p->alpha;   // as lg_draw_fill draws it: the appear's fade
			it.vtx = p->vtx[0];
			lg_material_colours(l, p, p->p.material, (int16_t[4]) { 0 }, it.white);
		} else {
			it.pane = ops[i].pane;
			it.kind = -1;
			it.r = ku_plane_rect(l, ops[i].r);
			it.tint = ops[i].rgba;
		}
		fn(ctx, &it);
		++s.count;
	}
	return s.count;
}
