/*
 * ku_bigbox.c - kbdui's big box (fs_VK_textBox_b): the Wii Menu's BigText
 * input form. One line in a big blue font, centred, for the console's
 * nickname and the Address Book's nickname (the "big text" options) and
 * every number field (the number pad: a port, a PIN, an IP address, the Wii
 * Number). Its three separator bars split a 16-digit Wii Number into fours
 * (the separators option). The text is masked in a secret field, with the
 * red caret and the hint, as in the normal box. Public domain.
 */

#include <stdio.h>
#include <string.h>

#include "ku_int.h"

#define P KBDUI_PART_BIGBOX

/* The file's groups for the other regions' fonts (Korean, Chinese: their own
 * bars, text panes and titles) and its scroll arrows, which the US Wii does
 * not show: the box is the bars (N_separateBarAll, P_sprtBar_00..02) and the
 * text, in N_JPNUSAEUR, and the title (N_Title_text_ALL's T_title_text),
 * which holds the hint. */
static const char *const hidden[] = { "N_KOR", "N_CHN", "N_txt_scrl", "T_title_textJPN", "T_title_textCHN",
	"T_title_textKOR" };

/* The separator bars' group: hidden unless the field asks for them (the
 * Menu's visibleSeparator, cleared by the form's init and set only by
 * configNumericWithSeparator). */
#define BARS "N_separateBarAll"

/* How the big box fits its line (T_2l_TextBox, 472 units). The Wii Menu
 * never shrinks, scrolls or spaces the text: its fields' limits are chosen so
 * the text fits at the file's 47 x 57 size (frames of the 4.3U Menu, the
 * keyboard research's big_text_frames_2026-12-06.md: 16 digits 469.3 units,
 * "192.168.100.200" 396, ten W 412). The system font gives the same widths
 * (wbf1 at 47: 470.0, 396.6, 411.2), so kbdui draws at the file's size too.
 * Only a field whose limit lets the line grow past the pane (a big text field
 * started without one) needs more: then the box shows the line's end that
 * fits, measured back from the end with the art's advance, and the caret
 * only when it stands in that part. Art without an advance shows it whole. */
static void fit(kbdui *ui, lg_layout *l) {
	lg_pane *t = lg_find(l, KU_BOX_TEXT);
	const char *s = t ? t->text : NULL;
	float w = 0;
	size_t at, i;
	int drop = 0;
	uint32_t cp;

	if (!s || !ui->art->advance)
		return;
	for (at = strlen(s); at; at = i) {
		for (i = at - 1; i && ((uint8_t) s[i] & 0xC0) == 0x80; --i)
			;
		kbd_utf8_get(s + i, at - i, &cp);
		if ((w += ui->art->advance(ui->art->caret_ctx, t, cp)) > t->size[0])
			break;
	}
	for (i = 0; i < at; ++i)
		drop += ((uint8_t) s[i] & 0xC0) != 0x80;
	if (!drop)
		return;
	ui->box.caret = ui->box.caret >= drop ? ui->box.caret - drop : -1;
	lg_text(l, KU_BOX_TEXT, s + at);   // lytgx copies it before it frees the text it replaces
}

static void sync(kbdui *ui, int fresh) {
	lg_layout *l = ku_layout(ui, P);

	(void) fresh;
	ku_hide_all(l, hidden, (int) (sizeof(hidden) / sizeof(hidden[0])));
	lg_hide(l, BARS, !ui->cfg->separators);
	ku_box_sync(ui, P);
	fit(ui, l);
}

static int draw(kbdui *ui, ku_op *ops, int max) {
	return ku_box_draw(ui, P, ops, max);
}

const ku_part ku_part_bigbox = {
	.name = "bigbox",
	.layout = "fs_VK_textBox_b",
	/* The title's group is at alpha 0 in its file, and the file has no
	 * animation for it: the Menu shows it in code when it sets a title. The
	 * layout drawn as faded in shows it; nothing else of it starts below 255
	 * but the panes hidden above. */
	.opaque = 1,
	.sync = sync,
	.draw = draw,
};
