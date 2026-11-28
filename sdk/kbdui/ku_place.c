/* ku_place.c - see ku_place.h. Public domain. */

#include <stdio.h>

#include "ku_place.h"

void ku_place_phone(lg_layout *cp) {
	int i;

	for (i = 0; i < KU_TABS; ++i) {
		char nm[24];

		snprintf(nm, sizeof(nm), "W_ChngTag_%02d", i);
		lg_place_box(cp, nm, KU_TAB_X, KU_TAB_Y0 - KU_TAB_PITCH * i, KU_TAB_W, KU_TAB_H);
		// The hit pane is the tab's child: it covers the tab.
		snprintf(nm, sizeof(nm), "B_ChngTag_%02d", i);
		lg_place_box(cp, nm, 0, 0, KU_TAB_W, KU_TAB_H);
		snprintf(nm, sizeof(nm), "T_ChngTag_%02d", i);
		lg_place(cp, nm, 0, 0, 0);
		lg_text_center(cp, nm);
	}
}

void ku_place_toolbar(lg_layout *bar) {
	lg_scale(bar, "P_BT_cancel", 1.0f, 1.0f);
}

void ku_place_numbox(lg_layout *box) {
	lg_scale(box, KU_NUMBOX_GROUP, KU_NUMBOX_SX, 1.0f);
}

void ku_place_strip(lg_layout *prd) {
	int i;

	for (i = 0; i < KU_STRIP_WORDS; ++i) {
		char nm[24];

		snprintf(nm, sizeof(nm), "T_prdc_Text_%02d", i);
		lg_place(prd, nm, KU_STRIP_LEFT + KU_STRIP_W / KU_STRIP_SLOTS * (i % KU_STRIP_SLOTS + 0.5f), 0,
				 KU_STRIP_W / KU_STRIP_SLOTS - KU_STRIP_SLOT_PAD);
	}
}
