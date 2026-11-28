/*
 * ku_textbox.c - kbdui's text box (fs_VK_textBox_a): the text being typed,
 * its end when it is long, and the Wii's red caret. Public domain.
 */

#include <string.h>

#include "ku_int.h"

/* The end of the text the box shows: the box's two lines (T_2l_TextBox) hold
 * about this many bytes of the system font's Latin text (kbdtest.c's choice
 * since 2026-11-22; the box does not scroll yet). */
#define TAIL_BYTES 70

/* The caret: the Wii draws a red bar (recording 2026-11-27), 2.5 units wide,
 * a unit left of the glyph cell it stands before. */
#define CARET_RGBA 0xC8203CFFu
#define CARET_W 2.5f
#define CARET_DX -1.0f

int ku_textbox_tail(const kbd_text *t, char *s, size_t size, int *caret) {
	size_t from = t->len > TAIL_BYTES ? t->len - TAIL_BYTES : 0, i, at = 0;
	int points = 0;

	*caret = -1;
	while (from && ((uint8_t) t->buf[from] & 0xC0) == 0x80)
		++from;   // start on a character
	for (i = from; i <= t->len && at + 4 < size; ++i) {
		if (i == t->cursor)
			*caret = points;
		if (i < t->len) {
			s[at++] = t->buf[i];
			if (((uint8_t) t->buf[i] & 0xC0) != 0x80)
				++points;
		}
	}
	s[at] = 0;
	return (int) at;
}

static void sync(kbdui *ui, int fresh) {
	lg_layout *l = ku_layout(ui, KBDUI_PART_TEXTBOX);
	char s[160];

	(void) fresh;
	lg_hide(l, "N_txt_scrl", 1);       // the scroll bar: the box does not scroll yet
	lg_text(l, "T_title_text", "");    // a title the caller could set
	ku_textbox_tail(&ui->k.text, s, sizeof(s), &ui->box.caret);
	lg_text(l, "T_2l_TextBox", s);
}

static int draw(kbdui *ui, ku_op *ops, int max) {
	lg_rect c;
	int n = 0;

	if (max < 1)
		return 0;
	memset(ops, 0, (max < 2 ? 1 : 2) * sizeof(*ops));
	ops[n].op = KU_OP_LAYOUT;
	ops[n++].part = KBDUI_PART_TEXTBOX;
	if (max >= 2 && ui->box.caret >= 0 && ui->art->caret &&
			!ui->art->caret(ui->art->caret_ctx, ku_layout(ui, KBDUI_PART_TEXTBOX), "T_2l_TextBox", ui->box.caret, &c)) {
		ops[n].op = KU_OP_RECT;
		ops[n].part = KBDUI_PART_TEXTBOX;
		ops[n].pane = "(caret)";
		ops[n].r = (lg_rect) { c.x + CARET_DX, c.y, CARET_W, c.h };
		ops[n++].rgba = CARET_RGBA;
	}
	return n;
}

const ku_part ku_part_textbox = {
	.name = "textbox",
	.layout = "fs_VK_textBox_a",
	.sync = sync,
	.draw = draw,
};
