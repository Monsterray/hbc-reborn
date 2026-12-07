/*
 * ku_letter.c - kbdui's letter boxes: the Message Board's memo (my_Memo_a,
 * KBDUI_BOX_LETTER) and photo letter (my_LetterL, KBDUI_BOX_PHOTO_LETTER) as
 * the 4.3U Wii Menu shows them while its keyboard is up (extend::memo and
 * extend::letter::InputForm; the research note letter_boxes_2026-12-07.md).
 * The text box's model (ku_textbox.c: the rows, the window, its scroll to
 * the caret, the arrows) with the paper's look:
 *   - the paper at _MailIn's last frame (the files' rest pose is hidden),
 *     without the board's arrows, the Mii, the header text and the photo;
 *   - its ruled body drawn once for each row of the text, at least 4
 *     (memo::InputForm::drawBody 0x814438CC: N_Body, 42 high, a row each;
 *     letter::InputForm::drawBody 0x81444A54: 168 high, 4 rows each), the
 *     footer below the last (drawFooter);
 *   - the text in the letter font (kbdui_art.font2), 0x141414, every row on
 *     the paper; the window a band of two rows that stays on the screen while
 *     the paper moves up by the scroll under it (N_Memo's y = mfScroll);
 *   - T_TouchLetter, the grey hint, until the text is first edited.
 * The paper slides up 145 (memo) or 151 units as the keyboard appears, with
 * no fade (ku_core.c's tr_parts). Public domain.
 */

#include "ku_int.h"

#define COUNT(a) ((int) (sizeof(a) / sizeof((a)[0])))

/* memo::init 0x8144275C sets the text's colour (the file's is 0x646464). */
#define TEXT_RGBA 0x141414FFu
/* The paper is never shorter than 4 rows (memo::InputForm::draw 0x81442880: mnLine >= 4). */
#define MIN_ROWS 4
/* What a body piece holds: the memo's N_Body one row of 42, the letter's four (168). */
#define MEMO_BODY_ROWS 1
#define LETTER_BODY_ROWS 4
#define BODY_ROW_H 42.0f

/* Panes the Message Board's scene uses, not the keyboard: the board's arrows,
 * the Mii and its name, the header's text (the board writes the sender), the
 * photo and its masks, the send animation's, and T_Letter (nothing draws it). */
static const char *const not_shown[] = { "N_TopBtn", "Nigaoe", "B_Nigaoe", "T_Nigaoe", "T_Header", "T_Letter",
	"N_Pic", "B_Pic", "PicMask", "MaskReply", "SendPic", "N_SendMes" };

/* The arrows at the band: letter::InputForm::drawBody puts N_txt_scrl at y -6
 * (the band's top, T_2l_TextBox's, at 30.5: the arrows 36.5 below it). The
 * memo's place was not traced: the same distance from its band's top (39.5).
 * x is the file's. */
static void place_memo(lg_layout *l) {
	lg_place(l, "N_txt_scrl", 106, 3, 0);
}

static void place_letter(lg_layout *l) {
	lg_place(l, "N_txt_scrl", 100, -6, 0);
}

void ku_letter_pose(kbdui *ui, int part) {
	lg_layout *l = ku_layout(ui, part);
	int per = part == KBDUI_PART_LETTER ? MEMO_BODY_ROWS : LETTER_BODY_ROWS;
	int rows = ui->box.nrows > MIN_ROWS ? ui->box.nrows : MIN_ROWS, bodies = (rows - 1) / per + 1;
	float step = per * BODY_ROW_H;

	if (!l)
		return;
	ku_hide_all(l, not_shown, COUNT(not_shown));
	lg_repeat(l, "N_Body", bodies, 0, -step);
	lg_shift(l, "N_Footer", 0, -(bodies - 1) * step, 1);
	// The paper (and its text) up by the scroll; the band and the arrows stay (EditMemoState: N_Memo's y).
	lg_shift(l, "N_Memo", 0, ui->box.scroll, 1);
	lg_tint(l, KU_BOX_TEXT, TEXT_RGBA);
	// The Menu shows T_TouchLetter while mbEdited is 0; kbdui writes the setting's hint in it, over an empty
	// paper only (a prefilled text is not edited yet either).
	if (ui->box.edited || ui->k.text.len || !ui->hint[0])
		lg_hide(l, "T_TouchLetter", 1);
	else
		lg_text(l, "T_TouchLetter", ui->hint);
}

static void sync(kbdui *ui, int part, int fresh, const char *mail_in) {
	// A new board cleared every animation: the paper at _MailIn's last frame again (the full paper, every
	// alpha 255, my_LetterL's N_MemoRoot at scale 1).
	if (fresh)
		ku_settle(&ui->pl, ku_layout(ui, part), mail_in, NULL, NULL);
	ku_box_arrows(ui, part, fresh);
	ku_box_sync(ui, part);
}

static void sync_memo(kbdui *ui, int fresh) {
	sync(ui, KBDUI_PART_LETTER, fresh, "my_Memo_a_MailIn");
}

static void sync_letter(kbdui *ui, int fresh) {
	sync(ui, KBDUI_PART_PHOTO_LETTER, fresh, "my_LetterL_MailIn");
}

static int draw_memo(kbdui *ui, ku_op *ops, int max) {
	return ku_box_draw(ui, KBDUI_PART_LETTER, ops, max);
}

static int draw_letter(kbdui *ui, ku_op *ops, int max) {
	return ku_box_draw(ui, KBDUI_PART_PHOTO_LETTER, ops, max);
}

const ku_part ku_part_letter = {
	.name = "letter",
	.layout = "my_Memo_a",
	.place = place_memo,
	.sync = sync_memo,
	.draw = draw_memo,
	.busy = ku_box_busy,
	.optional = 1,
};

const ku_part ku_part_photo_letter = {
	.name = "photo_letter",
	.layout = "my_LetterL",
	.place = place_letter,
	.sync = sync_letter,
	.draw = draw_letter,
	.busy = ku_box_busy,
	.optional = 1,
};
