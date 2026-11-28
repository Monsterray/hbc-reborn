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
	[KBDUI_PART_NUMBOX] = &ku_part_numbox,
	[KBDUI_PART_DICT] = &ku_part_dict,
};

/* The refresh order: the order of the buttons. The first is the focus when
 * nothing else is; the pointer tries the last first. */
static const int sync_order[] = {
	KBDUI_PART_TEXTBOX, KBDUI_PART_NUMBOX, KBDUI_PART_QWERTY, KBDUI_PART_PHONE, KBDUI_PART_SYMBOLS, KBDUI_PART_STRIP,
	KBDUI_PART_TOOLBAR, KBDUI_PART_DICT,
};

/* The drawing order. The toolbar's back panes (612 x 342 at alpha 180, and
 * 612 x 78) reach up behind the keys, so the toolbar goes before the board, as
 * on the Wii; drawn over it they washed the key plates out to about 20%
 * (lrwii, 2026-11-27). The symbols window stands over everything: its Close
 * row is over the toolbar's OK button. The dictionary dialog too (it covers
 * the strip, the board and the toolbar: recording 2026-11-27, 262 s). */
static const int draw_order[] = {
	KBDUI_PART_BG, KBDUI_PART_TEXTBOX, KBDUI_PART_NUMBOX, KBDUI_PART_TOOLBAR, KBDUI_PART_QWERTY, KBDUI_PART_PHONE,
	KBDUI_PART_STRIP, KBDUI_PART_SYMBOLS, KBDUI_PART_DICT,
};

#define COUNT(a) ((int) (sizeof(a) / sizeof((a)[0])))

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
	case KBD_PREDICT:
		return ui->words;
	default:
		return 1;
	}
}

int ku_pointing(const kbdui *ui) {
	return ui->state != KBDUI_DISAPPEARING && !ui->suspended;
}

int ku_board_keys(const kbdui *ui, kbd_board b, const kbd_key **keys) {
	return kbd_board_keys(b, kbd_layer(&ui->k), ui->k.page, keys);
}

const char *ku_lang_label(const kbdui *ui) {
	return ku_dict_available(ui, ui->dict.cur) ? ku_dicts[ui->dict.cur].label : KU_LABEL_NO_DICT;
}

int ku_draw_relayout(int part, ku_op *ops, int max) {
	if (max < 1)
		return 0;
	memset(ops, 0, sizeof(*ops));
	ops->op = KU_OP_LAYOUT;
	ops->part = part;
	ops->relayout = 1;
	return 1;
}

void ku_textf(lg_layout *l, const char *fmt, int i, const char *s) {
	char nm[KU_NAME];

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
 * the focus found again. A new board starts its parts from rest. */
static void refresh(kbdui *ui) {
	int board = ui->k.board, fresh, i;
	const char *first = NULL;

	if (board != KBD_SYMBOLS)
		ui->under = board;
	for (i = 0; i < KBDUI_PARTS; ++i)
		if (ui->open[i])
			lg_reset(&ui->lay[i]);
	ui->n = 0;
	ui->modal = -1;
	for (i = 0; i < COUNT(sync_order); ++i)
		if (parts[sync_order[i]]->modal && ku_part_shown(ui, sync_order[i]))
			ui->modal = sync_order[i];
	fresh = board != ui->last_board;
	if (fresh) {
		// A new board: every animation stops and every pane is the file's again.
		ku_stop_all(&ui->pl);
		for (i = 0; i < KBDUI_PARTS; ++i)
			if (ui->open[i])
				lg_anim_clear(&ui->lay[i]);
		ku_focus_forget(ui, -1);
		ui->last_board = board;
	}
	for (i = 0; i < COUNT(sync_order); ++i) {
		int p = sync_order[i];

		if (!ku_part_shown(ui, p))
			continue;
		parts[p]->sync(ui, fresh);
		if (!first && parts[p]->focus && (ui->modal < 0 || ui->modal == p))
			first = parts[p]->focus;
	}
	ku_focus_resolve(ui, first);
}

static int set_focus(kbdui *ui, int i) {
	if (i < 0 || i >= ui->n || i == ui->focus)
		return 0;
	snprintf(ui->focus_name, sizeof(ui->focus_name), "%s", ui->b[i].name);
	refresh(ui);
	return KBDUI_EV_FOCUS;
}

/* ---- Presses ---- */

/* kbd's events of one frame: OK or Cancel win over a change, a change over nothing. */
static int merge(int a, int b) {
	if (b == KBD_EV_OK || b == KBD_EV_CANCEL)
		return b;
	if (a == KBD_EV_OK || a == KBD_EV_CANCEL)
		return a;
	return a == KBD_EV_CHANGED || b == KBD_EV_CHANGED ? KBD_EV_CHANGED : KBD_EV_NONE;
}

static unsigned lines(const kbd_text *t) {
	unsigned n = 1;
	size_t i;

	for (i = 0; i < t->len; ++i)
		n += t->buf[i] == '\n';
	return n;
}

/* Part p's buttons take no press now (ku_part.busy). */
static int busy(const kbdui *ui, int p) {
	return parts[p]->busy && ku_part_shown(ui, p) && parts[p]->busy(ui);
}

/* An action, within what the config allows (ku_action_allowed) and the rows. */
static int act(kbdui *ui, kbd_action a) {
	if (!ku_action_allowed(ui, a))
		return KBD_EV_NONE;
	if (a == KBD_ENTER && ui->k.multiline && ui->rows && lines(&ui->k.text) >= ui->rows)
		return KBD_EV_NONE;
	// The Eng button: kbd does nothing with it, the dictionary dialog opens.
	if (a == KBD_LANGUAGE)
		return ku_dict_open(ui);
	// The strip does not turn on or off while it scrolls (LayoutByNW4R::startTurnOn).
	if (a == KBD_PREDICT && busy(ui, KBDUI_PART_STRIP))
		return KBD_EV_NONE;
	return kbd_do(&ui->k, a, ui->now);
}

static int press(kbdui *ui, int i) {
	const ku_button *b;

	if (i < 0 || i >= ui->n)
		return KBD_EV_NONE;
	b = &ui->b[i];
	ku_pane_input(&ui->pl, ku_layout(ui, b->part), b->kind, b->name, KU_IN_PRESS, ui->now);
	switch (b->press) {
	case KU_PRESS_KEY:
		return kbd_press(&ui->k, b->arg, ui->now);
	case KU_PRESS_CANDIDATE:
		return kbd_pick(&ui->k, b->arg);
	case KU_PRESS_CAND_PAGE:
		return ku_strip_page(ui, b->arg);
	case KU_PRESS_PHONE_MODE:
		return kbd_set_phone_mode(&ui->k, b->arg);
	case KU_PRESS_DICT:
		return ku_dict_pick(ui, b->arg);
	default:
		return act(ui, (kbd_action) b->arg);
	}
}

/* ---- The caller contract ---- */

/* Starts a config's appear or disappear animations: 1 if any runs. */
static int transition(kbdui *ui, const kbdui_part_anim *list) {
	int any = 0;

	for (; list && list->part >= 0; ++list)
		if (ku_layout(ui, list->part) && ku_play(&ui->pl, &ui->lay[list->part], list->file, NULL, NULL, ui->now)) {
			ku_tag_last(&ui->pl, KU_TAG_TRANSITION);
			any = 1;
		}
	return any;
}

/* The caller's initial text as the field takes it: in a digits field only its
 * digits, and at most `limit` characters (0: as many as fit). */
static void initial_text(const char *in, int digits, unsigned limit, char *out, size_t size) {
	size_t at = 0, len = strlen(in), n = 0;
	uint32_t cp;
	int k;

	while (len && (k = kbd_utf8_get(in, len, &cp)) > 0 && (!limit || n < limit) && at + (size_t) k < size) {
		if (!digits || (cp >= '0' && cp <= '9')) {
			memcpy(out + at, in, (size_t) k);
			at += (size_t) k;
			++n;
		}
		in += k;
		len -= (size_t) k;
	}
	out[at] = 0;
}

int kbdui_start(kbdui *ui, const kbdui_setting *s, uint32_t now) {
	static const kbd_action to[] = { [KBD_QWERTY] = KBD_TO_QWERTY, [KBD_SYMBOLS] = KBD_TO_SYMBOLS,
		[KBD_PHONE] = KBD_TO_PHONE, [KBD_DIGITS] = KBD_TO_DIGITS };
	const kbdui_config *c = kbdui_config_of(s->type);
	char initial[KU_TEXT_BYTES];
	kbd_board first;
	int i;

	if (ui->state != KBDUI_HIDDEN && ui->state != KBDUI_HIDDEN_AFTER_DISAPPEAR)
		return KBDUI_E_STATE;
	if (!c)
		return KBDUI_E_UNSUPPORTED;
	for (i = 0; i < KBDUI_PARTS; ++i)
		if ((c->parts & (1u << i)) && !ui->open[i])
			return KBDUI_E_UNSUPPORTED;
	// The field's own config: the type's, narrowed by the setting's boards and rules.
	ku_config_narrow(&ui->conf, c, s);
	c = ui->cfg = &ui->conf;
	ui->set = *s;
	ui->rows = s->rows ? s->rows : c->rows;
	ui->now = now;
	initial_text(s->hint ? s->hint : "", 0, 0, ui->hint, sizeof(ui->hint));
	ku_memo_start(ui, s->memo);
	// Words are predicted and learned only where the strip shows them, and never in a secret field.
	ui->words = (c->parts & (1u << KBDUI_PART_STRIP)) && !c->secret;
	ui->dict.cur = ui->dict.at_start = ku_dict_start(s->dicts, ui->memo.dictionary);
	ui->dict.phase = KU_DICT_CLOSED;
	initial_text(s->initial ? s->initial : "", c->digits, s->limit, initial, sizeof(initial));
	kbd_init(&ui->k, ui->text, sizeof(ui->text), initial,
			 ui->words && ui->dict.cur >= 0 ? s->dicts->lex[ui->dict.cur] : NULL);
	ui->k.learned = ui->words ? s->learned : NULL;
	ui->k.learn = ui->words && !(s->rules & KBDUI_RULE_NO_LEARN);
	ui->k.multiline = c->linefeed;
	ui->k.text.max_chars = s->limit;
	ui->k.text.digits = c->digits;
	// The memo: prediction, the phone pad's tab and the symbols page (both kept while other boards show:
	// KBD_TO_PHONE takes the tab's case), and the board a letter field opens on.
	if (ku_memo_predicts(ui) && (ui->k.predict != 0) != (ui->memo.predict != 0))
		kbd_do(&ui->k, KBD_PREDICT, now);
	if (c->boards & (1u << KBD_PHONE))
		ui->k.mode = ui->memo.mode;
	if (c->boards & (1u << KBD_SYMBOLS))
		ui->k.page = ui->memo.page;
	first = c->board_switch && (c->boards & (1u << ui->memo.board)) ? ui->memo.board : c->first;
	if (first != KBD_QWERTY)
		kbd_do(&ui->k, to[first], now);

	// Every run starts from rest: no animation, the first focus, the strip at its first word.
	ku_stop_all(&ui->pl);
	for (i = 0; i < KBDUI_PARTS; ++i)
		if (ui->open[i]) {
			lg_anim_clear(&ui->lay[i]);
			lg_draw_last_clear(&ui->lay[i]);
		}
	ui->under = first;
	ui->suspended = 0;
	ui->last_board = -1;
	ui->focus = -1;
	ui->focus_name[0] = 0;
	ku_focus_forget(ui, -1);
	ui->pointer_seen = 0;
	ui->box.caret = -1;
	ui->phone.tab_last = -1;
	memset(&ui->strip, 0, sizeof(ui->strip));
	ui->ok = 0;
	refresh(ui);
	ui->state = KBDUI_APPEARING;
	transition(ui, c->appear);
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
	ui->pt_part = -1;
	ui->pt_name[0] = 0;
	ui->pt_tint = 0;
	ui->pointer_seen = 0;
}

void kbdui_close(kbdui *ui, int ok) {
	if (ui->state != KBDUI_APPEARING && ui->state != KBDUI_VISIBLE)
		return;
	ui->ok = ok;
	ui->state = KBDUI_DISAPPEARING;
	ui->suspended = 0;
	// The Menu's onOK and onCancel (tiToolBar.cpp:195-215), and ok() and cancel()'s doSave.
	release(ui);
	ku_memo_take(ui);
	transition(ui, ui->cfg->disappear);
}

void kbdui_stop(kbdui *ui) {
	ku_stop_all(&ui->pl);
	ui->state = KBDUI_HIDDEN;
	ui->suspended = 0;
}

void kbdui_suspend(kbdui *ui, int hidden) {
	if (ui->state != KBDUI_APPEARING && ui->state != KBDUI_VISIBLE)
		return;
	// The Menu's deactivate and sendRelease ("no pointer, no buttons": hover and drag end).
	if (!ui->suspended)
		release(ui);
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
	static const struct {
		uint32_t in;
		int dx, dy;
	} dpad[] = { { KBDUI_IN_UP, 0, -1 }, { KBDUI_IN_DOWN, 0, 1 }, { KBDUI_IN_LEFT, -1, 0 }, { KBDUI_IN_RIGHT, 1, 0 } };
	const ku_part *dialog;
	uint32_t down, held;
	int out = 0, ev, i, changed = 0;

	ui->now = now;
	if (ui->state == KBDUI_HIDDEN || ui->state == KBDUI_HIDDEN_AFTER_DISAPPEAR)
		return 0;
	ev = kbd_tick(&ui->k, now);
	ku_tick(&ui->pl, now);
	// The five states: a transition ends when its animations have.
	if (ui->state == KBDUI_APPEARING && !ku_running(&ui->pl, KU_TAG_TRANSITION)) {
		ui->state = KBDUI_VISIBLE;
		out |= KBDUI_EV_STATE;
	} else if (ui->state == KBDUI_DISAPPEARING && !ku_running(&ui->pl, KU_TAG_TRANSITION)) {
		ui->state = KBDUI_HIDDEN_AFTER_DISAPPEAR;
		return out | KBDUI_EV_STATE;
	}
	if (ui->state != KBDUI_VISIBLE) {
		if (ev == KBD_EV_CHANGED)
			refresh(ui);
		return out;
	}
	// The parts' own timing (a dialog's fade has ended): what they show changed.
	for (i = 0; i < COUNT(sync_order); ++i)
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
	dialog = ui->modal >= 0 && parts[ui->modal]->cancel ? parts[ui->modal] : NULL;

	// The pointer moves the focus when it moves. Off the picture there is none, and the focus stays (the
	// Wii Menu drops a point outside its projection rect: ipl::keyboard::Manager's input).
	if (in && in->pointer && !on_picture(in->x, in->y)) {
		ui->pointer_seen = 0;
	} else if (in && in->pointer && (!ui->pointer_seen || in->x != ui->last_x || in->y != ui->last_y)) {
		ui->pointer_seen = 1;
		ui->last_x = in->x;
		ui->last_y = in->y;
		out |= set_focus(ui, ku_focus_hit(ui, in->x, in->y));
	}
	for (i = 0; in && i < COUNT(dpad); ++i)
		if (in->down & dpad[i].in)
			out |= set_focus(ui, ku_focus_step(ui, dpad[i].dx, dpad[i].dy));
	// A dialog takes the D-pad, A and B (its cancel) only, and nothing of its repeats.
	down = !in ? 0 : dialog ? in->down & (KBDUI_IN_A | KBDUI_IN_B) : in->down;
	held = !in || dialog ? 0 : in->held;
	if (dialog && (down & KBDUI_IN_B)) {
		ev = merge(ev, dialog->cancel(ui));
		down &= ~(uint32_t) KBDUI_IN_A;   // closing: nothing more to press
	} else if (down & KBDUI_IN_B) {
		ev = merge(ev, act(ui, KBD_BACKSPACE));
	}
	if (down & KBDUI_IN_PLUS) {
		// Our addition: on the phone pad + goes round Abc, abc, ABC (the tabs do it on the Wii).
		if (ui->k.board == KBD_PHONE)
			ev = merge(ev, kbd_set_phone_mode(&ui->k, ui->k.mode < KBD_MODE_UPPER ? ui->k.mode + 1 : KBD_MODE_INITIAL));
		else
			ev = merge(ev, act(ui, KBD_SHIFT));
	}
	if (down & KBDUI_IN_TWO)
		ev = merge(ev, act(ui, KBD_PREDICT));
	if (down & KBDUI_IN_MINUS)
		ev = merge(ev, act(ui, KBD_NEXT_WORD));
	if ((down & KBDUI_IN_A) && ui->focus >= 0) {
		// A on the pointed pane starts its pointed time again (GUIComponent::onTrig).
		ui->pt_since = now;
		if (!busy(ui, ui->b[ui->focus].part)) {
			ev = merge(ev, press(ui, ui->focus));
			out |= KBDUI_EV_PRESSED;
		}
	} else if ((held & KBDUI_IN_A) && ui->focus >= 0 && ui->b[ui->focus].press == KU_PRESS_CAND_PAGE &&
			   ku_strip_repeat(ui)) {
		// A held on a strip arrow presses it again (UIButton::onGUIEvent, tiCandidateBox.cpp:1576-1585).
		ev = merge(ev, press(ui, ui->focus));
		out |= KBDUI_EV_PRESSED;
	}
	if (ev == KBD_EV_OK || ev == KBD_EV_CANCEL) {
		kbdui_close(ui, ev == KBD_EV_OK);
		out |= KBDUI_EV_STATE;
	} else if (ev == KBD_EV_CHANGED) {
		refresh(ui);
		out |= KBDUI_EV_CHANGED;
	}
	return out;
}

kbdui_state_t kbdui_state(const kbdui *ui) {
	return ui->state;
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
	return ui->state != KBDUI_HIDDEN && !ui->k.text.len ? ui->hint : "";
}

int kbdui_modal(const kbdui *ui) {
	return ui->state == KBDUI_HIDDEN ? -1 : ui->modal;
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
	if (ui->state == KBDUI_HIDDEN || ui->focus < 0 || ui->focus >= ui->n)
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

	if (ui->state == KBDUI_HIDDEN || ui->state == KBDUI_HIDDEN_AFTER_DISAPPEAR ||
		ui->suspended == KBDUI_SUSPENDED_HIDDEN)
		return 0;
	for (i = 0; i < COUNT(draw_order) && n < max; ++i) {
		int p = draw_order[i];

		if (!ku_part_shown(ui, p))
			continue;
		if (parts[p]->draw) {
			n += parts[p]->draw(ui, ops + n, max - n);
		} else {
			memset(&ops[n], 0, sizeof(ops[n]));
			ops[n].op = KU_OP_LAYOUT;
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
			at += lg_utf8_put(codes[k], it.text + at);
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
