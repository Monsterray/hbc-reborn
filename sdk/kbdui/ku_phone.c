/*
 * ku_phone.c - kbdui's phone board (fs_VK_cellPhone_a): the pad's twelve keys
 * as the US Wii shows them (".,?@" "ABC" ... "_0", or the digits on the 123
 * tab), backspace and Enter, the US/EU group's prediction button (bottom
 * left, "Eng") and symbols button (bottom right, "More"), and the tabs Abc,
 * abc, ABC and 123 down the left. Public domain.
 */

#include <stdio.h>

#include "ku_int.h"

#define P KBDUI_PART_PHONE

/* Keys 9 and 11 of the pad are the US/EU group's own buttons (N_CP_onlyEU). */
#define KEY_ENG 9
#define KEY_MORE 11
#define KEYS 12

/* A key's letters at this share of the file's size, so ".,?@" and "PQRS"
 * fit the key (ours, set on lrwii 2026-11-22; the Wii shrinks them in code).
 * The 123 tab's single digit keeps the file's size. */
#define LETTERS_SCALE 0.8f

static const struct {
	const char *pane;
	int kind;
	kbd_action act;
} own[] = {
	{ "W_prdcModeBT_EU", KU_K_PHONE_FN, KBD_LANGUAGE },   // Eng: the dictionary dialog (to come)
	{ "W_othersBT_EU", KU_K_PHONE_FN, KBD_TO_SYMBOLS },   // More
	{ "W_CPkey_DELETE", KU_K_PHONE_KEY, KBD_BACKSPACE },
	{ "W_CPkey_LF", KU_K_PHONE_KEY, KBD_ENTER },
};

/* The Japanese group (N_CP_onlyJP, the dakuten mark), the hit panes' group,
 * and keys 9 and 11, where the US/EU group's buttons stand. */
static const char *const hidden[] = {
	"P_CPkey_dakuten", "N_CP_onlyJP", "N_CP_Bound_ALL", "W_CPkey_09", "W_CPkey_11",
};

/* The tabs, in kbd's mode order (KBD_MODE_*), as the US Wii labels them. */
static const char *const tabs[KBD_MODES] = { "Abc", "abc", "ABC", "123" };

static int shown(const kbdui *ui) {
	return ui->under == KBD_PHONE;
}

static void rest(kbdui *ui, lg_layout *l) {
	char nm[KU_NAME];
	int i;

	for (i = 0; i < KEYS; ++i) {
		snprintf(nm, sizeof(nm), "W_CPkey_%02d", i);
		ku_pane_event(&ui->pl, l, KU_K_PHONE_KEY, nm, KU_EV_NORMAL, ui->now);
	}
	for (i = 0; i < (int) (sizeof(own) / sizeof(own[0])); ++i)
		ku_pane_event(&ui->pl, l, own[i].kind, own[i].pane, KU_EV_NORMAL, ui->now);
}

/* The lit tab settles to toggle-ON (white, slid out), the others to rest. */
static void rest_tabs(kbdui *ui, lg_layout *l) {
	char nm[KU_NAME];
	int i;

	for (i = 0; i < KBD_MODES; ++i) {
		snprintf(nm, sizeof(nm), "W_ChngTag_%02d", i);
		ku_pane_event(&ui->pl, l, KU_K_PHONE_TAB, nm, i == ui->k.mode ? KU_EV_TOGGLE_ON : KU_EV_NORMAL, ui->now);
	}
	ui->phone.tab_last = ui->k.mode;
}

static void sync(kbdui *ui, int fresh) {
	lg_layout *l = ku_layout(ui, P);
	const kbd_key *keys;
	char s[16];
	int i;

	ku_board_keys(ui, KBD_PHONE, &keys);
	if (fresh)
		rest(ui, l);
	if (fresh || ui->k.mode != ui->phone.tab_last)
		rest_tabs(ui, l);
	ku_hide_all(l, hidden, (int) (sizeof(hidden) / sizeof(hidden[0])));
	for (i = 0; i < KEYS; ++i) {
		if (i == KEY_ENG || i == KEY_MORE)
			continue;
		// One line a key, as the Wii writes them.
		kbd_key_label(&ui->k, i, s, sizeof(s));
		ku_textf(l, "T_CPkey_%02d", i, s);
		if (keys[i].phone >= 0) {
			char nm[KU_NAME];

			snprintf(nm, sizeof(nm), "T_CPkey_%02d", i);
			lg_text_scale(l, nm, ui->k.mode == KBD_MODE_123 ? 1.0f : LETTERS_SCALE);
		}
		ku_button_addf(ui, P, "W_CPkey_%02d", i, KU_K_PHONE_KEY, KU_PRESS_KEY, i);
	}
	lg_text(l, "T_othersBT_EU", KU_LABEL_OTHERS);
	lg_text(l, "N_prdc_EU_lang", ku_lang_label(ui));
	lg_hide(l, ui->k.predict ? "N_prdc_EU_OFF" : "N_prdc_EU_ON", 1);
	for (i = 0; i < (int) (sizeof(own) / sizeof(own[0])); ++i)
		ku_button_add(ui, P, own[i].pane, own[i].kind, KU_PRESS_ACTION, own[i].act);
	// Our addition, kept from the Japanese layout: the four modes as tabs.
	for (i = 0; i < KBD_MODES; ++i) {
		ku_textf(l, "T_ChngTag_%02d", i, tabs[i]);
		ku_button_addf(ui, P, "W_ChngTag_%02d", i, KU_K_PHONE_TAB, KU_PRESS_PHONE_MODE, i);
	}
}

const ku_part ku_part_phone = {
	.name = "phone",
	.layout = "fs_VK_cellPhone_a",
	.focus = "W_CPkey_01",   // ABC, the first letters
	.place = ku_place_phone,
	.shown = shown,
	.sync = sync,
};
