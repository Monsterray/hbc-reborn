/*
 * ku_anim.c - kbdui's animations: the player (the files' BRLANs on the
 * caller's clock) and the per-pane state machine: a transition table for
 * each machine (a button, a toggle, Shift and Caps, the text box's arrows)
 * and one row per kind of pane, the file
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
 * fs_VK_toolbar_a, fs_prdicSelWidw_a_PRDC and fs_VK_textBox_a (the text
 * box's scroll arrows; the archive also has fs_signWindow_a_Roll_over for
 * the window's frame). Each is one frame holding the Focus-IN's last pose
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
#define ON_FOCUS_IN KU_ST_ON_FOCUS_IN
#define ON_FOCUS_OUT KU_ST_ON_FOCUS_OUT
#define ON_NORMAL KU_ST_ON_NORMAL
#define ON_PUSHED KU_ST_ON_PUSHED
#define ON_FOCUS_OUT_OFF KU_ST_ON_FOCUS_OUT_OFF
#define FADE_IN KU_ST_FADE_IN
#define FADE_OUT KU_ST_FADE_OUT
#define OFF KU_ST_OFF
/* The arrows' inputs (SHOW, HIDE) for every other machine: nothing. */
#define NO_SH NONE, NONE
/* The Shift and Caps inputs and the arrows', for a button or a toggle:
 * nothing. */
#define NO_SC NONE, NONE, NONE, NO_SH
/* A state the machine never enters (another machine's). */
#define NO_ROW { NONE, NONE, NONE, NONE, NONE, NONE, NONE, NONE, NONE, NONE }
#define NO_ARROW [FADE_IN] = NO_ROW, [FADE_OUT] = NO_ROW, [OFF] = NO_ROW

/* Columns: PRESS, POINT_IN, POINT_OUT, FINISHED, CLOSE, ON, OFF, RELEASE, SHOW, HIDE (ku_input).
 *
 * A button: a press is Pushed from any state (again from Pushed); pointed it
 * goes Focus-IN, then Roll-over; left (from Focus-IN, Roll-over or Pushed) it
 * goes Focus-OUT, then Normal; pointed again while going out, Focus-IN;
 * Pushed ends in Roll-over. A toggle: a press counts only when it is neither
 * lit nor Pushed; Pushed ends lit, and nothing moves a lit toggle but the
 * part that turns it off (Toggle-OFF, then Normal, or Focus-IN if pointed).
 * CLOSE is cancelStateFocusIn: whatever is pointed or pressed goes Focus-OUT,
 * a pressed toggle lit.
 *
 * Shift and Caps (pctype's ShiftCapsAnmPane::onAnmEvent, 4.3U 0x81415f58;
 * its states are the animation ids: NORMAL 0, FOCUS_IN 1, FOCUS_OUT 2,
 * ROLL_OVER 3, PUSHED 4, TOGGLE_ON 5, TOGGLE_OFF 6, ON_FOCUS_IN 8,
 * ON_FOCUS_OUT 9, ON_NORMAL 10, ON_PUSHED 11): a press does nothing (the
 * key's action sends ON or OFF). ON goes Pushed when pointed, else
 * toggleON_Focus-OUT, which ends lit at rest; OFF goes toggleON_Pushed when
 * pointed, else Focus-OUT. RELEASE (turned off by something else) from the
 * lit rest plays toggle-OFF, a pointed lit one goes Roll-over, and while
 * toggleON_Focus-OUT plays it changes only the state: that animation goes on
 * and ends at rest (KU_KEEP). Pointed or left, a lit one keeps lit
 * (toggleON_Focus-IN, toggleON_Focus-OUT).
 *
 * The text box's scroll arrows (inputform::NormalButtonAnmPane::onAnmEvent,
 * 4.3U 0x81427B64; its states are the animation ids: NORMAL 0, FOCUS_IN 1,
 * FOCUS_OUT 2, ROLL_OVER 3, PUSHED 4, FADE_IN 5, FADE_OUT 6, OFF 7): a button
 * that SHOW (event 6) takes from OFF to Fade_IN, which ends at rest, and HIDE
 * (event 7) from any other state to Fade_OUT, which ends OFF. A press is
 * Pushed from any state (the Menu sends it only while the arrow has rows to
 * scroll to, so never to a hidden one: ku_press_button). Pointed while it
 * fades in, Focus-IN; while it fades out or is off, nothing (a hidden arrow
 * cannot be pointed). CLOSE, ours (the Menu's sendRelease ends the hover), is
 * the button's.
 *
 * Every cell is given: an unlisted one would be NORMAL. */
const uint8_t ku_next[KU_MACHINES][KU_STATES][KU_INPUTS] = {
	[KU_M_BUTTON] = {
		[NORMAL] =     { PUSHED, FOCUS_IN, NONE,      NONE,      NONE,      NO_SC },
		[FOCUS_IN] =   { PUSHED, NONE,     FOCUS_OUT, ROLL_OVER, FOCUS_OUT, NO_SC },
		[FOCUS_OUT] =  { PUSHED, FOCUS_IN, NONE,      NORMAL,    NONE,      NO_SC },
		[ROLL_OVER] =  { PUSHED, NONE,     FOCUS_OUT, NONE,      FOCUS_OUT, NO_SC },
		[PUSHED] =     { PUSHED, NONE,     FOCUS_OUT, ROLL_OVER, FOCUS_OUT, NO_SC },
		[TOGGLE_ON] =  { PUSHED, NONE,     NONE,      NONE,      NONE,      NO_SC },
		[TOGGLE_OFF] = { PUSHED, NONE,     NONE,      NONE,      NONE,      NO_SC },
		[ON_FOCUS_IN] = NO_ROW, [ON_FOCUS_OUT] = NO_ROW, [ON_NORMAL] = NO_ROW, [ON_PUSHED] = NO_ROW,
		[ON_FOCUS_OUT_OFF] = NO_ROW, NO_ARROW,
	},
	[KU_M_TOGGLE] = {
		[NORMAL] =     { PUSHED, FOCUS_IN, NONE,      NONE,      NONE,      NO_SC },
		[FOCUS_IN] =   { PUSHED, NONE,     FOCUS_OUT, ROLL_OVER, FOCUS_OUT, NO_SC },
		[FOCUS_OUT] =  { PUSHED, FOCUS_IN, NONE,      NORMAL,    NONE,      NO_SC },
		[ROLL_OVER] =  { PUSHED, NONE,     FOCUS_OUT, NONE,      FOCUS_OUT, NO_SC },
		[PUSHED] =     { NONE,   NONE,     NONE,      TOGGLE_ON, TOGGLE_ON, NO_SC },
		[TOGGLE_ON] =  { NONE,   NONE,     NONE,      NONE,      NONE,      NO_SC },
		[TOGGLE_OFF] = { PUSHED, FOCUS_IN, NONE,      NORMAL,    NONE,      NO_SC },
		[ON_FOCUS_IN] = NO_ROW, [ON_FOCUS_OUT] = NO_ROW, [ON_NORMAL] = NO_ROW, [ON_PUSHED] = NO_ROW,
		[ON_FOCUS_OUT_OFF] = NO_ROW, NO_ARROW,
	},
	/* Columns: PRESS, IN, OUT, FINISHED, CLOSE, ON, OFF, RELEASE, then SHOW, HIDE (NO_SH). */
	[KU_M_SHIFT_CAPS] = {
		[NORMAL] =       { NONE, FOCUS_IN,    NONE,         NONE,      NONE,         ON_FOCUS_OUT, FOCUS_OUT, NONE, NO_SH },
		[FOCUS_IN] =     { NONE, NONE,        FOCUS_OUT,    ROLL_OVER, FOCUS_OUT,    PUSHED,       ON_PUSHED, NONE, NO_SH },
		[FOCUS_OUT] =    { NONE, FOCUS_IN,    NONE,         NORMAL,    NONE,         ON_FOCUS_OUT, FOCUS_OUT, NONE, NO_SH },
		[ROLL_OVER] =    { NONE, NONE,        FOCUS_OUT,    NONE,      FOCUS_OUT,    PUSHED,       ON_PUSHED, NONE, NO_SH },
		[PUSHED] =       { NONE, NONE,        ON_FOCUS_OUT, TOGGLE_ON, ON_FOCUS_OUT, PUSHED,       ON_PUSHED, ROLL_OVER,
						   NO_SH },
		[TOGGLE_ON] =    { NONE, NONE,        ON_FOCUS_OUT, NONE,      ON_FOCUS_OUT, PUSHED,       ON_PUSHED, ROLL_OVER,
						   NO_SH },
		[TOGGLE_OFF] =   { NONE, FOCUS_IN,    NONE,         NORMAL,    NONE,         ON_FOCUS_OUT, FOCUS_OUT, NONE, NO_SH },
		[ON_FOCUS_IN] =  { NONE, NONE,        ON_FOCUS_OUT, TOGGLE_ON, ON_FOCUS_OUT, PUSHED,       ON_PUSHED, ROLL_OVER,
						   NO_SH },
		[ON_FOCUS_OUT] = { NONE, ON_FOCUS_IN, NONE,         ON_NORMAL, NONE,         ON_FOCUS_OUT, FOCUS_OUT,
						   KU_KEEP | ON_FOCUS_OUT_OFF, NO_SH },
		[ON_NORMAL] =    { NONE, ON_FOCUS_IN, NONE,         NONE,      NONE,         ON_FOCUS_OUT, FOCUS_OUT, TOGGLE_OFF,
						   NO_SH },
		[ON_PUSHED] =    { NONE, NONE,        FOCUS_OUT,    ROLL_OVER, FOCUS_OUT,    PUSHED,       ON_PUSHED, NONE, NO_SH },
		[ON_FOCUS_OUT_OFF] = { NONE, NONE,    NONE,         NORMAL,    NONE,         ON_FOCUS_OUT, FOCUS_OUT, NONE, NO_SH },
		NO_ARROW,
	},
	/* Columns: PRESS, IN, OUT, FINISHED, CLOSE, then ON, OFF, RELEASE (none), then SHOW, HIDE. */
	[KU_M_ARROW] = {
		[NORMAL] =     { PUSHED, FOCUS_IN, NONE,      NONE,      NONE,      NONE, NONE, NONE, NONE,    FADE_OUT },
		[FOCUS_IN] =   { PUSHED, NONE,     FOCUS_OUT, ROLL_OVER, FOCUS_OUT, NONE, NONE, NONE, NONE,    FADE_OUT },
		[FOCUS_OUT] =  { PUSHED, FOCUS_IN, NONE,      NORMAL,    NONE,      NONE, NONE, NONE, NONE,    FADE_OUT },
		[ROLL_OVER] =  { PUSHED, NONE,     FOCUS_OUT, NONE,      FOCUS_OUT, NONE, NONE, NONE, NONE,    FADE_OUT },
		[PUSHED] =     { PUSHED, NONE,     FOCUS_OUT, ROLL_OVER, FOCUS_OUT, NONE, NONE, NONE, NONE,    FADE_OUT },
		[TOGGLE_ON] = NO_ROW, [TOGGLE_OFF] = NO_ROW,
		[ON_FOCUS_IN] = NO_ROW, [ON_FOCUS_OUT] = NO_ROW, [ON_NORMAL] = NO_ROW, [ON_PUSHED] = NO_ROW,
		[ON_FOCUS_OUT_OFF] = NO_ROW,
		[FADE_IN] =    { PUSHED, FOCUS_IN, NONE,      NORMAL,    NONE,      NONE, NONE, NONE, NONE,    FADE_OUT },
		[FADE_OUT] =   { PUSHED, NONE,     NONE,      OFF,       NONE,      NONE, NONE, NONE, NONE,    FADE_OUT },
		[OFF] =        { PUSHED, NONE,     NONE,      NONE,      NONE,      NONE, NONE, NONE, FADE_IN, NONE },
	},
};

int ku_state_lit(ku_state st) {
	return st == PUSHED || st == TOGGLE_ON || st == ON_FOCUS_IN || st == ON_FOCUS_OUT || st == ON_NORMAL;
}

float ku_ease(float u) {
	return u * u * (3 - 2 * u);
}

float ku_tween_step(ku_tween *t, uint32_t now) {
	float f = (float) (now - t->t0) * KU_FRAMES_PER_MS;

	if (f < KU_TWEEN_FRAMES)
		return t->from + ku_ease(f / KU_TWEEN_FRAMES) * (t->to - t->from);
	t->on = 0;
	return t->to;
}

/* ---- The kinds ---- */

#define ASC "fs_VK_ascii_keytop_a_"
#define CP "fs_VK_cellPhone_a_"
#define SGN "fs_signWindow_a_"
#define PRD "fs_VK_predictInput_a_"
#define BAR "fs_VK_toolbar_a_"
#define PRDC "fs_prdicSelWidw_a_PRDC_"
#define TXT "fs_VK_textBox_a_"

/* Columns: NORMAL, FOCUS_IN, FOCUS_OUT, ROLL_OVER, PUSHED, TOGGLE_ON, TOGGLE_OFF (ku_state); the Shift and
 * Caps states and the arrows' after them have no file. */
#define ROW(p) { p "normal", p "Focus-IN", p "Focus-OUT", p "Roll_over", p "Pushed", p "toggle-ON", p "toggle-OFF" }
/* A scroll arrow's files (the file's "Foucus_IN"): the button's and the fades, nothing for the toggles. */
#define ARROWS(p) { p "normal", p "Foucus_IN", p "Focus-OUT", p "Roll_over", p "Pushed", NULL, NULL, \
	NULL, NULL, NULL, NULL, NULL, p "Fade_IN", p "Fade_OUT", p "Off" }

const ku_kind ku_kinds[KU_KINDS] = {
	[KU_K_QWERTY_KEY] = { "qwerty_key", KU_M_BUTTON, ROW(ASC), "P_key_00" },
	[KU_K_QWERTY_FN] = { "qwerty_fn", KU_M_BUTTON, ROW(ASC), NULL },
	/* Shift and Caps: the files have each one's own entries (the Menu's
	 * createAnmPane_ table, 4.3U 0x816595a0, entries 53 and 54). Lit, the
	 * white's blue is 32 (yellow) against 255; pointed it grows to 1.3.
	 * toggle-ON is the lit pointed rest, normal_toggle-ON the lit rest. Turned
	 * off while toggleON_Focus-OUT plays, that one goes on. */
	[KU_K_QWERTY_TOGGLE] = { "qwerty_toggle", KU_M_SHIFT_CAPS,
		{ ASC "normal", ASC "Focus-IN", ASC "Focus-OUT", ASC "Roll_over", ASC "Pushed", ASC "toggle-ON",
		  ASC "toggle-OFF", ASC "toggleON_Focus-IN", ASC "toggleON_Focus-OUT", ASC "normal_toggle-ON",
		  ASC "toggleON_Pushed", ASC "toggleON_Focus-OUT" },
		NULL },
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
	/* The text box's scroll arrows. Every fs_VK_textBox_a_ file animates
	 * P_txtScrll_UP only (its pane and its material; the down arrow has a
	 * material of its own, which the file's material entry is played on):
	 * the family is the one place the down arrow takes the up arrow's
	 * entries. Fade_IN takes alpha 0 to 255 in 11 frames, Fade_OUT 255 to 0
	 * in 10, Off holds 0; Focus-IN grows it to 1.15 and turns it orange. */
	[KU_K_BOX_ARROW] = { "box_arrow", KU_M_ARROW, ARROWS(TXT), "P_txtScrll_UP" },
	/* The letters' arrows: the same eight files of my_Memo_a and my_LetterL,
	 * played on their own P_txtScrll_UP and _DOWN (memo::InputForm's
	 * arrows, as textBox_a's: letter_boxes_2026-12-07.md, section 4). */
	[KU_K_MEMO_ARROW] = { "memo_arrow", KU_M_ARROW, ARROWS("my_Memo_a_"), "P_txtScrll_UP" },
	[KU_K_LETTER_ARROW] = { "letter_arrow", KU_M_ARROW, ARROWS("my_LetterL_"), "P_txtScrll_UP" },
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

/* The frame a run of `frames` keeps at its end: a pane state's frames-1 (the
 * Menu shows frames 0 to frames-1: normal_toggle-ON's frame 0 is the lit rest,
 * its frame 1 the unlit pointed look), any other's `frames`. */
static float end_frame(int frames, int pane_state) {
	return (float) (pane_state && frames > 0 ? frames - 1 : frames);
}

static int settle(ku_player *pl, lg_layout *l, const char *file, const char *pane, const char *family,
				  int pane_state) {
	lg_anim *a = lg_anim_bind(l, pl->arc, file, pane);

	if (!a && family && strcmp(family, pane))
		a = lg_anim_bind_as(l, pl->arc, file, family, pane);
	if (!a)
		return 0;
	lg_anim_frame(a, end_frame(lg_anim_frames(a), pane_state));
	lg_anim_free(a);
	return 1;
}

int ku_settle(ku_player *pl, lg_layout *l, const char *file, const char *pane, const char *family) {
	return settle(pl, l, file, pane, family, 0);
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
static int enter(ku_player *pl, lg_layout *l, int kind, const char *pane, ku_state st, int do_settle,
				 uint32_t now) {
	const char *file = ku_kinds[kind].file[st], *family = ku_kinds[kind].family;
	int bound = 0;

	stop_on(pl, l, pane);
	if (file && do_settle) {
		bound = settle(pl, l, file, pane, family, 1);
	} else if (file) {
		bound = ku_play(pl, l, file, pane, NULL, now) ||
				(family && strcmp(family, pane) && ku_play(pl, l, file, pane, family, now));
		if (bound)
			ku_tag_last(pl, KU_TAG_PANE);
	}
	keep(pl, l, kind, pane, st, bound && !do_settle);
	return bound;
}

/* Enters st, and goes on through FINISHED while a state has nothing to play
 * (or settles). Every FINISHED chain ends (in NORMAL, ROLL_OVER, TOGGLE_ON,
 * ON_NORMAL or OFF), within KU_STATES steps. Returns whether st itself had a file. */
static int go(ku_player *pl, lg_layout *l, int kind, const char *pane, ku_state st, int do_settle, uint32_t now) {
	int first = -1, steps;

	for (steps = 0; steps < KU_STATES; ++steps) {
		int bound = enter(pl, l, kind, pane, st, do_settle, now);

		if (first < 0)
			first = bound;
		if (bound && !do_settle)
			break;   // it plays: ku_tick gives its FINISHED
		st = (ku_state) ku_next[ku_kinds[kind].machine][st][KU_IN_FINISHED];
		if (st == KU_STATES)
			break;
	}
	return first;
}

/* An animation of pane's state runs on it. */
static int pane_playing(const ku_player *pl, const lg_layout *l, const char *pane) {
	int i;

	for (i = 0; i < pl->n; ++i)
		if (pl->run[i].tag == KU_TAG_PANE && pl->run[i].l == l && !strcmp(pl->run[i].only, pane))
			return 1;
	return 0;
}

int ku_pane_input(ku_player *pl, lg_layout *l, int kind, const char *pane, ku_input in, uint32_t now) {
	int to;

	if (!l || kind < 0 || kind >= KU_KINDS || (int) in < 0 || in >= KU_INPUTS)
		return -1;
	to = ku_next[ku_kinds[kind].machine][ku_pane_state(pl, l, pane)][in];
	if (to == KU_STATES)
		return -1;
	if (to & KU_KEEP) {
		to &= ~KU_KEEP;
		// Only the state changes: the animation playing goes on, and its end is the new state's FINISHED.
		// With none playing (never, as the table is), the new state plays its own file.
		if (pane_playing(pl, l, pane)) {
			keep(pl, l, kind, pane, (ku_state) to, 1);
			return 1;
		}
	}
	return go(pl, l, kind, pane, (ku_state) to, 0, now);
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
		float last = end_frame(pl->run[i].frames, pl->run[i].tag == KU_TAG_PANE);

		if (f >= pl->run[i].frames) {
			lg_layout *l = pl->run[i].l;
			char pane[KU_NAME];
			int tag = pl->run[i].tag;

			snprintf(pane, sizeof(pane), "%s", pl->run[i].only);
			lg_anim_frame(pl->run[i].a, last);   // a finished one keeps its last values
			++pl->done;
			drop(pl, i--);
			// The next state's animation joins the list and is ticked below at frame 0.
			if (tag == KU_TAG_PANE)
				finished(pl, l, pane, now);
		} else {
			// A pane state's never shows past frames-1 (the Menu's frames are whole: a one-frame file is its
			// frame 0 until it ends).
			lg_anim_frame(pl->run[i].a, f < last ? f : last);
		}
	}
}

void ku_stop_all(ku_player *pl) {
	while (pl->n)
		drop(pl, pl->n - 1);
	pl->panes = 0;
}
