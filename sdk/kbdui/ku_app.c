/* ku_app.c - kbdui_app.h: the keyboard in an app (libogc). Public domain. */

#include <stdio.h>
#include <string.h>

#include <ogcsys.h>
#include <ogc/lwp_watchdog.h>
#include <wiiuse/wpad.h>

#include "kbdui_app.h"

int kbdui_app_open(kbdui_app *a, const char *dir, const char *learned_path, const char *memo_path,
				   const char *learned_from) {
	char ash[KBD_PATH_MAX], font[KBD_PATH_MAX], font2[KBD_PATH_MAX], dict[KBD_PATH_MAX];

	memset(a, 0, sizeof(*a));
	a->rumble_chan = -1;
	snprintf(ash, sizeof(ash), "%s/keyboard/sofkeybd.ash", dir);
	snprintf(font, sizeof(font), "%s/font/wbf1.brfna", dir);
	snprintf(font2, sizeof(font2), "%s/font/wbf2.brfna", dir);
	snprintf(dict, sizeof(dict), "%s/keyboard/dict", dir);
	kbdui_user_load(&a->user, learned_path, memo_path, learned_from);
	kbdui_lexicon_load(&a->lex, dict, &a->user.learned);
	if (kbdui_art_load(&a->art, ash, font) != KBDUI_OK)
		return KBDUI_E_FILE;
	// The letter boxes' font; without it (art an older HBC saved) they write in the system font.
	kbdui_art_load_font2(&a->art, font2);
	if (!(a->ui = kbdui_new(&a->art))) {
		kbdui_art_free(&a->art);
		return KBDUI_E_FILE;
	}
	return KBDUI_OK;
}

kbdui_setting kbdui_app_setting(kbdui_app *a, kbdui_preset p) {
	kbdui_setting s = { .dicts = &a->lex.set, .memo = &a->user.memo, .learned = &a->user.learned };

	kbdui_preset_set(&s, p);
	return s;
}

int kbdui_app_start(kbdui_app *a, const kbdui_setting *s) {
	return a->ui ? kbdui_start(a->ui, s, kbdui_app_ms()) : KBDUI_E_FILE;
}

uint32_t kbdui_app_ms(void) {
	return (uint32_t) ticks_to_millisecs(gettime());
}

uint32_t kbdui_app_buttons(uint32_t remote, int exp, uint32_t gc) {
	// A Classic Controller's buttons as the remote's, as HBC reads them.
	static const uint32_t classic[][2] = {
		{ WPAD_CLASSIC_BUTTON_A, WPAD_BUTTON_A },         { WPAD_CLASSIC_BUTTON_B, WPAD_BUTTON_B },
		{ WPAD_CLASSIC_BUTTON_PLUS, WPAD_BUTTON_PLUS },   { WPAD_CLASSIC_BUTTON_FULL_R, WPAD_BUTTON_PLUS },
		{ WPAD_CLASSIC_BUTTON_MINUS, WPAD_BUTTON_MINUS }, { WPAD_CLASSIC_BUTTON_FULL_L, WPAD_BUTTON_MINUS },
		{ WPAD_CLASSIC_BUTTON_Y, WPAD_BUTTON_2 },         { WPAD_CLASSIC_BUTTON_UP, WPAD_BUTTON_UP },
		{ WPAD_CLASSIC_BUTTON_DOWN, WPAD_BUTTON_DOWN },   { WPAD_CLASSIC_BUTTON_LEFT, WPAD_BUTTON_LEFT },
		{ WPAD_CLASSIC_BUTTON_RIGHT, WPAD_BUTTON_RIGHT }
	};
	// The remote's button, the GameCube controller's, and what it is to kbdui.
	static const uint32_t map[][3] = {
		{ WPAD_BUTTON_A, PAD_BUTTON_A, KBDUI_IN_A },          { WPAD_BUTTON_B, PAD_BUTTON_B, KBDUI_IN_B },
		{ WPAD_BUTTON_PLUS, PAD_TRIGGER_R, KBDUI_IN_PLUS },   { WPAD_BUTTON_MINUS, PAD_TRIGGER_L, KBDUI_IN_MINUS },
		{ WPAD_BUTTON_2, PAD_BUTTON_Y, KBDUI_IN_TWO },        { WPAD_BUTTON_UP, PAD_BUTTON_UP, KBDUI_IN_UP },
		{ WPAD_BUTTON_DOWN, PAD_BUTTON_DOWN, KBDUI_IN_DOWN }, { WPAD_BUTTON_LEFT, PAD_BUTTON_LEFT, KBDUI_IN_LEFT },
		{ WPAD_BUTTON_RIGHT, PAD_BUTTON_RIGHT, KBDUI_IN_RIGHT }
	};
	uint32_t in = 0;
	size_t i;

	for (i = 0; exp == WPAD_EXP_CLASSIC && i < sizeof(classic) / sizeof(classic[0]); ++i)
		if (remote & classic[i][0])
			remote |= classic[i][1];
	for (i = 0; i < sizeof(map) / sizeof(map[0]); ++i)
		if ((remote & 0xffff & map[i][0]) || (gc & map[i][1]))
			in |= map[i][2];
	return in;
}

void kbdui_app_pointer(kbdui_input *in, float x, float y, float w, float h) {
	in->pointer = 1;
	in->x = (x - w / 2) * (KBDUI_W / w);
	in->y = (y - h / 2) * (KBDUI_H / h);
}

static void rumble_stop(kbdui_app *a) {
	if (a->rumble_on)
		WPAD_Rumble(a->rumble_chan, 0);
	a->rumble_chan = -1;
	a->rumble_pending = a->rumble_on = 0;
}

// The pulse's frame, before this frame's focus can ask for the next, in the
// Menu's order (HBC's view.c rumble_frame): the motor starts if its 7/120 s
// are not over yet, A (down) stops it, and the pulse ends once
// KBDUI_APP_RUMBLE_MS have passed.
static void rumble_frame(kbdui_app *a, uint32_t down, uint32_t now) {
	uint32_t ms = now - a->rumble_start;
	int on;

	if (a->rumble_chan < 0)
		return;
	on = (a->rumble_pending || a->rumble_on) && ms < KBDUI_APP_RUMBLE_MS &&
		 ms * 120 < KBDUI_APP_RUMBLE_ON_120THS * 1000 && !(down & KBDUI_IN_A);
	if (on != a->rumble_on)
		WPAD_Rumble(a->rumble_chan, on);
	a->rumble_on = on;
	a->rumble_pending = 0;
	if (ms >= KBDUI_APP_RUMBLE_MS)
		a->rumble_chan = -1;
}

// The Wii Menu's pulse on remote chan (-1: no remote moved the focus), when
// the console's rumble setting is on and no pulse runs or rests. GameCube
// controllers get none, as in the Menu.
static void rumble(kbdui_app *a, int chan, uint32_t now) {
	if (chan < 0 || a->rumble_chan >= 0 || CONF_GetPadMotorMode() == 0)
		return;
	a->rumble_chan = chan;
	a->rumble_start = now;
	a->rumble_pending = 1;
}

int kbdui_app_frame(kbdui_app *a, float w, float h) {
	const uint32_t dpad = KBDUI_IN_UP | KBDUI_IN_DOWN | KBDUI_IN_LEFT | KBDUI_IN_RIGHT;
	kbdui_input in = { 0 };
	kbdui_feedback fb;
	lg_view v = { 0, 0, w, h, 1, KBDUI_W, KBDUI_H };
	uint32_t now = kbdui_app_ms();
	int i, pointing = -1, dpad_down = -1, dpad_held = -1;

	if (!a->ui)
		return 0;
	WPAD_ScanPads();
	PAD_ScanPads();
	for (i = 0; i < WPAD_MAX_WIIMOTES; ++i) {
		WPADData *d;
		uint32_t down, held;

		if (WPAD_Probe(i, NULL) != WPAD_ERR_NONE)
			continue;
		d = WPAD_Data(i);
		down = kbdui_app_buttons(d->btns_d, d->exp.type, 0);
		held = kbdui_app_buttons(d->btns_h, d->exp.type, 0);
		in.down |= down;
		in.held |= held;
		// The D-pad's mover: a remote pressing it this frame, else one holding it (a repeat).
		if ((down & dpad) && dpad_down < 0)
			dpad_down = i;
		if ((held & dpad) && dpad_held < 0)
			dpad_held = i;
		if (d->ir.valid && pointing < 0) {
			pointing = i;
			kbdui_app_pointer(&in, d->ir.x, d->ir.y, d->ir.vres[0], d->ir.vres[1]);
		}
	}
	for (i = 0; i < PAD_CHANMAX; ++i) {
		in.down |= kbdui_app_buttons(0, WPAD_EXP_NONE, PAD_ButtonsDown(i));
		in.held |= kbdui_app_buttons(0, WPAD_EXP_NONE, PAD_ButtonsHeld(i));
	}
	rumble_frame(a, in.down, now);
	kbdui_update(a->ui, &in, now);
	while (kbdui_feedback_next(a->ui, &fb))
		if (kbdui_feedback_rumbles(&fb))
			rumble(a, fb.kind == KBDUI_FB_FOCUS && fb.arg == 1 ? pointing : dpad_down >= 0 ? dpad_down : dpad_held,
				   now);
	kbdui_draw(a->ui, &v);
	switch (kbdui_state(a->ui)) {
	case KBDUI_HIDDEN_AFTER_DISAPPEAR:
		kbdui_memo_get(a->ui, &a->user.memo);   // what the user left, for the next keyboard
		// fall through
	case KBDUI_HIDDEN:
		rumble_stop(a);
		return 0;
	default:
		return 1;
	}
}

void kbdui_app_close(kbdui_app *a) {
	rumble_stop(a);
	kbdui_user_save(&a->user);
	if (a->ui) {
		kbdui_free(a->ui);
		kbdui_art_free(&a->art);
		a->ui = NULL;
	}
	kbdui_lexicon_free(&a->lex);
}
