/*
 * ku_strip.c - kbdui's candidate strip (fs_VK_predictInput_a): the predicted
 * words on one line in the Wii's text area, the chosen one red, the arrows
 * turning pages, and the prediction on/off button beside it, appearing and
 * going away with the file's own animations. The words are our addition
 * (sdk/kbd's prediction); the Wii fills the same panes from eZiText.
 * Public domain.
 */

#include <stdio.h>
#include <string.h>

#include "ku_int.h"

#define P KBDUI_PART_STRIP

#define FILE_NORMAL "fs_VK_predictInput_a_normal"
#define FILE_ON "fs_VK_predictInput_a_predict_ON"
#define FILE_OFF "fs_VK_predictInput_a_Predict_OFF"
#define FILE_BUTTON_PUSHED "fs_VK_predictInput_a_OnOffButton_Pushed"

/* The file's text is white; the Wii colours the words in code. The chosen
 * word is red (recording 2026-11-27); the others a dark slate (ours). A
 * focused word is reddened by the file's own Focus-IN. */
#define WORD_RGBA 0x2A4A5CFFu
#define CHOSEN_RGBA 0xE01820FFu

/* A word the font cannot measure takes this width; a measured one narrower
 * than the minimum is taken as unmeasured. Each word's box is a little
 * wider than its text so the last glyph is not cut. */
#define WORD_W_DEFAULT 40.0f
#define WORD_W_MIN 8.0f
#define WORD_BOX_PAD 4.0f
/* A caret position past any word's end: the word's full width. */
#define WORD_END 1000

/* The panes the US strip does not use: the scroll bar's back, the Japanese
 * and Chinese buttons. */
static const char *const hidden[] = { "P_scrollBtn_back", "P_JPOffBtn", "P_CNOffBtn", "P_CNOnBtn" };

/* The strip at rest (prediction on), appearing, or going away. rest: no
 * motion, as after a new board. */
static void play(kbdui *ui, lg_layout *l, int rest) {
	int on = ui->k.predict;

	if (!rest) {
		// The strip's panes start again from the file: the button's red goes.
		lg_anim_clear(l);
		ku_focus_forget(ui, P);
	}
	if (!on && rest)
		ku_settle(&ui->pl, l, FILE_OFF, NULL, NULL);   // already gone
	else
		ku_play(&ui->pl, l, !on ? FILE_OFF : rest ? FILE_NORMAL : FILE_ON, NULL, NULL, ui->now);
	if (!on) {
		// The strip is off: the button stays red, as its Pushed animation ends.
		ku_settle(&ui->pl, l, FILE_BUTTON_PUSHED, "P_OnBtn", NULL);
		ku_settle(&ui->pl, l, FILE_BUTTON_PUSHED, "P_OffBtn", NULL);
	}
	ui->strip.last_predict = on;
}

/* A word's width as the font draws it, by the text's own caret, in the word
 * pane's own units (the caret is on the screen: its X scale divided out). */
static float word_width(kbdui *ui, lg_layout *l, const lg_pane *p) {
	lg_rect r0, r1;

	if (ui->art->caret && p->m[0] > 0 && !ui->art->caret(ui->art->caret_ctx, l, p->p.name, 0, &r0) &&
			!ui->art->caret(ui->art->caret_ctx, l, p->p.name, WORD_END, &r1) && (r1.x - r0.x) / p->m[0] > WORD_W_MIN)
		return (r1.x - r0.x) / p->m[0];
	return WORD_W_DEFAULT;
}

/* The candidates on one line from strip.first, the Menu's margin between
 * them, as many as the text area holds. The area (KU_STRIP_LEFT, KU_STRIP_W)
 * is in the words' parent's frame, which stretches with the window at 16:9;
 * the words keep their width on the screen (their panes are location
 * adjusted, lg_set_aspect), so a word's width is put in the parent's frame by
 * the ratio of their X scales, `k`: 1 at 4:3, 608 / 832 at 16:9, the Menu's
 * widthScale (textinput::UITextArea). More words fit the line at 16:9. */
static void words(kbdui *ui, lg_layout *l) {
	float x = KU_STRIP_LEFT;
	float margin = l->aspect == LG_ASPECT_16X9 ? KU_STRIP_MARGIN_16X9 : KU_STRIP_MARGIN_4X3;
	int i;

	for (i = 0; i < KU_STRIP_WORDS; ++i) {
		char nm[KU_NAME];
		int c = ui->strip.first + i;
		const lg_pane *p, *parent;
		float w, k;

		snprintf(nm, sizeof(nm), "T_prdc_Text_%02d", i);
		if (c >= ui->k.cands || (i && x > KU_STRIP_LEFT + KU_STRIP_W) || !(p = lg_find(l, nm)) || p->p.parent < 0) {
			lg_text(l, nm, "");
			continue;
		}
		lg_text(l, nm, ui->k.cand[c].word);
		lg_relayout(l);
		parent = &l->pane[p->p.parent];
		k = parent->m[0] > 0 ? p->m[0] / parent->m[0] : 1.0f;
		w = word_width(ui, l, p);
		if (i && x + w * k > KU_STRIP_LEFT + KU_STRIP_W) {
			lg_text(l, nm, "");
			x = KU_STRIP_LEFT + KU_STRIP_W + 1;   // the line is full
			continue;
		}
		lg_place(l, nm, x + w * k / 2, 0, w + WORD_BOX_PAD);
		x += w * k + margin;
		if (ui->modal >= 0 || strcmp(ui->focus_name, nm))
			lg_tint(l, nm, i == 0 ? CHOSEN_RGBA : WORD_RGBA);
		ku_button_add(ui, P, nm, KU_K_STRIP_WORD, KU_PRESS_CANDIDATE, c);
	}
}

void ku_strip_page(kbdui *ui, int dir) {
	ui->strip.first += dir * KU_STRIP_SLOTS;
	if (ui->strip.first >= ui->k.cands)
		ui->strip.first = 0;
	else if (ui->strip.first < 0)
		ui->strip.first = (ui->k.cands - 1) / KU_STRIP_SLOTS * KU_STRIP_SLOTS;
}

static void sync(kbdui *ui, int fresh) {
	lg_layout *l = ku_layout(ui, P);
	const kbd *k = &ui->k;

	if (fresh)
		play(ui, l, 1);
	else if (k->predict != ui->strip.last_predict)
		play(ui, l, 0);
	// A new list of candidates starts again at its first word.
	if (k->cands != ui->strip.count || (k->cands && strcmp(k->cand[0].word, ui->strip.w0))) {
		ui->strip.first = 0;
		ui->strip.count = k->cands;
		snprintf(ui->strip.w0, sizeof(ui->strip.w0), "%s", k->cands ? k->cand[0].word : "");
	}
	words(ui, l);
	if (k->cands) {
		ku_button_add(ui, P, "P_prdc_scrl_Rght", KU_K_STRIP_BUTTON, KU_PRESS_CAND_PAGE, 1);
		if (ui->strip.first)
			ku_button_add(ui, P, "P_prdc_scrl_Left", KU_K_STRIP_BUTTON, KU_PRESS_CAND_PAGE, -1);
	} else {
		lg_hide(l, "P_prdc_scrl_Rght", 1);
	}
	if (!ui->strip.first)
		lg_hide(l, "P_prdc_scrl_Left", 1);
	ku_hide_all(l, hidden, (int) (sizeof(hidden) / sizeof(hidden[0])));
	lg_hide(l, k->predict ? "P_OnBtn" : "P_OffBtn", 1);
	ku_button_add(ui, P, "W_OnOff_Area", KU_K_STRIP_BUTTON, KU_PRESS_ACTION, KBD_PREDICT);
}

const ku_part ku_part_strip = {
	.name = "strip",
	.layout = "fs_VK_predictInput_a",
	.opaque = 1,          // drawn as its Fade_IN leaves it
	.place = ku_place_strip,
	.sync = sync,
};
