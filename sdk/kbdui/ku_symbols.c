/*
 * ku_symbols.c - kbdui's symbols window (fs_signWindow_a): 10 pages of 5 x 4
 * symbols over the board, the page arrows, "n/10" and Close. Modal: while it
 * is open only its buttons work. Public domain.
 */

#include <stdio.h>
#include <string.h>

#include "ku_int.h"

#define P KBDUI_PART_SYMBOLS
#define KEYS 20   /* P_SGNkey_00..19: 5 x 4 */

/* The Wii's own thick arrows in the system font's private range (U+E01A,
 * U+E019): the font has no U+25C0/U+25B6. */
#define ARROW_PREV "\xee\x80\x9a"
#define ARROW_NEXT "\xee\x80\x99"

/* The font has no U+03D2 (Greek upsilon with hook, page 9): its look-alike stands in. */
#define NO_GLYPH 0x3D2
#define NO_GLYPH_STANDIN 'Y'

static int shown(const kbdui *ui) {
	return ui->k.board == KBD_SYMBOLS;
}

static void sync(kbdui *ui, int fresh) {
	lg_layout *l = ku_layout(ui, P);
	const kbd_key *keys;
	char s[16];
	int n = ku_board_keys(ui, KBD_SYMBOLS, &keys), i;

	if (fresh)   // the window opens as the Wii's does: it fades in and grows to full size
		ku_play(&ui->pl, l, "fs_signWindow_a_SGN_FADE-IN", NULL, NULL, ui->now);
	lg_hide(l, "N_SGNkeyall_01", 1);    // the second set of keys, for the page slide
	lg_hide(l, "N_SGN_Bound_ALL", 1);   // the hit panes' group
	for (i = 0; i < n && i < KEYS; ++i) {
		s[kbd_utf8_put(keys[i].ch == NO_GLYPH ? NO_GLYPH_STANDIN : keys[i].ch, s)] = 0;
		ku_textf(l, "T_SGNkey_%02d", i, s);
		ku_button_addf(ui, P, "P_SGNkey_%02d", i, KU_K_SIGN_KEY, KU_PRESS_KEY, i);
	}
	lg_text(l, "T_SGNkey_close", "Close");
	lg_text(l, "T_SGNkey_prev", ARROW_PREV);
	lg_text(l, "T_SGNkey_next", ARROW_NEXT);
	snprintf(s, sizeof(s), "%d/%d", ui->k.page + 1, kbd_symbol_pages());
	lg_text(l, "T_SGN_pageNumber", s);
	ku_button_add(ui, P, "P_SGNkey_close", KU_K_SIGN_KEY, KU_PRESS_ACTION,
				  ui->under == KBD_PHONE ? KBD_TO_PHONE : KBD_TO_QWERTY);
	ku_button_add(ui, P, "P_SGNkey_prev", KU_K_SIGN_KEY, KU_PRESS_ACTION, KBD_PREV_PAGE);
	ku_button_add(ui, P, "P_SGNkey_next", KU_K_SIGN_KEY, KU_PRESS_ACTION, KBD_NEXT_PAGE);
}

/* Laid out again before it is drawn: its opening animation scales it. */
static int draw(kbdui *ui, ku_op *ops, int max) {
	(void) ui;
	if (max < 1)
		return 0;
	memset(ops, 0, sizeof(*ops));
	ops->op = KU_OP_LAYOUT;
	ops->part = P;
	ops->relayout = 1;
	return 1;
}

const ku_part ku_part_symbols = {
	.name = "symbols",
	.layout = "fs_signWindow_a",
	.opaque = 1,          // drawn as its opening animation leaves it
	.modal = 1,
	.focus = "P_SGNkey_00",
	.shown = shown,
	.sync = sync,
	.draw = draw,
};
