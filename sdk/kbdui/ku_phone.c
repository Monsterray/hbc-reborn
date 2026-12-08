/*
 * ku_phone.c - kbdui's phone pad (fs_VK_cellPhone_a), the board under two of
 * kbd's boards. Public domain.
 *
 *   KBD_PHONE   the pad's twelve keys as the US Wii shows them (".,?@" "ABC"
 *               ... "_0", or the digits on the 123 tab), the US/EU group's
 *               prediction button (bottom left, "Eng") and symbols button
 *               (bottom right, "More"), backspace and Enter, and the tabs
 *               Abc, abc, ABC and 123 down the left.
 *   KBD_DIGITS  the number pad (recording 2026-11-27): the same plates
 *               with 1-9, the 0 under the 8 (W_CPkey_10), and backspace;
 *               no Enter, no tabs, no Eng or More; and for a field with the
 *               dot option the '.' right of the 0 (W_CPkey_11, the Menu's
 *               doNumericWithDotMode: its label set to ".").
 *
 * Each board is a face: the pane of each of its keys (kbd_board_keys'
 * order), the buttons it adds besides, and the file's panes it hides.
 */

#include <stdio.h>

#include "ku_int.h"

#define P KBDUI_PART_PHONE

/* A key's letters at this share of the file's size, so ".,?@" and "PQRS"
 * fit the key (ours, set on lrwii 2026-11-22; the Wii shrinks them in code).
 * A digit keeps the file's size. */
#define LETTERS_SCALE 0.8f

typedef struct {
	const char *pane;      /* the button */
	const char *label;     /* its text pane, NULL when kbd's label is not shown on it */
	int kind;              /* KU_K_* */
} face_key;

#define KEY(n) { "W_CPkey_" #n, "T_CPkey_" #n, KU_K_PHONE_KEY }

/* A button of the pad that is not a key of kbd's board: an action. */
typedef struct {
	const char *pane;
	int kind;
	kbd_action act;
} face_own;

typedef struct {
	kbd_board board;
	const face_key *keys;      /* as many as kbd_board_keys gives */
	const face_own *own;
	int own_count;
	const char *const *hidden;
	int hidden_count;
	int tabs;                  /* the Abc / abc / ABC / 123 tabs */
	int eu;                    /* the US/EU group's labels: "Eng" (with prediction on or off) and "More" */
} face;

/* KBD_PHONE: 1-9, Eng (KBD_LANGUAGE), 0, More (KBD_TO_SYMBOLS). The US/EU
 * group's buttons (N_CP_onlyEU) stand where keys 9 and 11 are. */
static const face_key phone_keys[12] = {
	KEY(00), KEY(01), KEY(02), KEY(03), KEY(04), KEY(05), KEY(06), KEY(07), KEY(08),
	{ "W_prdcModeBT_EU", NULL, KU_K_PHONE_FN },   // Eng: the dictionary dialog
	KEY(10),
	{ "W_othersBT_EU", NULL, KU_K_PHONE_FN },     // More
};

static const face_own phone_own[] = {
	{ "W_CPkey_DELETE", KU_K_PHONE_KEY, KBD_BACKSPACE },
	{ "W_CPkey_LF", KU_K_PHONE_KEY, KBD_ENTER },
};

/* The Japanese group (N_CP_onlyJP, the dakuten mark), the hit panes' group,
 * and keys 9 and 11, where the US/EU group's buttons stand. */
static const char *const phone_hidden[] = {
	"P_CPkey_dakuten", "N_CP_onlyJP", "N_CP_Bound_ALL", "W_CPkey_09", "W_CPkey_11",
};

/* KBD_DIGITS: 1-9 (W_CPkey_00-08), 0 (W_CPkey_10), backspace (W_CPkey_DELETE), '.' (W_CPkey_11). */
static const face_key digit_keys[12] = {
	KEY(00), KEY(01), KEY(02), KEY(03), KEY(04), KEY(05), KEY(06), KEY(07), KEY(08), KEY(10),
	{ "W_CPkey_DELETE", NULL, KU_K_PHONE_KEY }, KEY(11),
};

/* The phone pad's hidden panes but key 11 (the dot's, hidden by the key's
 * own rule when the field has no dot), and Enter (N_CP_LF_all), the US/EU
 * group (Eng, More) and the tabs (N_KeyChange_all). */
static const char *const digit_hidden[] = {
	"P_CPkey_dakuten", "N_CP_onlyJP", "N_CP_Bound_ALL", "W_CPkey_09",
	"N_CP_LF_all", "N_CP_onlyEU", "N_KeyChange_all",
};

#define COUNT(a) ((int) (sizeof(a) / sizeof((a)[0])))

static const face faces[] = {
	{ KBD_PHONE, phone_keys, phone_own, COUNT(phone_own), phone_hidden, COUNT(phone_hidden), 1, 1 },
	{ KBD_DIGITS, digit_keys, NULL, 0, digit_hidden, COUNT(digit_hidden), 0, 0 },
};

/* The tabs, in kbd's mode order (KBD_MODE_*), as the US Wii labels them. */
static const char *const tabs[KBD_MODES] = { "Abc", "abc", "ABC", "123" };

static const face *face_of(const kbdui *ui) {
	int i;

	for (i = 0; i < COUNT(faces); ++i)
		if (faces[i].board == ui->under)
			return &faces[i];
	return NULL;
}

static int shown(const kbdui *ui) {
	return face_of(ui) != NULL;
}

static void rest(kbdui *ui, lg_layout *l, const face *f, int count) {
	int i;

	for (i = 0; i < count; ++i)
		ku_pane_set(&ui->pl, l, f->keys[i].kind, f->keys[i].pane, KU_ST_NORMAL, 1, ui->now);
	for (i = 0; i < f->own_count; ++i)
		ku_pane_set(&ui->pl, l, f->own[i].kind, f->own[i].pane, KU_ST_NORMAL, 1, ui->now);
}

/* The tabs are toggles: the lit one toggle-ON (white, slid out), the others
 * at rest. A tab pressed is already on its way (Pushed ends lit); a tab lit
 * another way (+, a new board) settles lit. The tab lit before goes off
 * (toggle-OFF, then rest). fresh: the board appears, every tab from rest. */
static void rest_tabs(kbdui *ui, lg_layout *l, int fresh) {
	char nm[KU_NAME];
	int i;

	for (i = 0; i < KBD_MODES; ++i) {
		ku_state st;

		snprintf(nm, sizeof(nm), "W_ChngTag_%02d", i);
		st = ku_pane_state(&ui->pl, l, nm);
		if (i == ui->k.mode && st != KU_ST_PUSHED && st != KU_ST_TOGGLE_ON)
			ku_pane_set(&ui->pl, l, KU_K_PHONE_TAB, nm, KU_ST_TOGGLE_ON, 1, ui->now);
		else if (i != ui->k.mode && (st == KU_ST_PUSHED || st == KU_ST_TOGGLE_ON))
			ku_pane_set(&ui->pl, l, KU_K_PHONE_TAB, nm, KU_ST_TOGGLE_OFF, 0, ui->now);
		else if (i != ui->k.mode && fresh)
			ku_pane_set(&ui->pl, l, KU_K_PHONE_TAB, nm, KU_ST_NORMAL, 1, ui->now);
	}
	ui->phone.tab_last = ui->k.mode;
}

static void sync(kbdui *ui, int part, int fresh) {
	lg_layout *l = ku_layout(ui, part);
	const face *f = face_of(ui);
	const kbd_key *keys;
	char s[16];
	int i, count = ku_board_keys(ui, f->board, &keys);

	if (fresh)
		rest(ui, l, f, count);
	if (f->tabs && (fresh || ui->k.mode != ui->phone.tab_last))
		rest_tabs(ui, l, fresh);
	ku_hide_all(l, f->hidden, f->hidden_count);
	for (i = 0; i < count; ++i) {
		const face_key *fk = &f->keys[i];

		if (fk->label) {
			// One line a key, as the Wii writes them; letters smaller, a digit at the file's size.
			int letters = keys[i].phone >= 0 && ui->k.mode != KBD_MODE_123;

			kbd_key_label(&ui->k, f->board, i, s, sizeof(s));
			lg_text(l, fk->label, s);
			lg_text_scale(l, fk->label, letters ? LETTERS_SCALE : 1.0f);
		}
		// A key that types goes to kbd_press; an action key goes through the config's checks (ku_act),
		// and one whose action the field does not allow is not there (More, Eng), nor a character it
		// does not take (the dot).
		if (keys[i].ch == '.' && f->board == KBD_DIGITS && !ui->cfg->dot)
			lg_hide(l, fk->pane, 1);
		else if (keys[i].ch || keys[i].phone >= 0)
			ku_button_add(ui, P, fk->pane, fk->kind, KU_PRESS_KEY, i);
		else if (ku_action_allowed(ui, keys[i].act))
			ku_button_add(ui, P, fk->pane, fk->kind, KU_PRESS_ACTION, keys[i].act);
		else
			lg_hide(l, fk->pane, 1);
	}
	for (i = 0; i < f->own_count; ++i)
		if (ku_action_allowed(ui, f->own[i].act))
			ku_button_add(ui, P, f->own[i].pane, f->own[i].kind, KU_PRESS_ACTION, f->own[i].act);
		else
			lg_hide(l, f->own[i].pane, 1);   // Enter, in a field without line feed
	if (f->eu) {
		lg_text(l, "T_othersBT_EU", KU_LABEL_OTHERS);
		lg_text(l, "N_prdc_EU_lang", ku_lang_label(ui));
		lg_hide(l, ui->k.predict ? "N_prdc_EU_OFF" : "N_prdc_EU_ON", 1);
	}
	if (!f->tabs)
		return;
	// Our addition, kept from the Japanese layout: the four modes as tabs.
	for (i = 0; i < KBD_MODES; ++i) {
		ku_textf(l, "T_ChngTag_%02d", i, tabs[i]);
		ku_button_addf(ui, P, "W_ChngTag_%02d", i, KU_K_PHONE_TAB, KU_PRESS_PHONE_MODE, i);
	}
}

const ku_part ku_part_phone = {
	.name = "phone",
	.layout = "fs_VK_cellPhone_a",
	.focus = "W_CPkey_01",   // ABC, the first letters; 2 on the number entry
	.place = ku_place_phone,
	.shown = shown,
	.sync = sync,
};
