#include <stdio.h>

#include "kbdtest_layout.h"

void kbdl_phone(lg_layout *cp) {
	// The keys: 116 x 54 at rows 38, -15, -68 and -121 (53 apart), from x = -167.
	// N_KeyChange_all sits at x = -239, so a tab 136 wide ending at the keys is
	// centred 4 to the right of it.
	int i;

	for (i = 0; i < 4; ++i) {
		char nm[24];

		snprintf(nm, sizeof(nm), "W_ChngTag_%02d", i);
		lg_place_box(cp, nm, 4, 38 - 53 * i, 136, 54);
		snprintf(nm, sizeof(nm), "T_ChngTag_%02d", i);
		lg_place(cp, nm, 0, 0, 0);
		lg_text_center(cp, nm);
	}
}

void kbdl_toolbar(lg_layout *bar) {
	lg_scale(bar, "P_BT_cancel", 1.0f, 1.0f);
}

void kbdl_strip(lg_layout *prd) {
	int i;

	for (i = 0; i < 20; ++i) {
		char nm[24];

		snprintf(nm, sizeof(nm), "T_prdc_Text_%02d", i);
		lg_place(prd, nm, KBDL_AREA_LEFT + KBDL_AREA_W / KBDL_SLOTS * (i % KBDL_SLOTS + 0.5f), 0,
				 KBDL_AREA_W / KBDL_SLOTS - 6);
	}
}
