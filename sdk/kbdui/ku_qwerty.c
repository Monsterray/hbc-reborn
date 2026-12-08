/*
 * ku_qwerty.c - kbdui's QWERTY board (fs_VK_ascii_keytop_a): the US/EU keys
 * of sdk/kbd on the Wii's 50 key panes, Caps, Shift, Space, backspace and
 * Enter, the prediction button (bottom left) and the symbols button (bottom
 * right). Public domain.
 */

#include <stdio.h>

#include "ku_int.h"

#define P KBDUI_PART_QWERTY

#define FN KU_K_QWERTY_FN
#define TOGGLE KU_K_QWERTY_TOGGLE

/* The board's own buttons: what they do and their kind, in the order they are added. */
static const struct {
	const char *pane;
	kbd_action act;
	int kind;
} own[] = {
	{ "P_key_DELETE", KBD_BACKSPACE, FN }, { "P_key_LF", KBD_ENTER, FN }, { "P_key_SHIFT", KBD_SHIFT, TOGGLE },
	{ "P_key_CAPS", KBD_CAPS, TOGGLE }, { "P_key_SPACE", KBD_SPACE, FN },
	{ "W_USEU_Chng_sign", KBD_TO_SYMBOLS, FN },    // "More": the symbols window
	{ "W_USEU_prdc_lang", KBD_LANGUAGE, FN },      // "Eng": the dictionary dialog (prediction on or off is 2 and the strip's button)
};

/* Shift [0] and Caps [1]: their panes. */
static const char *const toggles[2] = { "P_key_SHIFT", "P_key_CAPS" };

void ku_qwerty_cause(kbdui *ui, int a, int cause) {
	if (a == KBD_SHIFT || a == KBD_CAPS)
		ui->qwerty.cause[a == KBD_CAPS] |= (uint8_t) cause;
}

/* Shift or Caps (t: 0, 1) shows whether it is on by its own animations (the
 * Menu's onKey, updateInput and refreshState, 4.3U 0x8141342c, 0x81414efc,
 * 0x81415618): a new board settles it lit at rest; else turned on (or on
 * again by B going down) it gets ON, turned off by its own key OFF, by
 * anything else RELEASE (a letter used Shift up, B let go, kbdui's +). */
static void light(kbdui *ui, lg_layout *l, int fresh, int t, int on) {
	const char *pane = toggles[t];
	int lit = ku_state_lit(ku_pane_state(&ui->pl, l, pane)), cause = ui->qwerty.cause[t];

	ui->qwerty.cause[t] = 0;
	if (fresh) {
		if (on)
			ku_pane_set(&ui->pl, l, TOGGLE, pane, KU_ST_ON_NORMAL, 1, ui->now);
	} else if (on && (!lit || (cause & KU_CAUSE_B))) {
		ku_pane_input(&ui->pl, l, TOGGLE, pane, KU_IN_ON, ui->now);
	} else if (!on && lit) {
		ku_pane_input(&ui->pl, l, TOGGLE, pane, cause & KU_CAUSE_KEY ? KU_IN_OFF : KU_IN_RELEASE, ui->now);
	}
}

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
		ku_pane_set(&ui->pl, l, own[i].kind, own[i].pane, KU_ST_NORMAL, 1, ui->now);
}

static void sync(kbdui *ui, int part, int fresh) {
	lg_layout *l = ku_layout(ui, part);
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
	light(ui, l, fresh, 0, (kbd_layer(&ui->k) & KBD_LAYER_SHIFT) != 0);
	light(ui, l, fresh, 1, ui->k.caps != 0);
	// A button whose action the field does not allow is not there (More without the symbols, Eng without
	// prediction).
	for (i = 0; i < (int) (sizeof(own) / sizeof(own[0])); ++i)
		if (ku_action_allowed(ui, own[i].act))
			ku_button_add(ui, P, own[i].pane, own[i].kind, KU_PRESS_ACTION, own[i].act);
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
