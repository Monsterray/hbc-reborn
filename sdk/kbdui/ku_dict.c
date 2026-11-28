/*
 * ku_dict.c - kbdui's dictionary dialog (fs_prdicSelWidw_a), the Eng
 * button's window: "Dictionary" over a toggle for each dictionary of the
 * console's group, the one in use lit. Modal. Public domain.
 *
 * The Wii Menu's sequence (tiPredictLang, read from the wii-ipl decomp; the
 * US Menu recorded 2026-11-27, 261-266 s): the window fades in, the toggle of
 * the dictionary in use settles on (lime), the user picks one (or B), the
 * window fades out, and the keyboard predicts from the pick, its Eng button
 * labelled for it ("Fra").
 *
 * A dictionary of the group with no word list (its archive was not on the
 * card) still shows, greyed, and cannot be focused or picked. A dictionary is
 * more than prediction: its multi-tap letters and the Eng button's label are
 * the language's too, so picking one without its word list would change the
 * label and nothing else.
 */

#include <stdio.h>
#include <string.h>

#include "ku_int.h"

#define P KBDUI_PART_DICT

/* The US Menu's captions and labels (recording 2026-11-27: "Dictionary",
 * English / Français / Español, and "Eng", "Fra", "Esp" on the button). The
 * EU group's are not recorded: each language's own name. */
const ku_dict_info ku_dicts[KBDUI_DICTS] = {
	[KBDUI_DICT_US_ENGLISH] = { KBDUI_GROUP_US, "ENAM", "P_PRDC_US_US", "English", "Eng" },
	[KBDUI_DICT_US_FRENCH] = { KBDUI_GROUP_US, "FRCA", "P_PRDC_US_Fre", "Fran\xc3\xa7" "ais", "Fra" },
	[KBDUI_DICT_US_SPANISH] = { KBDUI_GROUP_US, "ESSA", "P_PRDC_US_Spa", "Espa\xc3\xb1ol", "Esp" },
	[KBDUI_DICT_EU_ENGLISH] = { KBDUI_GROUP_EU, "ENUK", "P_PRDC_EU_UK", "English", "Eng" },
	[KBDUI_DICT_EU_GERMAN] = { KBDUI_GROUP_EU, "DE", "P_PRDC_EU_Ger", "Deutsch", "Deu" },
	[KBDUI_DICT_EU_FRENCH] = { KBDUI_GROUP_EU, "FREU", "P_PRDC_EU_Fre", "Fran\xc3\xa7" "ais", "Fra" },
	[KBDUI_DICT_EU_SPANISH] = { KBDUI_GROUP_EU, "ESEU", "P_PRDC_EU_Spa", "Espa\xc3\xb1ol", "Esp" },
	[KBDUI_DICT_EU_ITALIAN] = { KBDUI_GROUP_EU, "IT", "P_PRDC_EU_Ita", "Italiano", "Ita" },
	[KBDUI_DICT_EU_DUTCH] = { KBDUI_GROUP_EU, "NL", "P_PRDC_EU_Dut", "Nederlands", "Nld" },
};

#define TITLE_PANE "T_PRDC_title"
#define TITLE "Dictionary"

/* Each group's toggles (N_PRDC_US_ON's three, N_PRDC_EU_ON's six) under its
 * own group pane; the other group is hidden. */
static const char *const group_pane[] = { [KBDUI_GROUP_US] = "N_PRDCkey_US", [KBDUI_GROUP_EU] = "N_PRDCkey_EU" };

/* The fades (PRDC_FADE-IN, 18 frames: the window grows from 0.75 and its
 * alpha goes 0 -> 255; PRDC_FADE-OUT, 13 frames: back to 0.75, the toggles'
 * groups out by frame 8), played on the panes they move. The files'
 * P_PRDC_US_US entries are the toggles' rest pose and are left out, so the
 * lit toggle stays lit while the window fades. */
#define FADE_IN "fs_prdicSelWidw_a_PRDC_FADE-IN"
#define FADE_OUT "fs_prdicSelWidw_a_PRDC_FADE-OUT"
static const char *const fade_panes[] = { "N_PRDCkeytop_all", "N_PRDCkey_US", "N_PRDCkey_EU" };

/* A toggle with no word list, and its caption: grey, as the Menu's disabled
 * buttons (ours: the recording has every word list). */
#define OFF_TINT 0xA0A0A0FFu
#define OFF_TEXT 0x8C8C8CFFu

#define COUNT(a) ((int) (sizeof(a) / sizeof((a)[0])))

static int in_group(const kbdui_dicts *ds, int d) {
	return d >= 0 && d < KBDUI_DICTS && ku_dicts[d].group == ds->group;
}

int ku_dict_start(const kbdui_dicts *ds, int saved) {
	int d;

	if (!ds)
		return -1;
	if (in_group(ds, saved) && ds->lex[saved] && ds->lex[saved]->dict)
		return saved;
	if (in_group(ds, ds->first))
		return ds->first;
	for (d = 0; d < KBDUI_DICTS; ++d)
		if (in_group(ds, d))
			return d;
	return -1;   // a group with no dictionaries: not one of kbdui_group
}

int ku_dict_available(const kbdui *ui, int d) {
	const kbdui_dicts *ds = ui->set.dicts;

	return ds && in_group(ds, d) && ds->lex[d] && ds->lex[d]->dict;
}

const char *kbdui_dict_name(int d) {
	return d >= 0 && d < KBDUI_DICTS ? ku_dicts[d].file : "";
}

/* The caption pane of a toggle: T_ for its P_. */
static void caption_of(const char *pane, char *out, size_t size) {
	snprintf(out, size, "T%s", pane + 1);
}

/* A fade on the panes it moves; the dialog's phase waits for it. */
static void fade(kbdui *ui, const char *file) {
	lg_layout *l = ku_layout(ui, P);
	int i;

	for (i = 0; i < COUNT(fade_panes); ++i)
		if (ku_play(&ui->pl, l, file, fade_panes[i], NULL, ui->now))
			ku_tag_last(&ui->pl, KU_TAG_DIALOG);
}

int ku_dict_open(kbdui *ui) {
	lg_layout *l = ku_layout(ui, P);
	int d;

	if (!l || !ui->set.dicts || ui->dict.cur < 0 || ui->dict.phase != KU_DICT_CLOSED || !(ui->cfg->parts & (1u << P)))
		return KBD_EV_NONE;
	snprintf(ui->dict.back, sizeof(ui->dict.back), "%s", ui->focus_name);
	// From rest: every toggle unlit while the window fades in.
	lg_anim_clear(l);
	ku_focus_forget(ui, P);
	for (d = 0; d < KBDUI_DICTS; ++d)
		if (in_group(ui->set.dicts, d))
			ku_pane_set(&ui->pl, l, KU_K_DICT_PLATE, ku_dicts[d].pane, KU_ST_NORMAL, 1, ui->now);
	fade(ui, FADE_IN);
	ui->dict.phase = KU_DICT_OPENING;
	return KBD_EV_CHANGED;
}

static int close_dialog(kbdui *ui) {
	if (ui->dict.phase != KU_DICT_OPENING && ui->dict.phase != KU_DICT_OPEN)
		return KBD_EV_NONE;
	fade(ui, FADE_OUT);
	ui->dict.phase = KU_DICT_CLOSING;
	return KBD_EV_CHANGED;
}

int ku_dict_pick(kbdui *ui, int d) {
	if (ui->dict.phase != KU_DICT_OPEN || !ku_dict_available(ui, d))
		return KBD_EV_NONE;
	if (d != ui->dict.cur) {
		// The old toggle goes off (the Menu does it as the pick's Pushed starts, tiPredictLang.cpp:462-511);
		// the picked one's Pushed (ku_core.c's press) ends lit.
		ku_pane_set(&ui->pl, ku_layout(ui, P), KU_K_DICT_PLATE, ku_dicts[ui->dict.cur].pane, KU_ST_TOGGLE_OFF, 0,
					ui->now);
		ui->dict.cur = d;
		kbd_set_lexicon(&ui->k, ui->words ? ui->set.dicts->lex[d] : NULL);
	}
	return close_dialog(ui);
}

static int shown(const kbdui *ui) {
	return ui->dict.phase != KU_DICT_CLOSED;
}

static void sync(kbdui *ui, int fresh) {
	lg_layout *l = ku_layout(ui, P);
	const kbdui_dicts *ds = ui->set.dicts;
	char cap[KU_NAME];
	int d;

	(void) fresh;
	lg_hide(l, group_pane[ds->group == KBDUI_GROUP_US ? KBDUI_GROUP_EU : KBDUI_GROUP_US], 1);
	lg_text(l, TITLE_PANE, TITLE);
	for (d = 0; d < KBDUI_DICTS; ++d) {
		if (!in_group(ds, d))
			continue;
		caption_of(ku_dicts[d].pane, cap, sizeof(cap));
		lg_text(l, cap, ku_dicts[d].caption);
		if (!ku_dict_available(ui, d)) {
			lg_tint(l, ku_dicts[d].pane, OFF_TINT);
			lg_tint(l, cap, OFF_TEXT);
		} else if (ui->dict.phase == KU_DICT_OPEN) {
			// Buttons only between the fades, as the Menu takes no input while its window moves.
			ku_button_add(ui, P, ku_dicts[d].pane, KU_K_DICT_PLATE, KU_PRESS_DICT, d);
		}
	}
}

/* A fade has ended: in, the toggle in use lights up and takes the focus; out,
 * the dialog closes and the focus goes back to the Eng button. */
static int tick(kbdui *ui) {
	if (ku_running(&ui->pl, KU_TAG_DIALOG))
		return 0;
	if (ui->dict.phase == KU_DICT_OPENING) {
		// The Menu plays the toggle in use Pushed, which ends lit (tiPredictLang.cpp:191-273).
		ku_pane_set(&ui->pl, ku_layout(ui, P), KU_K_DICT_PLATE, ku_dicts[ui->dict.cur].pane, KU_ST_PUSHED, 0, ui->now);
		snprintf(ui->focus_name, sizeof(ui->focus_name), "%s", ku_dicts[ui->dict.cur].pane);
		ui->dict.phase = KU_DICT_OPEN;
		return 1;
	}
	if (ui->dict.phase == KU_DICT_CLOSING) {
		ku_focus_forget(ui, P);
		snprintf(ui->focus_name, sizeof(ui->focus_name), "%s", ui->dict.back);
		ui->dict.phase = KU_DICT_CLOSED;
		return 1;
	}
	return 0;
}

static int draw(kbdui *ui, ku_op *ops, int max) {
	(void) ui;
	return ku_draw_relayout(P, ops, max);   // the fades scale it
}

const ku_part ku_part_dict = {
	.name = "dict",
	.layout = "fs_prdicSelWidw_a",
	.opaque = 1,          // drawn as its fade-in leaves it
	.modal = 1,
	.shown = shown,
	.sync = sync,
	.draw = draw,
	.tick = tick,
	.cancel = close_dialog,
};
