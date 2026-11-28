/*
 * ku_qwerty.c - kbdui's QWERTY board (fs_VK_ascii_keytop_a): the US/EU keys
 * of sdk/kbd on the Wii's 50 key panes, Caps, Shift, Space, backspace and
 * Enter, the prediction button (bottom left) and the symbols button (bottom
 * right). Public domain.
 */

#include <stdio.h>

#include "ku_int.h"

#define P KBDUI_PART_QWERTY

/* The board's own buttons: what they do, in the order they are added. */
static const struct {
	const char *pane;
	kbd_action act;
} own[] = {
	{ "P_key_DELETE", KBD_BACKSPACE }, { "P_key_LF", KBD_ENTER }, { "P_key_SHIFT", KBD_SHIFT },
	{ "P_key_CAPS", KBD_CAPS }, { "P_key_SPACE", KBD_SPACE },
	{ "W_USEU_Chng_sign", KBD_TO_SYMBOLS },    // "More": the symbols window
	{ "W_USEU_prdc_lang", KBD_LANGUAGE },      // "Eng": the dictionary dialog (prediction on or off is 2 and the strip's button)
};

/* What the layout carries for other languages: the Japanese mode keys and
 * grid, the Korean mode select, kana conversion, the hit panes' group (they
 * are never drawn), and the shift and caps arrows (the US Wii writes "Shift"
 * and "Caps", recording 2026-11-27). */
static const char *const hidden[] = {
	"N_KeyChange_JP", "N_VK_grid", "N_Gkey_kanaBtn", "N_modeSelect_all", "N_modeSelect_kr", "P_key_HENKAN",
	"N_Bound_ALL", "P_SHIFTMark", "P_CAPSMark",
};

static int shown(const kbdui *ui) {
	return ui->under == KBD_QWERTY;
}

/* The Wii's rest colours and poses: the file's _normal animation, which the
 * Wii plays when a board appears (a plate's colour is not in its layout). */
static void rest(kbdui *ui, lg_layout *l, int keys) {
	char nm[KU_NAME];
	int i;

	for (i = 0; i < keys; ++i) {
		snprintf(nm, sizeof(nm), "P_key_%02d", i);
		ku_pane_set(&ui->pl, l, KU_K_QWERTY_KEY, nm, KU_ST_NORMAL, 1, ui->now);
	}
	for (i = 0; i < (int) (sizeof(own) / sizeof(own[0])); ++i)
		ku_pane_set(&ui->pl, l, KU_K_QWERTY_FN, own[i].pane, KU_ST_NORMAL, 1, ui->now);
}

static void sync(kbdui *ui, int fresh) {
	lg_layout *l = ku_layout(ui, P);
	const kbd_key *keys;
	int n = ku_board_keys(ui, KBD_QWERTY, &keys), i;
	char s[8];

	if (fresh)
		rest(ui, l, n);
	ku_hide_all(l, hidden, (int) (sizeof(hidden) / sizeof(hidden[0])));
	for (i = 0; i < n; ++i) {
		s[kbd_utf8_put(keys[i].ch, s)] = 0;
		ku_textf(l, "T_key_%02d", i, s);
		if (!keys[i].ch && keys[i].act == KBD_NONE) {
			char nm[KU_NAME];

			snprintf(nm, sizeof(nm), "P_key_%02d", i);   // an empty place of the grid
			lg_hide(l, nm, 1);
		} else {
			ku_button_addf(ui, P, "P_key_%02d", i, KU_K_QWERTY_KEY, KU_PRESS_KEY, i);
		}
	}
	// The US Wii's labels (recording 2026-11-27).
	lg_text(l, "T_key_SPACE", "space");
	lg_text(l, "T_key_SHIFT", "Shift");
	lg_text(l, "T_key_CAPS", "Caps");
	lg_text(l, "T_USEU_Chng_sign", KU_LABEL_OTHERS);
	lg_text(l, "T_USEU_prdc_lang", ku_lang_label(ui));
	lg_hide(l, ui->k.predict ? "P_prdc_OFF" : "P_prdc_ON", 1);
	if (kbd_layer(&ui->k) & KBD_LAYER_SHIFT)
		lg_tint(l, "P_key_SHIFT", KU_LIT_TINT);
	if (ui->k.caps)
		lg_tint(l, "P_key_CAPS", KU_LIT_TINT);
	// A button whose action the field does not allow is not there (More without the symbols, Eng without
	// prediction).
	for (i = 0; i < (int) (sizeof(own) / sizeof(own[0])); ++i)
		if (ku_action_allowed(ui, own[i].act))
			ku_button_add(ui, P, own[i].pane, KU_K_QWERTY_FN, KU_PRESS_ACTION, own[i].act);
		else
			lg_hide(l, own[i].pane, 1);
}

const ku_part ku_part_qwerty = {
	.name = "qwerty",
	.layout = "fs_VK_ascii_keytop_a",
	.focus = "P_key_11",   // q, the first letter
	.shown = shown,
	.sync = sync,
};
