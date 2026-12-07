/*
 * ku_feedback.c - the events an app plays its sounds and rumble by
 * (kbdui_feedback_next), the Wii Menu's onSE observer as a queue. Public
 * domain.
 *
 * Each command of a controls table (ku_controls.c) takes a snapshot first,
 * then says what it asked for (ku_ask): the events come from what changed,
 * read in the light of the ask. A backspace that changed the text is DELETE,
 * one that changed nothing is REFUSED; a caret move that moved nothing is
 * CARET_EDGE; a key the text did not take, or one that went in mid-text
 * and made the limit cut the text's end (sdk/kbd's limit_hits), is TYPE
 * then REFUSED, as the Menu's key past the limit; a phone tab is MODE even
 * when it was lit. So the parts and sdk/kbd report nothing themselves (kbd
 * only counts its limit's hits), and every way of doing a thing (a key, a toolbar button, the D-pad, B held) gives the
 * same event. The focus (ku_set_focus), the start (OPEN) and the close (OK,
 * CANCEL) push theirs directly.
 */

#include "ku_int.h"

static const char *const names[KBDUI_FB_KINDS] = {
	[KBDUI_FB_OPEN] = "open",
	[KBDUI_FB_FOCUS] = "focus",
	[KBDUI_FB_TYPE] = "type",
	[KBDUI_FB_DELETE] = "delete",
	[KBDUI_FB_REFUSED] = "refused",
	[KBDUI_FB_CARET] = "caret",
	[KBDUI_FB_CARET_EDGE] = "caret_edge",
	[KBDUI_FB_SHIFT] = "shift",
	[KBDUI_FB_MODE] = "mode",
	[KBDUI_FB_BOARD] = "board",
	[KBDUI_FB_WINDOW_OPEN] = "window_open",
	[KBDUI_FB_WINDOW_CLOSE] = "window_close",
	[KBDUI_FB_PAGE] = "page",
	[KBDUI_FB_SCROLL] = "scroll",
	[KBDUI_FB_WORD] = "word",
	[KBDUI_FB_PREDICT] = "predict",
	[KBDUI_FB_DICT] = "dict",
	[KBDUI_FB_OK] = "ok",
	[KBDUI_FB_CANCEL] = "cancel",
};

const char *kbdui_feedback_name(kbdui_fb_kind k) {
	return (unsigned) k < KBDUI_FB_KINDS ? names[k] : "";
}

/* The Menu rumbles when the pointer comes onto a button; it has no D-pad
 * focus. kbdui's D-pad focus (its own controls, a dialog, the symbols window)
 * keeps the sound and, by kbdui's choice, gives no rumble: the step is felt in
 * the thumb already, and a pad without a pointer (a GameCube pad, a Classic
 * Controller with the remote held flat) often has no motor to pulse. */
int kbdui_feedback_rumbles(const kbdui_feedback *fb) {
	return fb->kind == KBDUI_FB_FOCUS && fb->arg == 1;
}

/* ---- The queue ---- */

void ku_feedback_clear(kbdui *ui) {
	ui->fb.head = ui->fb.count = 0;
}

void ku_feedback_push(kbdui *ui, kbdui_fb_kind kind, int arg) {
	kbdui_feedback *at;

	if (ui->fb.count == KBDUI_FEEDBACK_MAX) {
		// Full: the oldest goes, so what the user just did is heard.
		ui->fb.head = (ui->fb.head + 1) % KBDUI_FEEDBACK_MAX;
		--ui->fb.count;
	}
	at = &ui->fb.q[(ui->fb.head + ui->fb.count++) % KBDUI_FEEDBACK_MAX];
	at->kind = kind;
	at->arg = arg;
}

int kbdui_feedback_next(kbdui *ui, kbdui_feedback *out) {
	if (!ui->fb.count)
		return 0;
	*out = ui->fb.q[ui->fb.head];
	ui->fb.head = (ui->fb.head + 1) % KBDUI_FEEDBACK_MAX;
	--ui->fb.count;
	return 1;
}

/* ---- What a command asked for ---- */

ku_ask ku_ask_action(const kbdui *ui, kbd_action a) {
	switch (a) {
	case KBD_SPACE:
		return KU_ASK_INPUT;
	case KBD_ENTER:
		return ui->k.multiline ? KU_ASK_INPUT : KU_ASK_NONE;   // else it is OK
	case KBD_BACKSPACE:
	case KBD_DELETE:
		return KU_ASK_DELETE;
	case KBD_LEFT:
	case KBD_RIGHT:
	case KBD_HOME:
	case KBD_END:
	case KBD_UP:
	case KBD_DOWN:
		return KU_ASK_CARET;
	case KBD_NEXT_WORD:
		return KU_ASK_WORD;
	default:
		return KU_ASK_NONE;
	}
}

ku_ask ku_ask_button(const kbdui *ui, const ku_button *b) {
	const kbd_key *keys;

	switch (b->press) {
	case KU_PRESS_KEY:
		// A character or phone key, or one with an action (the phone pad's Eng and More, the digits' backspace).
		if (b->arg >= ku_board_keys(ui, ui->k.board, &keys))
			return KU_ASK_NONE;
		return keys[b->arg].ch || keys[b->arg].phone >= 0 ? KU_ASK_INPUT : ku_ask_action(ui, keys[b->arg].act);
	case KU_PRESS_ACTION:
		return ku_ask_action(ui, (kbd_action) b->arg);
	case KU_PRESS_CANDIDATE:
		return KU_ASK_WORD;
	case KU_PRESS_DICT:
		return KU_ASK_DICT;
	case KU_PRESS_PHONE_MODE:
		return KU_ASK_MODE;   // the Menu's tabs sound on every press, the lit one's too
	default:
		return KU_ASK_NONE;   // a strip arrow: its change speaks
	}
}

/* ---- What changed ---- */

/* FNV-1a over the text: a phone key's next letter (a -> b) changes neither the
 * length nor the caret. */
static uint32_t hash(const kbd_text *t) {
	uint32_t h = 2166136261u;
	size_t i;

	for (i = 0; i < t->len; ++i)
		h = (h ^ (uint8_t) t->buf[i]) * 16777619u;
	return h;
}

void ku_snap_take(const kbdui *ui, ku_snap *s) {
	const kbd *k = &ui->k;

	s->text = hash(&k->text);
	s->len = k->text.len;
	s->cursor = k->text.cursor;
	s->limit_hits = k->text.limit_hits;
	s->board = k->board;
	s->layer = kbd_layer(k);
	s->mode = k->mode;
	s->page = k->page;
	s->predict = k->predict;
	s->scrolling = ui->strip.scroll.on;
	s->dict_phase = ui->dict.phase;
}

void ku_feedback_after(kbdui *ui, const ku_snap *was, ku_ask ask) {
	ku_snap now;
	int typed, limited;

	ku_snap_take(ui, &now);
	typed = now.text != was->text || now.len != was->len;
	// The limit cut the text back (the Menu's rule) or refused the change (refuse_past_limit): sdk/kbd counts it.
	limited = now.limit_hits != was->limit_hits;
	// What was asked for first: it is what the user did; the rest follows from it.
	if (typed) {
		if (ask == KU_ASK_WORD)
			ku_feedback_push(ui, KBDUI_FB_WORD, 0);
		else if (ask == KU_ASK_DELETE || (ask != KU_ASK_INPUT && now.len < was->len))
			ku_feedback_push(ui, KBDUI_FB_DELETE, 0);
		else
			ku_feedback_push(ui, KBDUI_FB_TYPE, 0);   // a key, Right's space, Enter's line feed
	} else if (ask == KU_ASK_INPUT) {
		// The Menu plays a key's SE 10 before it inserts, then SE 8 when the text went past its limit and was cut
		// back (inputform::LayoutByNW4R::onCommand, 4.3U 0x81426d9c): TYPE, then REFUSED. The same for a key the
		// text refused whole (refuse_past_limit, or the row limit's Enter).
		ku_feedback_push(ui, KBDUI_FB_TYPE, 0);
		limited = 1;
	} else if (ask == KU_ASK_DELETE) {
		ku_feedback_push(ui, KBDUI_FB_REFUSED, KBDUI_REFUSED_DELETE);
	} else if (ask == KU_ASK_CARET) {
		ku_feedback_push(ui, now.cursor != was->cursor ? KBDUI_FB_CARET : KBDUI_FB_CARET_EDGE, 0);
	}
	// After the key's own event: typed mid-text the character went in and the end was cut (the Menu's SE 8 for the
	// cut), at the end or under refuse_past_limit nothing changed. A candidate cut to the limit is WORD then this.
	if (limited)
		ku_feedback_push(ui, KBDUI_FB_REFUSED, KBDUI_REFUSED_INPUT);
	// On QWERTY only (another board sets its own case: that is the board's change). A letter typed uses up a
	// one-shot Shift: that is the key's, not a Shift of its own.
	if (!typed && now.layer != was->layer && now.board == KBD_QWERTY && was->board == KBD_QWERTY)
		ku_feedback_push(ui, KBDUI_FB_SHIFT, now.layer);
	if (now.board != was->board) {
		if (now.board == KBD_SYMBOLS)
			ku_feedback_push(ui, KBDUI_FB_WINDOW_OPEN, KBDUI_PART_SYMBOLS);
		else if (was->board == KBD_SYMBOLS)
			ku_feedback_push(ui, KBDUI_FB_WINDOW_CLOSE, KBDUI_PART_SYMBOLS);
		else
			ku_feedback_push(ui, KBDUI_FB_BOARD, now.board);
	}
	if (now.mode != was->mode || ask == KU_ASK_MODE)
		ku_feedback_push(ui, KBDUI_FB_MODE, now.mode);
	if (now.page != was->page)
		ku_feedback_push(ui, KBDUI_FB_PAGE, now.page);
	if (now.predict != was->predict)
		ku_feedback_push(ui, KBDUI_FB_PREDICT, now.predict != 0);
	if (now.scrolling && !was->scrolling)
		ku_feedback_push(ui, KBDUI_FB_SCROLL, ui->strip.scroll.diff < 0 ? -1 : 1);
	if (now.dict_phase != was->dict_phase) {
		if (was->dict_phase == KU_DICT_CLOSED)
			ku_feedback_push(ui, KBDUI_FB_WINDOW_OPEN, KBDUI_PART_DICT);
		else if (now.dict_phase == KU_DICT_CLOSING)
			ku_feedback_push(ui, ask == KU_ASK_DICT ? KBDUI_FB_DICT : KBDUI_FB_WINDOW_CLOSE,
							 ask == KU_ASK_DICT ? ui->dict.cur : KBDUI_PART_DICT);
	}
}
