/*
 * ku_toolbar.c - kbdui's toolbar (fs_VK_toolbar_a): Back (or Quit), OK, and
 * the QWERTY / phone pad switch between them. Public domain.
 */

#include "ku_int.h"

#define P KBDUI_PART_TOOLBAR

/* The QWERTY / phone pad switch's panes, and their group with the tray
 * behind them (N_keyboardChange: P_keyChange and both switches). */
static const char *const switches[] = { "P_kyChng_QWERTY", "P_kyChng_CP" };
#define SWITCH_GROUP "N_keyboardChange"

/* The confirm button's label on the US Wii (recording 2026-11-27); the
 * cancel button's is the config's. */
#define LABEL_OK "OK"

static void sync(kbdui *ui, int part, int fresh) {
	lg_layout *l = ku_layout(ui, part);
	const lg_pane *qwerty = lg_find(l, switches[0]), *phone = lg_find(l, switches[1]);

	(void) fresh;
	lg_text(l, "T_BT_cancel", ui->cfg->cancel);
	lg_text(l, "T_BT_confirm", LABEL_OK);
	ku_button_add(ui, P, "P_BT_cancel", KU_K_TOOL_BUTTON, KU_PRESS_ACTION, KBD_DISMISS);
	ku_button_add(ui, P, "P_BT_confirm", KU_K_TOOL_BUTTON, KU_PRESS_ACTION, KBD_ACCEPT);
	if (!ui->cfg->board_switch) {
		// The number entry shows neither the switches nor their tray (recording 2026-11-27).
		lg_hide(l, SWITCH_GROUP, 1);
		return;
	}
	if (ui->under == KBD_PHONE && qwerty && phone) {
		// The file's lit icon is the QWERTY one: the two swap for the phone pad.
		lg_material(l, switches[0], phone->p.material);
		lg_material(l, switches[1], qwerty->p.material);
	}
	ku_button_add(ui, P, switches[0], KU_K_TOOL_SWITCH, KU_PRESS_ACTION, KBD_TO_QWERTY);
	ku_button_add(ui, P, switches[1], KU_K_TOOL_SWITCH, KU_PRESS_ACTION, KBD_TO_PHONE);
}

const ku_part ku_part_toolbar = {
	.name = "toolbar",
	.layout = "fs_VK_toolbar_a",
	.place = ku_place_toolbar,
	.sync = sync,
};
