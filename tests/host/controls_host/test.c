// Host test for HBC's rumble pulse (channel/channelapp/source/controls.c):
// which motors controls_rumble starts and stops, and whether it says one
// started (view_rumble's count, issue 32). Runs fixed cases and prints one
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
static u16 pads_down[PAD_CHANMAX];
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
u16 PAD_ButtonsHeld(int c) { return pads_down[c]; }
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
	memset(pad_type, 0, sizeof(pad_type));
	gc_setting = false;
	pads_connected = 0;
	pointer_owner = gc_owner = gc_rumbling = -1;
	rumbling = 0;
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

// One frame of input, with A pressed on the GameCube ports in mask.
static void scan(u32 press) {
	int i;

	for (i = 0; i < PAD_CHANMAX; ++i)
		pads_down[i] = (press & (1u << i)) ? PAD_BUTTON_A : 0;
	controls_scan(NULL, NULL, NULL);
	for (i = 0; i < PAD_CHANMAX; ++i)
		pads_down[i] = 0;
}

static void rumble(const char *name, int on) {
	bool started;

	calls[0] = 0;
	started = controls_rumble(on);
	printf("%s: started=%d calls=%s\n", name, started, calls);
}

int main(void) {
	reset();
	scan(0);
	rumble("nothing", 1);

	reset();
	pointing(1);
	scan(0);
	rumble("remote", 1);
	rumble("remote-stop", 0);

	reset();
	pointing(1);
	remote_rumble_off[1] = true;
	scan(0);
	rumble("remote-rumble-off", 1);

	reset();
	gc_pad(2, SI_GC_CONTROLLER);
	scan(1u << 2);
	rumble("gc-setting-off", 1);

	reset();
	gc_setting = true;
	gc_pad(2, SI_GC_CONTROLLER);
	scan(0);
	rumble("gc-never-pressed", 1);

	reset();
	gc_setting = true;
	gc_pad(2, SI_GC_CONTROLLER);
	scan(1u << 2);
	scan(0);
	rumble("gc", 1);
	rumble("gc-stop", 0);
	rumble("gc-stop-again", 0);

	reset();
	gc_setting = true;
	gc_pad(0, SI_GC_CONTROLLER);
	gc_pad(3, SI_GC_CONTROLLER);
	scan(1u << 0);
	scan(1u << 3);
	rumble("gc-last-used", 1);

	reset();
	gc_setting = true;
	gc_pad(1, SI_GC_RECEIVER | SI_GC_NOMOTOR);
	scan(1u << 1);
	rumble("gc-wavebird", 1);

	reset();
	gc_setting = true;
	gc_pad(1, SI_GC_CONTROLLER);
	scan(1u << 1);
	pads_connected = 0;
	scan(0);
	rumble("gc-unplugged", 1);

	reset();
	gc_setting = true;
	pointing(0);
	gc_pad(2, SI_GC_CONTROLLER);
	scan(1u << 2);
	rumble("both", 1);
	rumble("both-stop", 0);

	reset();
	gc_setting = true;
	gc_pad(2, SI_GC_CONTROLLER);
	scan(1u << 2);
	controls_rumble(1);
	calls[0] = 0;
	controls_deinit();
	printf("deinit: calls=%s\n", calls);
	return 0;
}
