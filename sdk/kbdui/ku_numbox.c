/*
 * ku_numbox.c - kbdui's number box (fs_VK_textBox_b): the one-line box of the
 * number entry (the Address Book's Wii number, the parental PIN), with the
 * three separator bars that split a 16-digit Wii number into fours, the
 * digits (masked in a secret field) and the red caret. The Wii Menu shows it
 * over the phone pad's digit keys (recording 2026-11-27). Public domain.
 */

#include "ku_int.h"

#define P KBDUI_PART_NUMBOX

/* The file's groups for the other regions' fonts (Korean, Chinese: their own
 * bars and text panes), its scroll arrows and its title, which the US Wii
 * does not show: the box is the bars (N_separateBarAll, P_sprtBar_00..02)
 * and the text, in N_JPNUSAEUR. */
static const char *const hidden[] = { "N_KOR", "N_CHN", "N_txt_scrl", "N_Title_text_ALL" };

static void sync(kbdui *ui, int fresh) {
	lg_layout *l = ku_layout(ui, P);

	(void) fresh;
	ku_hide_all(l, hidden, (int) (sizeof(hidden) / sizeof(hidden[0])));
	ku_box_sync(ui, P);
}

static int draw(kbdui *ui, ku_op *ops, int max) {
	return ku_box_draw(ui, P, ops, max);
}

const ku_part ku_part_numbox = {
	.name = "numbox",
	.layout = "fs_VK_textBox_b",
	.place = ku_place_numbox,
	.sync = sync,
	.draw = draw,
};
