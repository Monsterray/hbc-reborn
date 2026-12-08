/*
 * ku_controls.c - what the Wii Remote's buttons do (kbdui_setting.controls):
 * kbdui's own controls, the Wii Menu's, and a dialog's. Each is a table of
 * rows {button, when, command}, run in order each frame; one switch carries
 * the commands out. Public domain.
 *
 * The Wii Menu's, from the 4.3U Menu's code (README.md's Controls):
 * inputform::LayoutByNW4R::updateInput (the D-pad moves the caret),
 * updateInputCommon (Minus is backspace), updateRepeatInput (the D-pad and
 * Minus repeat), pctype::LayoutByNW4R::updateInput (B held is Shift on
 * QWERTY) and cellphonetype::EventHandler::onTiEvent (B on a phone key steps
 * back through its letters). A held on Backspace or Space repeats under both
 * kbdui's and the Menu's (pctype and cellphonetype::EventHandler::onTiEvent,
 * KU_KEY_REPEAT_*); kbdui's repeat_typing option, ours, adds every key that
 * types (repeats_held). A held on the text box's scroll arrows repeats by a
 * third rule of the Menu's (inputform::EventHandler::onTiEvent,
 * KU_ARROW_REPEAT_*: arrow_repeats_now), the strip's arrows by their own
 * (ku_strip_repeat).
 */

#include <stdio.h>
#include <string.h>

#include "ku_int.h"

/* When a row acts. */
enum {
	KU_ON_DOWN,      /* the frame its button goes down */
	KU_ON_REPEAT,    /* that frame, then while held: KU_REPEAT_FIRST frames on, then every KU_REPEAT_NEXT */
	KU_ON_HELD       /* every frame, told whether the button is held (to see its release too) */
};

typedef enum {
	KU_CMD_FOCUS_UP, KU_CMD_FOCUS_DOWN, KU_CMD_FOCUS_LEFT, KU_CMD_FOCUS_RIGHT,
	KU_CMD_CARET_UP, KU_CMD_CARET_DOWN, KU_CMD_CARET_LEFT, KU_CMD_CARET_RIGHT,
	KU_CMD_PRESS,          /* the focused button */
	KU_CMD_PRESS_BACK,     /* the focused phone key the other way (kbd_press_back) */
	KU_CMD_ARROW_REPEAT,   /* held (not down) on a strip arrow or a text box arrow: it scrolls on */
	KU_CMD_KEY_REPEAT,     /* held (not down) on a key that repeats (repeats_held), the one it went down on: pressed again */
	KU_CMD_BACKSPACE,
	KU_CMD_SHIFT,          /* Shift; on the phone pad the next tab of Abc, abc, ABC */
	KU_CMD_HOLD_SHIFT,     /* held on QWERTY: Shift while held (kbd_hold_shift) */
	KU_CMD_PREDICT,
	KU_CMD_NEXT_WORD,
	KU_CMD_CANCEL          /* the dialog's cancel: the frame's buttons end there */
} ku_cmd;

struct ku_control {
	uint32_t button;       /* one KBDUI_IN_* bit; 0 ends a table */
	uint8_t when;          /* KU_ON_*; a button has at most one KU_ON_REPEAT row */
	uint8_t cmd;           /* ku_cmd */
};

/* kbdui's own: the D-pad moves the focus; + is ours (the Menu's phone pad
 * has its tabs), and so is the T9 word on -. */
static const ku_control kbdui_table[] = {
	{ KBDUI_IN_UP, KU_ON_DOWN, KU_CMD_FOCUS_UP },
	{ KBDUI_IN_DOWN, KU_ON_DOWN, KU_CMD_FOCUS_DOWN },
	{ KBDUI_IN_LEFT, KU_ON_DOWN, KU_CMD_FOCUS_LEFT },
	{ KBDUI_IN_RIGHT, KU_ON_DOWN, KU_CMD_FOCUS_RIGHT },
	{ KBDUI_IN_B, KU_ON_DOWN, KU_CMD_BACKSPACE },
	{ KBDUI_IN_PLUS, KU_ON_DOWN, KU_CMD_SHIFT },
	{ KBDUI_IN_TWO, KU_ON_DOWN, KU_CMD_PREDICT },
	{ KBDUI_IN_MINUS, KU_ON_DOWN, KU_CMD_NEXT_WORD },
	{ KBDUI_IN_A, KU_ON_DOWN, KU_CMD_PRESS },
	{ KBDUI_IN_A, KU_ON_HELD, KU_CMD_ARROW_REPEAT },
	{ KBDUI_IN_A, KU_ON_HELD, KU_CMD_KEY_REPEAT },
	{ 0, 0, 0 },
};

/* The Wii Menu's: the pointer alone moves the focus. B held turns Shift on
 * before A's press, so a key pressed while B is held is a capital. */
static const ku_control menu_table[] = {
	{ KBDUI_IN_UP, KU_ON_REPEAT, KU_CMD_CARET_UP },
	{ KBDUI_IN_DOWN, KU_ON_REPEAT, KU_CMD_CARET_DOWN },
	{ KBDUI_IN_LEFT, KU_ON_REPEAT, KU_CMD_CARET_LEFT },
	{ KBDUI_IN_RIGHT, KU_ON_REPEAT, KU_CMD_CARET_RIGHT },
	{ KBDUI_IN_MINUS, KU_ON_REPEAT, KU_CMD_BACKSPACE },
	{ KBDUI_IN_B, KU_ON_DOWN, KU_CMD_PRESS_BACK },
	{ KBDUI_IN_B, KU_ON_HELD, KU_CMD_HOLD_SHIFT },
	{ KBDUI_IN_A, KU_ON_DOWN, KU_CMD_PRESS },
	{ KBDUI_IN_A, KU_ON_HELD, KU_CMD_ARROW_REPEAT },
	{ KBDUI_IN_A, KU_ON_HELD, KU_CMD_KEY_REPEAT },
	{ 0, 0, 0 },
};

/* A dialog (the dictionary dialog) under either controls: the D-pad between
 * its buttons, B its cancel, A a press. Nothing repeats. */
static const ku_control dialog_table[] = {
	{ KBDUI_IN_UP, KU_ON_DOWN, KU_CMD_FOCUS_UP },
	{ KBDUI_IN_DOWN, KU_ON_DOWN, KU_CMD_FOCUS_DOWN },
	{ KBDUI_IN_LEFT, KU_ON_DOWN, KU_CMD_FOCUS_LEFT },
	{ KBDUI_IN_RIGHT, KU_ON_DOWN, KU_CMD_FOCUS_RIGHT },
	{ KBDUI_IN_B, KU_ON_DOWN, KU_CMD_CANCEL },
	{ KBDUI_IN_A, KU_ON_DOWN, KU_CMD_PRESS },
	{ 0, 0, 0 },
};

/* The symbols window under the Menu's controls. The Menu's
 * EditMemoState::updateInput (4.3U 0x8143f8a0) runs updateInputCommon (-
 * is backspace, repeating) before it hands the frame to the open window, and
 * the window takes only the pointer: - deletes, the D-pad does not move the
 * caret. The D-pad moves the window's focus here, kbdui's addition for pads
 * without a pointer; B does nothing (the window has no cancel). With kbdui's
 * repeat_typing option, A held on a symbol key repeats it. */
static const ku_control menu_window_table[] = {
	{ KBDUI_IN_UP, KU_ON_DOWN, KU_CMD_FOCUS_UP },
	{ KBDUI_IN_DOWN, KU_ON_DOWN, KU_CMD_FOCUS_DOWN },
	{ KBDUI_IN_LEFT, KU_ON_DOWN, KU_CMD_FOCUS_LEFT },
	{ KBDUI_IN_RIGHT, KU_ON_DOWN, KU_CMD_FOCUS_RIGHT },
	{ KBDUI_IN_MINUS, KU_ON_REPEAT, KU_CMD_BACKSPACE },
	{ KBDUI_IN_A, KU_ON_DOWN, KU_CMD_PRESS },
	{ KBDUI_IN_A, KU_ON_HELD, KU_CMD_KEY_REPEAT },
	{ 0, 0, 0 },
};

/* One frame's run of a table. */
typedef struct {
	kbdui *ui;
	int ev;                /* kbd's event so far (ku_merge) */
	int out;               /* KBDUI_EV_* */
	int stop;              /* the rest of the table does not run */
} frame;

static int bit_of(uint32_t button) {
	int i = 0;

	while (button > 1) {
		button >>= 1;
		++i;
	}
	return i;
}

/* A repeat is due now: `first` frames after `since`, then every `next`, with
 * *done of them made so far. A late frame acts once, not once for each repeat
 * it missed. */
static int repeat_due(const kbdui *ui, uint32_t since, uint32_t *done, int first, int next) {
	int frames = (int) ((ui->now - since) * KU_FRAMES_PER_MS);

	if (frames < first + next * (int) *done)
		return 0;
	*done = (uint32_t) ((frames - first) / next + 1);
	return 1;
}

/* A KU_ON_REPEAT row's button acts again now: KU_REPEAT_FIRST frames after it
 * went down, then every KU_REPEAT_NEXT. */
static int repeats_now(kbdui *ui, int bit) {
	return repeat_due(ui, ui->ctl.down_at[bit], &ui->ctl.repeats[bit], KU_REPEAT_FIRST, KU_REPEAT_NEXT);
}

/* The keys A held repeats in the Menu (its strcmps, 4.3U 0x81415bac and table
 * entry 13 at 0x8165c050): QWERTY's Backspace and Space, the phone pad's and
 * the number pad's Backspace. */
static const char *const repeat_keys[] = { "P_key_DELETE", "P_key_SPACE", "W_CPkey_DELETE" };

/* An action that types (or deletes) one character each time: Backspace,
 * Space, and Enter where it types a line feed. */
static int action_types(const kbdui *ui, kbd_action a) {
	return a == KBD_BACKSPACE || a == KBD_SPACE || (a == KBD_ENTER && ui->k.multiline);
}

/* A held on b repeats it: the one place that says which keys do. The Menu's
 * keys always (repeat_keys). With kbdui's repeat_typing option (not the
 * Menu's) every key a press of which types one more character: a character
 * key (QWERTY, the symbols, the number pad), a phone key on the 123 tab, and
 * the actions that type (action_types). Not a phone key on a letter tab: a
 * press there steps the key's letter on (multi-tap) or adds a key to the T9
 * word, so repeating it would cycle letters every 9 frames, not type more.
 * Nothing that changes a state rather than the text (Shift, Caps, a board or
 * a tab, the toolbar, Eng, a strip word). */
static int repeats_held(const kbdui *ui, const ku_button *b) {
	const kbd_key *keys, *k;
	size_t i;

	for (i = 0; i < sizeof(repeat_keys) / sizeof(repeat_keys[0]); ++i)
		if (!strcmp(b->name, repeat_keys[i]))
			return 1;
	if (!ui->cfg->repeat_typing)
		return 0;
	if (b->press == KU_PRESS_ACTION)
		return action_types(ui, (kbd_action) b->arg);
	if (b->press != KU_PRESS_KEY || b->arg >= ku_board_keys(ui, ui->k.board, &keys))
		return 0;
	k = &keys[b->arg];
	if (k->phone >= 0)
		return ui->k.mode == KBD_MODE_123;
	return k->ch || action_types(ui, k->act);
}

/* A held on b presses it again now: b is the key A went down on (only that
 * one is dragging), a key that repeats, still pointed (KU_PT_ON), and its
 * pointed time (from A going down on it, or from the pointer coming back to
 * it) has come to the next repeat: KU_KEY_REPEAT_FIRST frames, then every
 * KU_KEY_REPEAT_EVERY. */
static int key_repeats_now(kbdui *ui, const ku_button *b) {
	if (ui->pt != KU_PT_ON || !ui->ctl.drag_name[0] || b->part != ui->ctl.drag_part || strcmp(b->name, ui->ctl.drag_name) ||
		!repeats_held(ui, b))
		return 0;
	if (ui->ctl.drag_since != ui->pt_since) {
		ui->ctl.drag_since = ui->pt_since;   // pointed again since: the wait starts over
		ui->ctl.drag_repeats = 0;
	}
	return repeat_due(ui, ui->pt_since, &ui->ctl.drag_repeats, KU_KEY_REPEAT_FIRST, KU_KEY_REPEAT_EVERY);
}

/* The third rule, the Menu's for the text box's scroll arrows
 * (inputform::EventHandler::onTiEvent, 4.3U 0x814274B0): A held on the
 * focused arrow scrolls again when the arrow is still pointed (KU_PT_ON)
 * and its pointed time (from the point-in, or from A going down on it) has
 * come to the next repeat: KU_ARROW_REPEAT_FIRST frames (the Menu's > 59),
 * then every KU_ARROW_REPEAT_EVERY (its multiples of 20). Unlike a key's, A
 * need not have gone down on it (the Menu checks no mbDragging there). The
 * repeat does not wait for a scroll running: doScroll does nothing then (and
 * 15 frames end before the next 20 come). */
static int arrow_repeats_now(kbdui *ui, const ku_button *b) {
	if (ui->pt != KU_PT_ON || b->press != KU_PRESS_BOX_SCROLL)
		return 0;
	if (ui->ctl.arrow_since != ui->pt_since) {
		ui->ctl.arrow_since = ui->pt_since;   // pointed again since: the wait starts over
		ui->ctl.arrow_repeats = 0;
	}
	return repeat_due(ui, ui->pt_since, &ui->ctl.arrow_repeats, KU_ARROW_REPEAT_FIRST, KU_ARROW_REPEAT_EVERY);
}

static void kbd_event(frame *f, int ev) {
	f->ev = ku_merge(f->ev, ev);
}

/* Presses the focused button (back: the other way), as A going down and each
 * repeat of A held do: its Pushed and what it does, the same either way. What
 * the press asked for (KU_ASK_NONE when the button takes no press now). */
static ku_ask press(frame *f, int back) {
	kbdui *ui = f->ui;
	ku_ask ask;

	if (ku_busy(ui, ui->b[ui->focus].part))
		return KU_ASK_NONE;
	ask = ku_ask_button(ui, &ui->b[ui->focus]);
	kbd_event(f, ku_press_button(ui, ui->focus, back));
	f->out |= KBDUI_EV_PRESSED;
	return ask;
}

/* A or B going down on the focused button: it starts the pointed pane's
 * pointed time again (GUIComponent::onTrig), and A makes it the key A held
 * repeats (mbDragging), then presses it. */
static ku_ask press_focus(frame *f, int back) {
	kbdui *ui = f->ui;
	const ku_button *b = &ui->b[ui->focus];

	ui->pt_since = ui->now;
	if (!back) {
		ui->ctl.drag_part = b->part;
		snprintf(ui->ctl.drag_name, sizeof(ui->ctl.drag_name), "%s", b->name);
		ui->ctl.drag_since = ui->pt_since;
		ui->ctl.drag_repeats = 0;
	}
	return press(f, back);
}

/* The Menu's Right: the caret right, or at the end of a letter (with nothing
 * being formed) a space; inside a phone pad's letter or word it settles it
 * (the Menu's onHKBCtrlCode(32) is not traced). */
static int caret_right(kbdui *ui) {
	const kbd *k = &ui->k;

	if (ui->cfg->space_by_right && !k->composing && k->text.cursor == k->text.len)
		return ku_act(ui, KBD_SPACE);
	return ku_act(ui, KBD_RIGHT);
}

/* What a command may have to be undone to: the keyboard and its text, and the
 * rows the text laid out into, kept only where the row limit refuses a key
 * whole (refuse_past_limit). */
typedef struct {
	int kept, rows;
	kbd k;
	char text[KU_TEXT_BYTES];
} ku_undo;

static void undo_save(kbdui *ui, ku_undo *u) {
	u->kept = ui->cfg->rows && ui->cfg->refuse_past_limit;
	if (u->kept) {
		u->k = ui->k;
		memcpy(u->text, ui->text, ui->k.text.len + 1);
		u->rows = ku_box_count(ui);
	}
}

/* The row limit, after every command that changed the text (the Menu's
 * LayoutByNW4R::onCommand, 4.3U 0x81426f10: isOverRowLimit, then setLength
 * and SE 8): a text that lays out into more rows than the field's limit is
 * cut where the next row would start (the character limit's rule: typed
 * mid-text, the end falls off), and the limit's REFUSED follows the key's
 * own event, as for the character limit. With refuse_past_limit the
 * command's change is undone whole instead, when it took the text past the
 * limit or further past it (more rows than before): a text already over it
 * (a prefilled field's) takes a change that leaves it no more rows, uncut,
 * so a Backspace deletes it back under the limit. kbd's limit_hits counts
 * a cut or a refusal (ku_feedback_after's cue). */
static void row_limit(kbdui *ui, const ku_snap *before, const ku_undo *u) {
	ku_snap now;
	size_t at;

	if (!ui->cfg->rows)
		return;
	ku_snap_take(ui, &now);
	if ((now.text == before->text && now.len == before->len) || !ku_box_over(ui, &at))
		return;
	if (u->kept && ku_box_count(ui) <= u->rows)
		return;
	if (u->kept) {
		ui->k = u->k;   // its text.buf is ui->text still
		memcpy(ui->text, u->text, u->k.text.len + 1);
	} else {
		kbd_cut(&ui->k, at);
	}
	++ui->k.text.limit_hits;
}

/* Command cmd of a row: held and down say what its button does this frame.
 * Its feedback comes from what it changed and what it asked for. */
static void run(frame *f, ku_cmd cmd, int held, int down) {
	static const int step[4][2] = { { 0, -1 }, { 0, 1 }, { -1, 0 }, { 1, 0 } };
	kbdui *ui = f->ui;
	const ku_button *b = ui->focus >= 0 ? &ui->b[ui->focus] : NULL;
	ku_ask ask = KU_ASK_NONE;
	ku_snap before;
	ku_undo undo;

	ku_snap_take(ui, &before);
	undo_save(ui, &undo);
	switch (cmd) {
	case KU_CMD_FOCUS_UP:
	case KU_CMD_FOCUS_DOWN:
	case KU_CMD_FOCUS_LEFT:
	case KU_CMD_FOCUS_RIGHT:
		// Ours: with the pointer on no button nothing is shown, so the first step shows the focus where it is
		// (a button the D-pad may have), and the next ones move it.
		if (ui->pt == KU_PT_OUT && b && !b->pointer_only)
			f->out |= ku_set_focus(ui, ui->focus, 0);
		else
			f->out |= ku_set_focus(ui, ku_focus_step(ui, step[cmd - KU_CMD_FOCUS_UP][0],
													 step[cmd - KU_CMD_FOCUS_UP][1]), 0);
		break;
	case KU_CMD_CARET_UP:
	case KU_CMD_CARET_DOWN:
		// By the text box's displayed rows (the text's lines where it has none); nothing while a letter or a word
		// is being formed (the Menu's Zi composition).
		if (!ui->k.composing) {
			ask = KU_ASK_CARET;
			kbd_event(f, ku_box_row_move(ui, cmd == KU_CMD_CARET_UP ? -1 : 1));
		}
		break;
	case KU_CMD_CARET_LEFT:
		ask = KU_ASK_CARET;
		kbd_event(f, ku_act(ui, KBD_LEFT));
		break;
	case KU_CMD_CARET_RIGHT:
		ask = KU_ASK_CARET;   // a space typed at the end is the text's change: TYPE
		kbd_event(f, caret_right(ui));
		break;
	case KU_CMD_PRESS:
		// The pointer on no button: nothing is pressed (the Menu's GUIManager::update sends ON_TRIG only to the
		// pointed component, 4.3U 0x814461f0).
		if (b && ui->pt != KU_PT_OUT)
			ask = press_focus(f, 0);
		break;
	case KU_CMD_PRESS_BACK:
		// Only the phone pad's typing keys (the Menu's B_CPkey_00..11); on QWERTY B is Shift, not a press.
		if (b && ui->pt != KU_PT_OUT && b->part == KBDUI_PART_PHONE && b->press == KU_PRESS_KEY)
			ask = press_focus(f, 1);
		break;
	case KU_CMD_ARROW_REPEAT:
		// A held on a strip arrow presses it again (UIButton::onGUIEvent, tiCandidateBox.cpp:1576-1585), and on a
		// text box arrow by the Menu's arrow rule (arrow_repeats_now): its Pushed and its scroll, as A down.
		if (held && !down && b && ui->pt == KU_PT_ON &&
				((b->press == KU_PRESS_CAND_PAGE && ku_strip_repeat(ui)) || arrow_repeats_now(ui, b))) {
			kbd_event(f, ku_press_button(ui, ui->focus, 0));
			f->out |= KBDUI_EV_PRESSED;
		}
		break;
	case KU_CMD_KEY_REPEAT:
		// Each repeat is a fresh press (4.3U 0x81415c5c, 0x8141b904): the same Pushed from its frame 0, command
		// and feedback, but not onTrig: the pointed time goes on. A let go: no key is dragging any more.
		if (!held)
			ui->ctl.drag_name[0] = 0;
		else if (!down && b && key_repeats_now(ui, b))
			ask = press(f, 0);
		break;
	case KU_CMD_BACKSPACE:
		ask = KU_ASK_DELETE;
		kbd_event(f, ku_act(ui, KBD_BACKSPACE));
		break;
	case KU_CMD_SHIFT:
		// Our addition: on the phone pad + goes round Abc, abc, ABC (the tabs do it on the Wii), with a tab's MODE.
		if (ui->k.board == KBD_PHONE) {
			ask = KU_ASK_MODE;
			kbd_event(f, kbd_set_phone_mode(&ui->k, ui->k.mode < KBD_MODE_UPPER ? ui->k.mode + 1 : KBD_MODE_INITIAL));
		} else
			kbd_event(f, ku_act(ui, KBD_SHIFT));
		break;
	case KU_CMD_HOLD_SHIFT:
		// Let go, or no longer on QWERTY (the symbols window, the phone pad): Shift goes off. B going down turns
		// it on even when it is lit already (the Menu's updateInput sends event 10 again).
		held = held && ui->k.board == KBD_QWERTY && ku_action_allowed(ui, KBD_SHIFT);
		if (held && down)
			ku_qwerty_cause(ui, KBD_SHIFT, KU_CAUSE_B);
		kbd_event(f, kbd_hold_shift(&ui->k, held));
		break;
	case KU_CMD_PREDICT:
		kbd_event(f, ku_act(ui, KBD_PREDICT));
		break;
	case KU_CMD_NEXT_WORD:
		ask = KU_ASK_WORD;
		kbd_event(f, ku_act(ui, KBD_NEXT_WORD));
		break;
	case KU_CMD_CANCEL:
		if (ku_dialog(ui)) {
			kbd_event(f, ku_dialog(ui)->cancel(ui));
			f->stop = 1;   // closing: nothing more to press
		}
		break;
	}
	row_limit(ui, &before, &undo);
	// An edit or a caret move, changed or not: the text box's window follows the caret (meScrollFlag).
	if (ask == KU_ASK_INPUT || ask == KU_ASK_DELETE || ask == KU_ASK_CARET || ask == KU_ASK_WORD)
		ui->box.follow = 1;
	ku_feedback_after(ui, &before, ask);
}

void ku_controls_reset(kbdui *ui) {
	memset(&ui->ctl, 0, sizeof(ui->ctl));
	kbd_hold_shift(&ui->k, 0);
}

int ku_controls_run(kbdui *ui, const kbdui_input *in, int *ev) {
	const ku_control *table, *c;
	uint32_t down = in ? in->down : 0, held = in ? in->held | in->down : 0;
	frame f = { ui, *ev, 0, 0 };
	int i;

	// What turned Shift or Caps on or off is this frame's: one no refresh took (nothing changed) is stale.
	memset(ui->qwerty.cause, 0, sizeof(ui->qwerty.cause));
	// The Menu's EditMemoState::updateInput: a dialog open takes the whole frame; the symbols window lets - delete
	// first, then takes the rest.
	if (ku_dialog(ui))
		table = dialog_table;
	else if (ui->modal >= 0 && ui->set.controls == KBDUI_CONTROLS_MENU)
		table = menu_window_table;
	else
		table = ui->set.controls == KBDUI_CONTROLS_MENU ? menu_table : kbdui_table;
	// Another table takes over (a dialog opens or closes): what was held under the last one is let go.
	if (table != ui->ctl.table) {
		ui->ctl.table = table;
		ui->ctl.armed = 0;
		ui->ctl.drag_name[0] = 0;
		kbd_event(&f, kbd_hold_shift(&ui->k, 0));
	}
	ui->ctl.armed = (ui->ctl.armed & held) | down;
	for (i = 0; i < KU_BUTTON_BITS; ++i)
		if (down & (1u << i)) {
			ui->ctl.down_at[i] = ui->now;
			ui->ctl.repeats[i] = 0;
		}
	for (c = table; c->button && !f.stop; ++c) {
		int is_down = (down & c->button) != 0, is_held = (ui->ctl.armed & c->button) != 0;

		switch (c->when) {
		case KU_ON_DOWN:
			if (is_down)
				run(&f, (ku_cmd) c->cmd, 1, 1);
			break;
		case KU_ON_REPEAT:
			if (is_down || (is_held && repeats_now(ui, bit_of(c->button))))
				run(&f, (ku_cmd) c->cmd, 1, is_down);
			break;
		default:
			run(&f, (ku_cmd) c->cmd, is_held, is_down);
			break;
		}
	}
	*ev = f.ev;
	return f.out;
}
