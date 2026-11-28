/*
 * ku_anim.c - kbdui's animations: the player (the files' BRLANs on the
 * caller's clock) and the per-pane state machine: a transition table for
 * each machine (a button, a toggle) and one row per kind of pane, the file
 * each state plays. Public domain.
 *
 * The machine is the Wii Menu's (paraphrased from the wii-ipl decomp:
 * NormalButtonAnmPane and ToggleButtonAnmPane::onAnmEvent, tiToolBar.cpp:
 * 275-373; CandidateTextAnmPane, tiCandidateBox.cpp:730-881; AnmPane's
 * changeAnimation and calc, tiNw4rManager.cpp:373-425): entering a state
 * plays its file once, frame 0 at once, one frame per 1/60 s, and its end is
 * the pane's FINISHED. The Menu keeps a pane whose state has no file in that
 * state until another input; here such a state counts as finished at once,
 * which shows the same (the pane keeps the last values it was given) and
 * leaves no pane waiting for an end that never comes.
 *
 * The file names are the archive's (arc/anim/ of sofkeybd.ash, listed in the
 * keyboard research's u8_list_00000097.txt, lines 2152-2231), spelling slips
 * included ("Foucus_IN"). Every kind has a *_Roll_over: fs_VK_ascii_keytop_a,
 * fs_VK_cellPhone_a, fs_signWindow_a_SGN, fs_VK_predictInput_a,
 * fs_VK_toolbar_a and fs_prdicSelWidw_a_PRDC (the archive also has
 * fs_signWindow_a_Roll_over for the window's frame and fs_VK_textBox_a's,
 * which no button uses). Each is one frame holding the Focus-IN's last pose
 * (checked with tests/host/lytgx_host on every family pane). The symbols
 * window's keys use its SGN_ files; its plain Focus-IN/OUT animate the
 * window's frame.
 */

#include <stdio.h>
#include <string.h>

#include "ku_int.h"

/* ---- The state machine ---- */

#define NONE KU_STATES
#define NORMAL KU_ST_NORMAL
#define FOCUS_IN KU_ST_FOCUS_IN
#define FOCUS_OUT KU_ST_FOCUS_OUT
#define ROLL_OVER KU_ST_ROLL_OVER
#define PUSHED KU_ST_PUSHED
#define TOGGLE_ON KU_ST_TOGGLE_ON
#define TOGGLE_OFF KU_ST_TOGGLE_OFF

/* Columns: PRESS, POINT_IN, POINT_OUT, FINISHED, CLOSE (ku_input).
 *
 * A button: a press is Pushed from any state (again from Pushed); pointed it
 * goes Focus-IN, then Roll-over; left (from Focus-IN, Roll-over or Pushed) it
 * goes Focus-OUT, then Normal; pointed again while going out, Focus-IN;
 * Pushed ends in Roll-over. A toggle: a press counts only when it is neither
 * lit nor Pushed; Pushed ends lit, and nothing moves a lit toggle but the
 * part that turns it off (Toggle-OFF, then Normal, or Focus-IN if pointed).
 * CLOSE is cancelStateFocusIn: whatever is pointed or pressed goes Focus-OUT,
 * a pressed toggle lit. Every cell is given: an unlisted one would be NORMAL. */
const uint8_t ku_next[KU_MACHINES][KU_STATES][KU_INPUTS] = {
	[KU_M_BUTTON] = {
		[NORMAL] =     { PUSHED, FOCUS_IN, NONE,      NONE,      NONE },
		[FOCUS_IN] =   { PUSHED, NONE,     FOCUS_OUT, ROLL_OVER, FOCUS_OUT },
		[FOCUS_OUT] =  { PUSHED, FOCUS_IN, NONE,      NORMAL,    NONE },
		[ROLL_OVER] =  { PUSHED, NONE,     FOCUS_OUT, NONE,      FOCUS_OUT },
		[PUSHED] =     { PUSHED, NONE,     FOCUS_OUT, ROLL_OVER, FOCUS_OUT },
		[TOGGLE_ON] =  { PUSHED, NONE,     NONE,      NONE,      NONE },
		[TOGGLE_OFF] = { PUSHED, NONE,     NONE,      NONE,      NONE },
	},
	[KU_M_TOGGLE] = {
		[NORMAL] =     { PUSHED, FOCUS_IN, NONE,      NONE,      NONE },
		[FOCUS_IN] =   { PUSHED, NONE,     FOCUS_OUT, ROLL_OVER, FOCUS_OUT },
		[FOCUS_OUT] =  { PUSHED, FOCUS_IN, NONE,      NORMAL,    NONE },
		[ROLL_OVER] =  { PUSHED, NONE,     FOCUS_OUT, NONE,      FOCUS_OUT },
		[PUSHED] =     { NONE,   NONE,     NONE,      TOGGLE_ON, TOGGLE_ON },
		[TOGGLE_ON] =  { NONE,   NONE,     NONE,      NONE,      NONE },
		[TOGGLE_OFF] = { PUSHED, FOCUS_IN, NONE,      NORMAL,    NONE },
	},
};

/* ---- The kinds ---- */

#define ASC "fs_VK_ascii_keytop_a_"
#define CP "fs_VK_cellPhone_a_"
#define SGN "fs_signWindow_a_"
#define PRD "fs_VK_predictInput_a_"
#define BAR "fs_VK_toolbar_a_"
#define PRDC "fs_prdicSelWidw_a_PRDC_"

/* Columns: NORMAL, FOCUS_IN, FOCUS_OUT, ROLL_OVER, PUSHED, TOGGLE_ON, TOGGLE_OFF (ku_state). */
#define ROW(p) { p "normal", p "Focus-IN", p "Focus-OUT", p "Roll_over", p "Pushed", p "toggle-ON", p "toggle-OFF" }

const ku_kind ku_kinds[KU_KINDS] = {
	[KU_K_QWERTY_KEY] = { "qwerty_key", KU_M_BUTTON, ROW(ASC), "P_key_00" },
	[KU_K_QWERTY_FN] = { "qwerty_fn", KU_M_BUTTON, ROW(ASC), NULL },
	/* The files animate W_CPkey_00 for the pad's keys, DELETE and LF too. */
	[KU_K_PHONE_KEY] = { "phone_key", KU_M_BUTTON, ROW(CP), "W_CPkey_00" },
	[KU_K_PHONE_FN] = { "phone_fn", KU_M_BUTTON, ROW(CP), NULL },
	/* A mode tab is a toggle: the lit one is toggle-ON (white, slid out to x
	 * -8: the recording's white tab); "normal_toggle-ON" would keep the unlit
	 * teal. */
	[KU_K_PHONE_TAB] = { "phone_tab", KU_M_TOGGLE, ROW(CP), "W_ChngTag_00" },
	[KU_K_SIGN_KEY] = { "sign_key", KU_M_BUTTON,
		{ SGN "SGN_normal", SGN "SGN_Focus-IN", SGN "SGN_Focus-OUT", SGN "SGN_Roll_over", SGN "SGN_Pushed",
		  SGN "toggle-ON", SGN "toggle-OFF" },
		"P_SGNkey_00" },
	/* A word's Focus-IN reddens it; picking one plays nothing (the line changes). */
	[KU_K_STRIP_WORD] = { "strip_word", KU_M_BUTTON,
		{ PRD "normal", PRD "Foucus_IN", PRD "Focus_OUT", PRD "Roll_over", NULL, NULL, NULL }, "T_prdc_Text_00" },
	[KU_K_STRIP_BUTTON] = { "strip_button", KU_M_BUTTON,
		{ PRD "normal", PRD "Foucus_IN", PRD "Focus_OUT", PRD "Roll_over", PRD "Pushed", NULL, NULL }, NULL },
	/* The file has Cancel's entries for both: its focus pose grows the plate. */
	[KU_K_TOOL_BUTTON] = { "tool_button", KU_M_BUTTON, ROW(BAR), "P_BT_cancel" },
	[KU_K_TOOL_SWITCH] = { "tool_switch", KU_M_BUTTON, ROW(BAR), "P_kyChng_QWERTY" },
	/* A dictionary's toggle (tiPredictLang). The files animate P_PRDC_US_US for
	 * every toggle: Focus-IN grows it to 1.07 and takes its white's blue from
	 * 240 to 160 (pale yellow), Pushed and toggle-ON to 64 (the recording's
	 * lime, 2026-11-27 at 261.5 s). Lit, it stays lit when focused or left. */
	[KU_K_DICT_PLATE] = { "dict_plate", KU_M_TOGGLE, ROW(PRDC), "P_PRDC_US_US" },
};

const char *ku_state_file(int kind, ku_state st) {
	if (kind < 0 || kind >= KU_KINDS || (int) st < 0 || st >= KU_STATES)
		return NULL;
	return ku_kinds[kind].file[st];
}

/* ---- The player ---- */

static void drop(ku_player *pl, int i) {
	lg_anim_free(pl->run[i].a);
	pl->run[i] = pl->run[--pl->n];
}

/* Every animation on pane `only` of l stops where it is. */
static void stop_on(ku_player *pl, const lg_layout *l, const char *only) {
	int i;

	for (i = 0; i < pl->n; ++i)
		if (pl->run[i].l == l && !strcmp(pl->run[i].only, only))
			drop(pl, i--);
}

int ku_play(ku_player *pl, lg_layout *l, const char *file, const char *only, const char *entry, uint32_t now) {
	lg_anim *a;
	int i;

	stop_on(pl, l, only ? only : "");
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

/* ---- Panes away from rest ---- */

static ku_pane_rec *rec_of(const ku_player *pl, const lg_layout *l, const char *pane) {
	int i;

	for (i = 0; i < pl->panes; ++i)
		if (pl->pane[i].l == l && !strcmp(pl->pane[i].name, pane))
			return (ku_pane_rec *) &pl->pane[i];
	return NULL;
}

ku_state ku_pane_state(const ku_player *pl, const lg_layout *l, const char *pane) {
	const ku_pane_rec *r = rec_of(pl, l, pane);

	return r ? r->state : KU_ST_NORMAL;
}

/* The pane is in state st: a record, unless it is at rest (NORMAL with nothing
 * playing). With every record taken, the pane is treated as at rest. */
static void keep(ku_player *pl, lg_layout *l, int kind, const char *pane, ku_state st, int playing) {
	ku_pane_rec *r = rec_of(pl, l, pane);

	if (st == KU_ST_NORMAL && !playing) {
		if (r)
			*r = pl->pane[--pl->panes];
		return;
	}
	if (!r) {
		if (pl->panes >= KU_PANES)
			return;
		r = &pl->pane[pl->panes++];
		r->l = l;
		snprintf(r->name, sizeof(r->name), "%s", pane);
	}
	r->kind = kind;
	r->state = st;
}

/* State st entered: what played on the pane stops, and st's file plays (or
 * settles) on it, its own entries first, else its family's. 1 if the file had
 * something for it. */
static int enter(ku_player *pl, lg_layout *l, int kind, const char *pane, ku_state st, int settle, uint32_t now) {
	const char *file = ku_kinds[kind].file[st], *family = ku_kinds[kind].family;
	int bound = 0;

	stop_on(pl, l, pane);
	if (file && settle) {
		bound = ku_settle(pl, l, file, pane, family);
	} else if (file) {
		bound = ku_play(pl, l, file, pane, NULL, now) ||
				(family && strcmp(family, pane) && ku_play(pl, l, file, pane, family, now));
		if (bound)
			ku_tag_last(pl, KU_TAG_PANE);
	}
	keep(pl, l, kind, pane, st, bound && !settle);
	return bound;
}

/* Enters st, and goes on through FINISHED while a state has nothing to play
 * (or settles). Every FINISHED chain ends (in NORMAL, ROLL_OVER or
 * TOGGLE_ON), within KU_STATES steps. Returns whether st itself had a file. */
static int go(ku_player *pl, lg_layout *l, int kind, const char *pane, ku_state st, int settle, uint32_t now) {
	int first = -1, steps;

	for (steps = 0; steps < KU_STATES; ++steps) {
		int bound = enter(pl, l, kind, pane, st, settle, now);

		if (first < 0)
			first = bound;
		if (bound && !settle)
			break;   // it plays: ku_tick gives its FINISHED
		st = (ku_state) ku_next[ku_kinds[kind].machine][st][KU_IN_FINISHED];
		if (st == KU_STATES)
			break;
	}
	return first;
}

int ku_pane_input(ku_player *pl, lg_layout *l, int kind, const char *pane, ku_input in, uint32_t now) {
	ku_state to;

	if (!l || kind < 0 || kind >= KU_KINDS || (int) in < 0 || in >= KU_INPUTS)
		return -1;
	to = (ku_state) ku_next[ku_kinds[kind].machine][ku_pane_state(pl, l, pane)][in];
	return to == KU_STATES ? -1 : go(pl, l, kind, pane, to, 0, now);
}

int ku_pane_set(ku_player *pl, lg_layout *l, int kind, const char *pane, ku_state st, int settle, uint32_t now) {
	if (!l || kind < 0 || kind >= KU_KINDS || (int) st < 0 || st >= KU_STATES)
		return -1;
	return go(pl, l, kind, pane, st, settle, now);
}

void ku_panes_input(ku_player *pl, ku_input in, uint32_t now) {
	ku_pane_rec was[KU_PANES];
	int i, n = pl->panes;

	memcpy(was, pl->pane, sizeof(was[0]) * (size_t) n);   // the inputs change the records
	for (i = 0; i < n; ++i)
		ku_pane_input(pl, was[i].l, was[i].kind, was[i].name, in, now);
}

void ku_panes_forget(ku_player *pl, const lg_layout *l) {
	int i;

	for (i = 0; i < pl->n; ++i)
		if (pl->run[i].tag == KU_TAG_PANE && (!l || pl->run[i].l == l))
			drop(pl, i--);
	for (i = 0; i < pl->panes; ++i)
		if (!l || pl->pane[i].l == l)
			pl->pane[i--] = pl->pane[--pl->panes];
}

/* A pane's animation has ended: its FINISHED. */
static void finished(ku_player *pl, lg_layout *l, const char *pane, uint32_t now) {
	ku_pane_rec *r = rec_of(pl, l, pane);
	int kind;

	if (!r)
		return;
	kind = r->kind;
	if (ku_pane_input(pl, l, kind, pane, KU_IN_FINISHED, now) < 0 && r->state == KU_ST_NORMAL)
		keep(pl, l, kind, pane, KU_ST_NORMAL, 0);   // the rest pose has played: at rest
}

void ku_tick(ku_player *pl, uint32_t now) {
	int i;

	for (i = 0; i < pl->n; ++i) {
		float f = (float) (now - pl->run[i].t0) * KU_FRAMES_PER_MS;

		if (f >= pl->run[i].frames) {
			lg_layout *l = pl->run[i].l;
			char pane[KU_NAME];
			int tag = pl->run[i].tag;

			snprintf(pane, sizeof(pane), "%s", pl->run[i].only);
			lg_anim_frame(pl->run[i].a, (float) pl->run[i].frames);   // a finished one keeps its last values
			++pl->done;
			drop(pl, i--);
			// The next state's animation joins the list and is ticked below at frame 0.
			if (tag == KU_TAG_PANE)
				finished(pl, l, pane, now);
		} else {
			lg_anim_frame(pl->run[i].a, f);
		}
	}
}

void ku_stop_all(ku_player *pl) {
	while (pl->n)
		drop(pl, pl->n - 1);
	pl->panes = 0;
}
