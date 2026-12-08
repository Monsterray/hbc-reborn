// sdk/kbdui's kbdui_app (ku_app.c) on the host for tests/host/test_kbdui_app.py:
// libogc's pads, clock and console setting from controls_host's stand-in
// headers, kbdui's own calls stubbed. It prints one line per case.

#include <stdio.h>
#include <string.h>

#include <gctypes.h>

#include "../../../sdk/kbdui/ku_app.c"

// ---- libogc ----

static WPADData pads[WPAD_MAX_WIIMOTES];
static int present[WPAD_MAX_WIIMOTES];
static u16 gc_down[PAD_CHANMAX], gc_held[PAD_CHANMAX];
static s32 motor_mode;
static u64 now;
static char calls[256];   // the motors, in order: "W1:1 W1:0"

s32 WPAD_ScanPads(void) { return 0; }
s32 WPAD_Probe(s32 chan, u32 *type) { (void) type; return present[chan] ? WPAD_ERR_NONE : WPAD_ERR_NO_CONTROLLER; }
WPADData *WPAD_Data(int chan) { return &pads[chan]; }
s32 WPAD_Rumble(s32 chan, int on) {
	snprintf(calls + strlen(calls), sizeof(calls) - strlen(calls), "W%d:%d ", (int) chan, on);
	return 0;
}
u32 PAD_ScanPads(void) { return 0; }
u16 PAD_ButtonsDown(int chan) { return gc_down[chan]; }
u16 PAD_ButtonsHeld(int chan) { return gc_held[chan]; }
s32 CONF_GetPadMotorMode(void) { return motor_mode; }
u64 gettime(void) { return now; }

// ---- kbdui ----

static char ui_mem;
static int art_ok;
static char files[512];   // what open read, in order
static kbdui_input last;
static kbdui_feedback fbq[8];
static int fb_n, fb_at;
static kbdui_state_t state;

static void file(const char *what, const char *path) {
	snprintf(files + strlen(files), sizeof(files) - strlen(files), "%s=%s ", what, path ? path : "-");
}
void kbdui_user_load(kbdui_user *u, const char *learned, const char *memo, const char *from) {
	(void) u;
	file("learned", learned);
	file("memo", memo);
	file("from", from);
}
int kbdui_user_save(kbdui_user *u) { (void) u; return KBDUI_OK; }
void kbdui_lexicon_load(kbdui_lexicon *x, const char *dir, const kbd_learned *l) { (void) x, (void) l; file("dict", dir); }
void kbdui_lexicon_free(kbdui_lexicon *x) { (void) x; }
int kbdui_art_load(kbdui_art *a, const char *ash, const char *font) {
	(void) a;
	file("ash", ash);
	file("font", font);
	return art_ok ? KBDUI_OK : KBDUI_E_FILE;
}
int kbdui_art_load_font2(kbdui_art *a, const char *font) { (void) a; file("font2", font); return KBDUI_OK; }
void kbdui_art_free(kbdui_art *a) { (void) a; }
kbdui *kbdui_new(const kbdui_art *a) { (void) a; return (kbdui *) &ui_mem; }
void kbdui_free(kbdui *ui) { (void) ui; }
int kbdui_preset_set(kbdui_setting *s, kbdui_preset p) { s->opt.limit = 100 + p; return KBDUI_OK; }
int kbdui_start(kbdui *ui, const kbdui_setting *s, uint32_t t) { (void) ui, (void) s, (void) t; return KBDUI_OK; }
int kbdui_update(kbdui *ui, const kbdui_input *in, uint32_t t) { (void) ui, (void) t; last = *in; return 0; }
int kbdui_feedback_next(kbdui *ui, kbdui_feedback *out) {
	(void) ui;
	if (fb_at >= fb_n)
		return 0;
	*out = fbq[fb_at++];
	return 1;
}
int kbdui_feedback_rumbles(const kbdui_feedback *fb) { return fb->kind == KBDUI_FB_FOCUS; }
void kbdui_draw(kbdui *ui, const lg_view *v) { (void) ui, (void) v; }
kbdui_state_t kbdui_state(const kbdui *ui) { (void) ui; return state; }
void kbdui_memo_get(const kbdui *ui, kbdui_memo *out) { (void) ui; out->page = 7; }

// ---- cases ----

static kbdui_app app;

// A fresh app with the art, no controller, rumble on, at 1000 ms.
static void reset(void) {
	memset(pads, 0, sizeof(pads));
	memset(present, 0, sizeof(present));
	memset(gc_down, 0, sizeof(gc_down));
	memset(gc_held, 0, sizeof(gc_held));
	motor_mode = 1;
	now = 1000;
	art_ok = 1;
	state = KBDUI_VISIBLE;
	fb_n = fb_at = 0;
	kbdui_app_open(&app, "sd:/wiimenu", NULL, NULL, NULL);
	calls[0] = files[0] = 0;
}

static void feedback(kbdui_fb_kind kind, int arg) {
	fbq[fb_n].kind = kind;
	fbq[fb_n++].arg = arg;
}

static void remote(int chan, u32 down, int pointing) {
	present[chan] = 1;
	pads[chan].btns_d = pads[chan].btns_h = down;
	pads[chan].ir.valid = pointing;
	pads[chan].ir.vres[0] = 640;
	pads[chan].ir.vres[1] = 480;
	pads[chan].ir.x = 480;   // three quarters across, a quarter down
	pads[chan].ir.y = 120;
}

static void frame(const char *name) {
	int up = kbdui_app_frame(&app, 640, 480);

	printf("%s: up=%d down=%x held=%x pointer=%d x=%g y=%g calls=%s\n", name, up, (unsigned) last.down,
		   (unsigned) last.held, last.pointer, last.x, last.y, calls);
}

// A frame, then the next, 17 ms on: a pulse asked for in the first starts in the second.
static void two_frames(const char *name) {
	kbdui_app_frame(&app, 640, 480);
	now += 17;
	frame(name);
}

int main(void) {
	kbdui_input in = { 0 };
	kbdui_setting s = { 0 };
	int i, r;

	// Every single button of a remote (core, then its expansion's half) and of a GameCube controller.
	for (i = 0; i < 32; ++i) {
		printf("remote %x: %x\n", 1u << i, (unsigned) kbdui_app_buttons(1u << i, WPAD_EXP_NONE, 0));
		printf("nunchuk %x: %x\n", 1u << i, (unsigned) kbdui_app_buttons(1u << i, WPAD_EXP_NUNCHUK, 0));
		printf("classic %x: %x\n", 1u << i, (unsigned) kbdui_app_buttons(1u << i, WPAD_EXP_CLASSIC, 0));
	}
	for (i = 0; i < 16; ++i)
		printf("gc %x: %x\n", 1u << i, (unsigned) kbdui_app_buttons(0, WPAD_EXP_NONE, 1u << i));

	kbdui_app_pointer(&in, 320, 240, 640, 480);
	printf("pointer-centre: %d %g %g\n", in.pointer, in.x, in.y);
	kbdui_app_pointer(&in, 0, 480, 640, 480);
	printf("pointer-corner: %d %g %g\n", in.pointer, in.x, in.y);
	kbdui_app_pointer(&in, 852, 0, 852, 480);
	printf("pointer-wide: %d %g %g\n", in.pointer, in.x, in.y);

	reset();
	art_ok = 1;
	files[0] = 0;
	r = kbdui_app_open(&app, "sd:/wiimenu", "sd:/app/learned.txt", "sd:/app/memo.bin", "sd:/old.txt");
	printf("open: r=%d ui=%d files=%s\n", r, app.ui != NULL, files);
	art_ok = 0;
	files[0] = 0;
	r = kbdui_app_open(&app, "usb:/art", NULL, NULL, NULL);
	printf("open-no-art: r=%d ui=%d files=%s\n", r, app.ui != NULL, files);
	r = kbdui_app_start(&app, &s);
	printf("start-no-art: r=%d up=%d\n", r, kbdui_app_frame(&app, 640, 480));

	reset();
	s = kbdui_app_setting(&app, KBDUI_PRESET_PIN);
	printf("setting: limit=%u dicts=%d memo=%d learned=%d\n", s.opt.limit, s.dicts == &app.lex.set,
		   s.memo == &app.user.memo, s.learned == &app.user.learned);

	// Input: every remote and GameCube controller together; the pointer of the first remote pointing.
	reset();
	remote(0, WPAD_BUTTON_A, 0);
	remote(2, WPAD_CLASSIC_BUTTON_B, 1);
	pads[2].exp.type = WPAD_EXP_CLASSIC;
	gc_down[3] = PAD_TRIGGER_R;
	gc_held[3] = PAD_TRIGGER_R | PAD_BUTTON_Y;
	frame("merge");
	reset();
	remote(1, 0, 0);
	frame("no-pointer");

	// The pulse: the pointing remote for the pointer's focus, the D-pad's for the D-pad's.
	reset();
	remote(0, WPAD_BUTTON_LEFT, 0);
	remote(1, 0, 1);
	feedback(KBDUI_FB_FOCUS, 1);
	two_frames("pointer-focus");
	reset();
	remote(0, 0, 1);
	remote(2, WPAD_BUTTON_DOWN, 0);
	feedback(KBDUI_FB_FOCUS, 0);
	two_frames("dpad-focus");
	reset();
	remote(0, 0, 1);
	gc_down[0] = PAD_BUTTON_UP;
	feedback(KBDUI_FB_FOCUS, 0);
	two_frames("gc-dpad-focus");
	reset();
	remote(1, 0, 1);
	motor_mode = 0;
	feedback(KBDUI_FB_FOCUS, 1);
	two_frames("rumble-off");
	reset();
	remote(1, 0, 1);
	feedback(KBDUI_FB_TYPE, 0);
	two_frames("no-focus");

	// The D-pad's mover: a remote pressing it this frame over one resting a thumb on it; one holding it with none pressing.
	reset();
	remote(0, 0, 0);
	pads[0].btns_h = WPAD_BUTTON_LEFT;
	remote(2, WPAD_BUTTON_DOWN, 0);
	feedback(KBDUI_FB_FOCUS, 0);
	two_frames("dpad-down-wins");
	reset();
	remote(0, 0, 0);
	pads[0].btns_h = WPAD_BUTTON_LEFT;
	remote(2, 0, 0);
	feedback(KBDUI_FB_FOCUS, 0);
	two_frames("dpad-held");

	// The Menu's pulse: asked for at 1000 ms, on from the next frame until 7/120 s (58.3 ms), then off;
	// a focus before 300 ms gives none, one at 300 ms a new pulse.
	reset();
	remote(1, 0, 1);
	feedback(KBDUI_FB_FOCUS, 1);
	frame("pulse-request");
	now += 17;
	frame("pulse-start");
	now = 1000 + 58;
	frame("pulse-on");
	now += 1;
	frame("pulse-off");
	now = 1000 + KBDUI_APP_RUMBLE_MS - 18;
	feedback(KBDUI_FB_FOCUS, 1);
	two_frames("pulse-resting");   // the next frame at 299 ms
	now = 1000 + KBDUI_APP_RUMBLE_MS;
	feedback(KBDUI_FB_FOCUS, 1);
	two_frames("pulse-again");
	// Two focuses in one frame: one pulse.
	reset();
	remote(1, 0, 1);
	remote(2, WPAD_BUTTON_UP, 0);
	feedback(KBDUI_FB_FOCUS, 1);
	feedback(KBDUI_FB_FOCUS, 0);
	two_frames("pulse-one-per-frame");
	// A stops the motor at once, and it stays off; A in the frame it would start gives no pulse.
	reset();
	remote(1, 0, 1);
	feedback(KBDUI_FB_FOCUS, 1);
	two_frames("a-pulse");
	now += 17;
	pads[1].btns_d = WPAD_BUTTON_A;
	frame("a-stops");
	now += 17;
	pads[1].btns_d = 0;
	frame("a-stays-off");
	reset();
	remote(1, 0, 1);
	feedback(KBDUI_FB_FOCUS, 1);
	frame("a-early-request");
	now += 17;
	pads[1].btns_d = WPAD_BUTTON_A;
	frame("a-early");

	// Gone: 0, the motor stopped, the memo taken.
	reset();
	remote(1, 0, 1);
	feedback(KBDUI_FB_FOCUS, 1);
	kbdui_app_frame(&app, 640, 480);
	now += 17;
	state = KBDUI_HIDDEN_AFTER_DISAPPEAR;
	app.user.memo.page = 0;
	frame("gone");
	printf("gone-memo: %d\n", app.user.memo.page);
	reset();
	state = KBDUI_HIDDEN;
	frame("never-started");
	return 0;
}
