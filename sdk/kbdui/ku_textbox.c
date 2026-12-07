/*
 * ku_textbox.c - kbdui's text box (fs_VK_textBox_a): the text being typed,
 * its end when it is long, and the Wii's red caret. The big box
 * (ku_bigbox.c) shows its text the same way. Public domain.
 */

#include <string.h>

#include "ku_int.h"

/* The end of the text the box shows: the box's two lines (T_2l_TextBox) hold
 * about this many bytes of the system font's Latin text (kbdtest.c's choice
 * since 2026-11-22; the box does not scroll yet). */
#define TAIL_BYTES 70

/* The caret: the Wii draws a red bar (recording 2026-11-27), 2.5 units of the
 * plane wide, a unit left of the glyph cell it stands before. */
#define CARET_RGBA 0xC8203CFFu

/* The typed text's colour in the normal box (lytgx: a tint replaces a text's colour). */
#define TEXT_RGBA 0x0072FFFFu
#define CARET_W 2.5f
#define CARET_DX -1.0f

int ku_textbox_tail(const kbd_text *t, uint32_t mask, char *s, size_t size, int *caret) {
	size_t from = t->len > TAIL_BYTES ? t->len - TAIL_BYTES : 0, i, at = 0;
	int points = 0;

	*caret = -1;
	while (from && ((uint8_t) t->buf[from] & 0xC0) == 0x80)
		++from;   // start on a character
	for (i = from; i <= t->len && at + 4 < size; ++i) {
		int first = i < t->len && ((uint8_t) t->buf[i] & 0xC0) != 0x80;

		if (i == t->cursor)
			*caret = points;
		if (i == t->len)
			break;
		if (!mask)
			s[at++] = t->buf[i];
		else if (first)
			at += (size_t) kbd_utf8_put(mask, s + at);   // one mask character for each of the text's
		points += first;
	}
	s[at] = 0;
	return (int) at;
}

void ku_box_sync(kbdui *ui, int part) {
	lg_layout *l = ku_layout(ui, part);
	char s[160];

	ku_textbox_tail(&ui->k.text, ui->cfg->secret ? KU_SECRET_CHAR : 0, s, sizeof(s), &ui->box.caret);
	lg_text(l, KU_BOX_TEXT, s);
	// The hint where the text goes, in the file's grey (T_title_text: 0xBEBEBE over 0xC4C4C4), while
	// the text is empty: the Wii Menu's title text as its parental PIN uses it (iplParentalDialog.cpp,
	// stt_wait_input: the title set while the PIN is empty, cleared once it is not). Not kbdui_hint: the
	// start syncs the parts before the state leaves HIDDEN.
	lg_text(l, KU_BOX_HINT, ui->k.text.len ? "" : ui->hint);
}

int ku_box_draw(kbdui *ui, int part, ku_op *ops, int max) {
	lg_layout *l = ku_layout(ui, part);
	lg_rect c;
	int n = 0;

	if (max < 1)
		return 0;
	memset(ops, 0, (max < 2 ? 1 : 2) * sizeof(*ops));
	ops[n].op = KU_OP_LAYOUT;
	ops[n++].part = part;
	if (max >= 2 && ui->box.caret >= 0 && ui->art->caret &&
			!ui->art->caret(ui->art->caret_ctx, l, KU_BOX_TEXT, ui->box.caret, &c)) {
		ops[n].op = KU_OP_RECT;
		ops[n].part = part;
		ops[n].pane = "(caret)";
		// The caret's place is on the screen (the text's); its size is measured in the plane.
		ops[n].r = (lg_rect) { c.x + CARET_DX * l->stretch, c.y, CARET_W * l->stretch, c.h };
		// It fades with the box as the keyboard appears and disappears (its place moves with the box already).
		ops[n++].rgba = (CARET_RGBA & ~0xFFu) | (uint32_t) ((CARET_RGBA & 0xFFu) * ui->tr_fade + 0.5f);
	}
	return n;
}

static void sync(kbdui *ui, int fresh) {
	lg_layout *l = ku_layout(ui, KBDUI_PART_TEXTBOX);

	(void) fresh;
	lg_hide(l, "N_txt_scrl", 1);       // the scroll bar: the box does not scroll yet
	// The typed text is the big box's blue, not the file's dark grey 0x404040: the Menu sets it in code
	// (frames of the 4.3U Menu, big_text_frames_2026-12-06.md: (0, 114, 255) in both boxes).
	lg_tint(l, KU_BOX_TEXT, TEXT_RGBA);
	ku_box_sync(ui, KBDUI_PART_TEXTBOX);
}

static int draw(kbdui *ui, ku_op *ops, int max) {
	return ku_box_draw(ui, KBDUI_PART_TEXTBOX, ops, max);
}

const ku_part ku_part_textbox = {
	.name = "textbox",
	.layout = "fs_VK_textBox_a",
	.sync = sync,
	.draw = draw,
};
