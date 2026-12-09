// Host test for HBC's rumble pulse (channel/channelapp/source/controls.c):
// which motors controls_rumble (and its pick, then start) starts and stops
// for the pointer's focus and the D-pad's (the controller that moved it), and
// whether it says there is one (view_rumble's count, issue 32). Runs fixed
// cases and prints one
// "case: started=N calls=..." line each for tests/host/test_controls_rumble.py;
// calls are W<remote>:<on> for WPAD_Rumble and G<port>:<cmd> for
// PAD_ControlMotor (1 rumble, 2 stop hard).

#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#include <gctypes.h>

// controls.c's gfx.h needs GX; it takes only the screen size from it.
#define _GFX_H_
u16 view_width = 640, view_height = 480;

#include "../../../channel/channelapp/source/controls.c"

// ---- The Wii, as the cases set it ----

static WPADData wd[WPAD_MAX_WIIMOTES];
static bool remote_on[WPAD_MAX_WIIMOTES], remote_rumble_off[WPAD_MAX_WIIMOTES];
static bool gc_setting;
static u32 pads_connected;
static u16 pads_down[PAD_CHANMAX], pads_held[PAD_CHANMAX];
static u32 pad_type[PAD_CHANMAX];
static char calls[256];

static void call(const char *fmt, ...) {
	size_t n = strlen(calls);
	va_list ap;

	va_start(ap, fmt);
	vsnprintf(calls + n, sizeof(calls) - n, fmt, ap);
	va_end(ap);
}

s32 WPAD_Init(void) { return 0; }
s32 WPAD_Shutdown(void) { return 0; }
s32 WPAD_SetDataFormat(s32 c, s32 f) { (void) c; (void) f; return 0; }
s32 WPAD_SetVRes(s32 c, u32 x, u32 y) { (void) c; (void) x; (void) y; return 0; }
void WPAD_SetIdleTimeout(u32 s) { (void) s; }
s32 WPAD_ScanPads(void) { return 0; }
s32 WPAD_Probe(s32 c, u32 *t) { (void) t; return remote_on[c] ? WPAD_ERR_NONE : WPAD_ERR_NO_CONTROLLER; }
WPADData *WPAD_Data(int c) { return &wd[c]; }
s32 WPAD_SetIdleThresholds(s32 c, s32 b, s32 i, s32 a, s32 j, s32 w, s32 m) {
	(void) c; (void) b; (void) i; (void) a; (void) j; (void) w; (void) m; return 0;
}
s32 WPAD_Rumble(s32 c, int s) {
	call("W%d:%d ", (int) c, s);
	return WPAD_ERR_NONE;
}

u32 PAD_ScanPads(void) { return pads_connected; }
u16 PAD_ButtonsDown(int c) { return pads_down[c]; }
u16 PAD_ButtonsHeld(int c) { return pads_down[c] | pads_held[c]; }
u16 PAD_ButtonsUp(int c) { (void) c; return 0; }
s8 PAD_StickY(int c) { (void) c; return 0; }
void PAD_ControlMotor(s32 c, u32 cmd) { call("G%d:%u ", (int) c, (unsigned) cmd); }
u32 SI_GetType(s32 c) { return pad_type[c]; }

bool hbc_agent_remote_rumble(int c) { return c >= 0 && c < 4 && !remote_rumble_off[c]; }
bool hbc_agent_gc_rumble(void) { return gc_setting; }
u32 hbc_agent_remote_buttons(int c, u32 b) { (void) c; return b; }
void hbc_agent_remotes_scanned(void) {}

void keyboard_init(void) {}
void keyboard_shutdown(void) {}
void keyboard_scan(void) {}
u32 keyboard_held(void) { return 0; }
u32 keyboard_down(void) { return 0; }
u32 keyboard_up(void) { return 0; }
bool keyboard_key_down(u8 usage) { (void) usage; return false; }
bool usbstart_remotes_off(void) { return false; }
int bootlog_in(const char *c) { (void) c; return 0; }
void bootlog_out(int slot, s32 rc) { (void) slot; (void) rc; }

// ---- Cases ----

static void reset(void) {
	memset(wd, 0, sizeof(wd));
	memset(remote_on, 0, sizeof(remote_on));
	memset(remote_rumble_off, 0, sizeof(remote_rumble_off));
	memset(pads_down, 0, sizeof(pads_down));
	memset(pads_held, 0, sizeof(pads_held));
	memset(pad_type, 0, sizeof(pad_type));
	gc_setting = false;
	pads_connected = 0;
	pointer_owner = remote_rumbling = gc_rumbling = -1;
	controls_scan(NULL, NULL, NULL);
}

static void pointing(int chan) {
	remote_on[chan] = true;
	wd[chan].ir.valid = 1;
}

static void gc_pad(int chan, u32 type) {
	pads_connected |= 1u << chan;
	pad_type[chan] = type;
}

// One frame of input: gc_btn down (and held) on the GameCube ports in
// gc_mask, remote_btn (btns_d and btns_h) on the remotes in remote_mask.
static void scan_with(u32 gc_mask, u16 gc_btn, u32 remote_mask, u32 remote_btn) {
	int i;

	for (i = 0; i < PAD_CHANMAX; ++i)
		pads_down[i] = (gc_mask & (1u << i)) ? gc_btn : 0;
	for (i = 0; i < WPAD_MAX_WIIMOTES; ++i)
		wd[i].btns_d = wd[i].btns_h = (remote_mask & (1u << i)) ? remote_btn : 0;
	controls_scan(NULL, NULL, NULL);
	for (i = 0; i < PAD_CHANMAX; ++i)
		pads_down[i] = 0;
	for (i = 0; i < WPAD_MAX_WIIMOTES; ++i)
		wd[i].btns_d = wd[i].btns_h = 0;
}

// A frame with the D-pad (Down) pressed on the GameCube ports in mask.
static void scan(u32 gc_mask) {
	scan_with(gc_mask, PAD_BUTTON_DOWN, 0, 0);
}

// A frame with Right held, not pressed, on the GameCube ports in gc_held and
// the remotes in remote_held, and pressed on those in gc_down and
// remote_down.
static void scan_held(u32 gc_held, u32 remote_held, u32 gc_down, u32 remote_down) {
	int i;

	for (i = 0; i < PAD_CHANMAX; ++i) {
		pads_held[i] = (gc_held & (1u << i)) ? PAD_BUTTON_RIGHT : 0;
		pads_down[i] = (gc_down & (1u << i)) ? PAD_BUTTON_RIGHT : 0;
	}
	for (i = 0; i < WPAD_MAX_WIIMOTES; ++i) {
		wd[i].btns_d = (remote_down & (1u << i)) ? WPAD_BUTTON_RIGHT : 0;
		wd[i].btns_h = ((remote_held | remote_down) & (1u << i)) ? WPAD_BUTTON_RIGHT : 0;
	}
	controls_scan(NULL, NULL, NULL);
	memset(pads_held, 0, sizeof(pads_held));
	memset(pads_down, 0, sizeof(pads_down));
	for (i = 0; i < WPAD_MAX_WIIMOTES; ++i)
		wd[i].btns_d = wd[i].btns_h = 0;
}

static void rumble(const char *name, controls_rumble_to to) {
	bool started;

	calls[0] = 0;
	started = controls_rumble(to);
	printf("%s: started=%d calls=%s\n", name, started, calls);
}

#define POINTER CONTROLS_RUMBLE_POINTER
#define DPAD CONTROLS_RUMBLE_DPAD
#define STOP CONTROLS_RUMBLE_STOP

int main(void) {
	reset();
	scan(0);
	rumble("nothing", POINTER);
	rumble("nothing-dpad", DPAD);

	// The pointer's focus: the remote pointing.
	reset();
	pointing(1);
	scan(0);
	rumble("remote", POINTER);
	rumble("remote-stop", STOP);

	reset();
	pointing(1);
	remote_rumble_off[1] = true;
	scan(0);
	rumble("remote-rumble-off", POINTER);

	// ... never a GameCube pad, not even the one whose D-pad is down.
	reset();
	gc_setting = true;
	pointing(0);
	gc_pad(2, SI_GC_CONTROLLER);
	scan(1u << 2);
	rumble("pointer-not-gc", POINTER);

	// The D-pad's focus: the remote whose D-pad is down, pointing or not.
	reset();
	remote_on[2] = true;
	scan_with(0, 0, 1u << 2, WPAD_BUTTON_RIGHT);
	rumble("dpad-remote", DPAD);
	rumble("dpad-remote-stop", STOP);

	reset();
	pointing(0);
	remote_on[3] = true;
	scan_with(0, 0, 1u << 0, WPAD_BUTTON_UP);
	rumble("dpad-pointing-remote", DPAD);

	// A Classic Controller's D-pad: the remote it is plugged into.
	reset();
	remote_on[3] = true;
	wd[3].exp.type = WPAD_EXP_CLASSIC;
	scan_with(0, 0, 1u << 3, WPAD_CLASSIC_BUTTON_LEFT);
	rumble("dpad-classic", DPAD);

	// A remote pressing A, not the D-pad, moved nothing.
	reset();
	remote_on[1] = true;
	scan_with(0, 0, 1u << 1, WPAD_BUTTON_A);
	rumble("dpad-remote-a", DPAD);

	reset();
	remote_on[1] = true;
	remote_rumble_off[1] = true;
	scan_with(0, 0, 1u << 1, WPAD_BUTTON_DOWN);
	rumble("dpad-remote-rumble-off", DPAD);

	// A GameCube pad's D-pad, with GameCube rumble on.
	reset();
	gc_pad(2, SI_GC_CONTROLLER);
	scan(1u << 2);
	rumble("gc-setting-off", DPAD);

	reset();
	gc_setting = true;
	gc_pad(2, SI_GC_CONTROLLER);
	scan(1u << 2);
	rumble("gc", DPAD);
	rumble("gc-stop", STOP);
	rumble("gc-stop-again", STOP);

	// The D-pad let go: the next frame has no controller to rumble.
	reset();
	gc_setting = true;
	gc_pad(2, SI_GC_CONTROLLER);
	scan(1u << 2);
	scan(0);
	rumble("gc-let-go", DPAD);

	// A pad that pressed A, or one lying plugged in, did not move the focus.
	reset();
	gc_setting = true;
	gc_pad(0, SI_GC_CONTROLLER);
	gc_pad(3, SI_GC_CONTROLLER);
	scan_with(1u << 0, PAD_BUTTON_A, 0, 0);
	rumble("gc-a-only", DPAD);
	scan(1u << 3);
	rumble("gc-mover-only", DPAD);

	reset();
	gc_setting = true;
	gc_pad(1, SI_GC_RECEIVER | SI_GC_NOMOTOR);
	scan(1u << 1);
	rumble("gc-wavebird", DPAD);

	reset();
	gc_setting = true;
	gc_pad(1, SI_GC_CONTROLLER);
	pads_connected = 0;
	scan(1u << 1);
	rumble("gc-unplugged", DPAD);

	// A remote and a GameCube pad on the D-pad in one frame: both moved it.
	reset();
	gc_setting = true;
	remote_on[0] = true;
	gc_pad(2, SI_GC_CONTROLLER);
	scan_with(1u << 2, PAD_BUTTON_LEFT, 1u << 0, WPAD_BUTTON_LEFT);
	rumble("both", DPAD);
	rumble("both-stop", STOP);

	// A thumb resting on one controller's D-pad while another presses it: the
	// one that pressed moved the focus (issue #39).
	reset();
	remote_on[0] = remote_on[2] = true;
	scan_held(0, 1u << 0, 0, 1u << 2);
	rumble("held-remote-pressed-remote", DPAD);
	rumble("held-remote-pressed-remote-stop", STOP);

	reset();
	gc_setting = true;
	remote_on[0] = true;
	gc_pad(2, SI_GC_CONTROLLER);
	scan_held(0, 1u << 0, 1u << 2, 0);
	rumble("held-remote-pressed-gc", DPAD);
	rumble("held-remote-pressed-gc-stop", STOP);

	reset();
	gc_setting = true;
	remote_on[1] = true;
	gc_pad(0, SI_GC_CONTROLLER);
	scan_held(1u << 0, 0, 0, 1u << 1);
	rumble("held-gc-pressed-remote", DPAD);
	rumble("held-gc-pressed-remote-stop", STOP);

	reset();
	gc_setting = true;
	gc_pad(0, SI_GC_CONTROLLER);
	gc_pad(3, SI_GC_CONTROLLER);
	scan_held(1u << 0, 0, 1u << 3, 0);
	rumble("held-gc-pressed-gc", DPAD);
	rumble("held-gc-pressed-gc-stop", STOP);

	// No press this frame: the controllers holding it repeat the move.
	reset();
	gc_setting = true;
	remote_on[1] = true;
	gc_pad(2, SI_GC_CONTROLLER);
	scan_held(1u << 2, 1u << 1, 0, 0);
	rumble("held-only", DPAD);
	rumble("held-only-stop", STOP);

	// A press from the PC (HBCB) is no controller's.
	reset();
	gc_setting = true;
	remote_on[0] = true;
	gc_pad(2, SI_GC_CONTROLLER);
	controls_queue_press(PADS_DOWN);
	scan(0);
	rumble("pc-press", DPAD);
	scan(0);   // its release

	// view_rumble picks at the focus change and starts a frame later, as the
	// Wii Menu does: the pick calls nothing, and the start goes to the pad
	// picked though its D-pad is let go by then.
	reset();
	gc_setting = true;
	remote_on[1] = true;
	gc_pad(2, SI_GC_CONTROLLER);
	scan_with(1u << 2, PAD_BUTTON_DOWN, 1u << 1, WPAD_BUTTON_DOWN);
	{
		controls_motors m;
		bool picked;

		calls[0] = 0;
		picked = controls_rumble_pick(DPAD, &m);
		printf("pick: started=%d calls=%s\n", picked, calls);
		scan(0);
		calls[0] = 0;
		picked = controls_rumble_start(&m);
		printf("pick-start: started=%d calls=%s\n", picked, calls);

		reset();
		gc_setting = true;
		gc_pad(2, SI_GC_CONTROLLER);
		controls_queue_press(PADS_DOWN);
		scan(0);
		calls[0] = 0;
		picked = controls_rumble_pick(DPAD, &m);
		printf("pick-pc-press: started=%d calls=%s\n", picked, calls);
		picked = controls_rumble_start(&m);
		printf("pick-pc-press-start: started=%d calls=%s\n", picked, calls);
		scan(0);   // its release
	}

	reset();
	gc_setting = true;
	gc_pad(2, SI_GC_CONTROLLER);
	scan(1u << 2);
	controls_rumble(DPAD);
	calls[0] = 0;
	controls_deinit();
	printf("deinit: calls=%s\n", calls);
	return 0;
}
