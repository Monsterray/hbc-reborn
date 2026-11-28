/*
 * ku_anim.c - kbdui's animations: the player (the files' BRLANs on the
 * caller's clock) and the per-pane state machine, one table row per kind of
 * pane. Public domain.
 *
 * The file names are the archive's (arc/anim/ of sofkeybd.ash, listed in the
 * keyboard research's u8_list_00000097.txt), spelling slips included
 * ("Foucus_IN"). The symbols window's keys use its SGN_ files; its plain
 * Focus-IN/OUT animate the window's frame.
 */

#include <stdio.h>
#include <string.h>

#include "ku_int.h"

#define ASC "fs_VK_ascii_keytop_a_"
#define CP "fs_VK_cellPhone_a_"
#define SGN "fs_signWindow_a_"
#define PRD "fs_VK_predictInput_a_"
#define BAR "fs_VK_toolbar_a_"
#define PRDC "fs_prdicSelWidw_a_"

/* Columns: NORMAL, FOCUS_IN, FOCUS_OUT, PUSHED, TOGGLE_ON, TOGGLE_OFF. */
#define ROW(p) { p "normal", p "Focus-IN", p "Focus-OUT", p "Pushed", p "toggle-ON", p "toggle-OFF" }

const ku_kind ku_kinds[KU_KINDS] = {
	[KU_K_QWERTY_KEY] = { "qwerty_key", ROW(ASC), "P_key_00" },
	[KU_K_QWERTY_FN] = { "qwerty_fn", ROW(ASC), NULL },
	/* The files animate W_CPkey_00 for the pad's keys, DELETE and LF too. */
	[KU_K_PHONE_KEY] = { "phone_key", ROW(CP), "W_CPkey_00" },
	[KU_K_PHONE_FN] = { "phone_fn", ROW(CP), NULL },
	/* The lit tab settles to toggle-ON (white, slid out to x -8: the
	 * recording's white tab); "normal_toggle-ON" would keep the unlit teal. */
	[KU_K_PHONE_TAB] = { "phone_tab", ROW(CP), "W_ChngTag_00" },
	[KU_K_SIGN_KEY] = { "sign_key",
		{ SGN "SGN_normal", SGN "SGN_Focus-IN", SGN "SGN_Focus-OUT", SGN "SGN_Pushed", SGN "toggle-ON", SGN "toggle-OFF" },
		"P_SGNkey_00" },
	/* A word's Focus-IN reddens it; picking one plays nothing (the line changes). */
	[KU_K_STRIP_WORD] = { "strip_word", { PRD "normal", PRD "Foucus_IN", PRD "Focus_OUT", NULL, NULL, NULL },
		"T_prdc_Text_00" },
	[KU_K_STRIP_BUTTON] = { "strip_button", { PRD "normal", PRD "Foucus_IN", PRD "Focus_OUT", PRD "Pushed", NULL, NULL },
		NULL },
	/* The file has Cancel's entries for both: its focus pose grows the plate. */
	[KU_K_TOOL_BUTTON] = { "tool_button", ROW(BAR), "P_BT_cancel" },
	[KU_K_TOOL_SWITCH] = { "tool_switch", ROW(BAR), "P_kyChng_QWERTY" },
	/* The files animate P_PRDC_US_US for every toggle: Focus-IN grows it to
	 * 1.07 and takes its white's blue from 240 to 160 (pale yellow), Pushed and
	 * toggle-ON to 64 (the recording's lime, 2026-11-27 at 261.5 s). */
	[KU_K_DICT_PLATE] = { "dict_plate",
		{ PRDC "PRDC_normal", PRDC "PRDC_Focus-IN", PRDC "PRDC_Focus-OUT", PRDC "PRDC_Pushed", PRDC "PRDC_toggle-ON",
		  PRDC "PRDC_toggle-OFF" },
		"P_PRDC_US_US" },
	/* The lit toggle: focus in or out leaves it lit (toggle-ON is its focus
	 * pose too, 1.07); Focus-IN would bring its blue back to 160. */
	[KU_K_DICT_ON] = { "dict_on",
		{ PRDC "PRDC_toggle-ON", PRDC "PRDC_toggle-ON", PRDC "PRDC_toggle-ON", PRDC "PRDC_Pushed", PRDC "PRDC_toggle-ON",
		  PRDC "PRDC_toggle-OFF" },
		"P_PRDC_US_US" },
};

int ku_settles(ku_event ev) {
	return ev == KU_EV_NORMAL || ev == KU_EV_TOGGLE_ON || ev == KU_EV_TOGGLE_OFF;
}

const char *ku_event_file(int kind, ku_event ev) {
	if (kind < 0 || kind >= KU_KINDS || (int) ev < 0 || ev >= KU_EVENTS)
		return NULL;
	return ku_kinds[kind].file[ev];
}

static void drop(ku_player *pl, int i) {
	lg_anim_free(pl->run[i].a);
	pl->run[i] = pl->run[--pl->n];
}

int ku_play(ku_player *pl, lg_layout *l, const char *file, const char *only, const char *entry, uint32_t now) {
	lg_anim *a;
	int i;

	for (i = 0; i < pl->n; ++i)
		if (pl->run[i].l == l && !strcmp(pl->run[i].only, only ? only : ""))
			drop(pl, i--);
	if (pl->n >= KU_RUNNING)
		return 0;
	a = entry ? lg_anim_bind_as(l, pl->arc, file, entry, only) : lg_anim_bind(l, pl->arc, file, only);
	if (!a)
		return 0;
	i = pl->n++;
	pl->run[i].a = a;
	pl->run[i].l = l;
	pl->run[i].t0 = now;
	pl->run[i].frames = lg_anim_frames(a);
	snprintf(pl->run[i].only, sizeof(pl->run[i].only), "%s", only ? only : "");
	pl->run[i].tag = KU_TAG_NONE;
	lg_anim_frame(a, 0);
	return 1;
}

void ku_tag_last(ku_player *pl, int tag) {
	if (pl->n)
		pl->run[pl->n - 1].tag = tag;
}

int ku_running(const ku_player *pl, int tag) {
	int i, c = 0;

	for (i = 0; i < pl->n; ++i)
		c += pl->run[i].tag == tag;
	return c;
}

int ku_settle(ku_player *pl, lg_layout *l, const char *file, const char *pane, const char *family) {
	lg_anim *a = lg_anim_bind(l, pl->arc, file, pane);

	if (!a && family && strcmp(family, pane))
		a = lg_anim_bind_as(l, pl->arc, file, family, pane);
	if (!a)
		return 0;
	lg_anim_frame(a, (float) lg_anim_frames(a));
	lg_anim_free(a);
	return 1;
}

void ku_tick(ku_player *pl, uint32_t now) {
	int i;

	for (i = 0; i < pl->n; ++i) {
		float f = (float) (now - pl->run[i].t0) * KU_FRAMES_PER_MS;

		if (f >= pl->run[i].frames) {
			lg_anim_frame(pl->run[i].a, (float) pl->run[i].frames);   // a finished one keeps its last values
			++pl->done;
			drop(pl, i--);
		} else {
			lg_anim_frame(pl->run[i].a, f);
		}
	}
}

void ku_stop_all(ku_player *pl) {
	while (pl->n)
		drop(pl, pl->n - 1);
}

int ku_pane_event(ku_player *pl, lg_layout *l, int kind, const char *pane, ku_event ev, uint32_t now) {
	const char *file = ku_event_file(kind, ev), *family;

	if (!file)
		return 0;
	family = ku_kinds[kind].family;
	if (ku_settles(ev))
		return ku_settle(pl, l, file, pane, family);
	if (ku_play(pl, l, file, pane, NULL, now))
		return 1;
	return family && strcmp(family, pane) && ku_play(pl, l, file, pane, family, now);
}
