/*
 * kbdui_app.h - the Wii Menu's keyboard in an app, in a few calls
 * (ku_app.c, libogc): the files from the SD card, the Wii Remotes (and a
 * Classic Controller on one) and the GameCube controllers as the input, the
 * clock, and the Wii Menu's rumble. Optional: kbdui.h underneath is the
 * whole API. Public domain. examples/minimal is a whole app:
 *
 *   static kbdui_app app;                     // large (kbdui_user): not on the stack
 *   WPAD_SetDataFormat(WPAD_CHAN_ALL, WPAD_FMT_BTNS_ACC_IR);   // the pointer
 *   if (kbdui_app_open(&app, "sd:/wiimenu", NULL, NULL, NULL) != KBDUI_OK)
 *       ... no art: say so on a text console ...
 *   kbdui_setting s = kbdui_app_setting(&app, KBDUI_PRESET_NORMAL);
 *   s.hint = "Your name";
 *   kbdui_app_start(&app, &s);
 *   while (kbdui_app_frame(&app, mode->fbWidth, mode->efbHeight))
 *       ... GX_CopyDisp, the next framebuffer, VIDEO_WaitVSync ...
 *   if (kbdui_pressed_ok(app.ui)) use(kbdui_text(app.ui));
 *   kbdui_app_close(&app);                    // the user's files saved, all freed
 */

#ifndef KBDUI_APP_H_INCLUDED
#define KBDUI_APP_H_INCLUDED

#include "kbdui.h"

#ifdef __cplusplus
extern "C" {
#endif

/* The Wii Menu keyboard's rumble pulse (the focus coming to a button), as
 * HBC's view.c: the motor starts at the next frame and runs until 7/120 s
 * (58.3 ms) from the request, then rests until KBDUI_APP_RUMBLE_MS from it;
 * no new pulse starts before. A stops the motor at once. */
#define KBDUI_APP_RUMBLE_ON_120THS 7
#define KBDUI_APP_RUMBLE_MS 300

typedef struct {
	kbdui_art art;
	kbdui_lexicon lex;   /* the dictionaries of the console's group */
	kbdui_user user;     /* the user's learned words and memo */
	kbdui *ui;           /* NULL: the art is not there, or a layout did not open */
	int rumble_chan;     /* the pulse's Wii Remote, -1 none; requested at rumble_start (ms) */
	uint32_t rumble_start;
	int rumble_pending;  /* the motor is to start this frame */
	int rumble_on;       /* the motor runs */
} kbdui_app;

/* Everything from dir, laid out as HBC's "Save Wii Menu art" leaves it
 * (keyboard/sofkeybd.ash, font/wbf1.brfna and wbf2.brfna, keyboard/dict), and
 * the user's files (kbdui_user_load: NULL paths for none, nothing saved).
 * KBDUI_OK, or KBDUI_E_FILE with a->ui NULL (no art, or a layout did not
 * open); the dictionaries and the user's files are loaded either way. */
int kbdui_app_open(kbdui_app *a, const char *dir, const char *learned_path, const char *memo_path,
				   const char *learned_from);
/* A setting of preset p (kbdui_preset_set) with a's dictionaries, memo and
 * learned words; change any field before the start (learned NULL for a
 * field whose words must not be learned). */
kbdui_setting kbdui_app_setting(kbdui_app *a, kbdui_preset p);
/* kbdui_start now: KBDUI_OK, KBDUI_E_FILE with no ui, or kbdui_start's error. */
int kbdui_app_start(kbdui_app *a, const kbdui_setting *s);
/* One frame, inside the app's GX frame: scans the pads (WPAD_ScanPads,
 * PAD_ScanPads: read them after it, do not scan again), updates the
 * keyboard, rumbles, and draws it over the whole w x h viewport (EFB pixels).
 * 1 while it is up; 0 once it has gone (the result is ready, the memo taken
 * into a->user), before a start, or with no ui. */
int kbdui_app_frame(kbdui_app *a, float w, float h);
/* The user's files saved (what changed), everything freed. */
void kbdui_app_close(kbdui_app *a);

/* The parts, for an app that reads its pads itself (HBC). */
uint32_t kbdui_app_ms(void);
/* A Wii Remote's buttons (WPADData's btns_d or btns_h) with its expansion
 * (exp.type: a Classic Controller's count as the remote's) and a GameCube
 * controller's (PAD_*) as KBDUI_IN_*: A, B, + or R, - or L, 2 or Y, the
 * D-pad. */
uint32_t kbdui_app_buttons(uint32_t remote, int exp, uint32_t gc);
/* The pointer at x, y on a w x h picture, in the plane (kbdui_input). */
void kbdui_app_pointer(kbdui_input *in, float x, float y, float w, float h);

#ifdef __cplusplus
}
#endif

#endif
