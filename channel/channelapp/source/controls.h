#ifndef _CONTROLS_H_
#define _CONTROLS_H_

#include <gctypes.h>
#include <wiiuse/wpad.h>

// fake wiimote buttons for mapping extension buttons
#define PADW_BUTTON_NET_INIT 0x2000
#define PADW_BUTTON_SCREENSHOT 0x4000

#define PADS_A (PAD_BUTTON_A | (WPAD_BUTTON_A << 16))
#define PADS_B (PAD_BUTTON_B | (WPAD_BUTTON_B << 16))
#define PADS_MINUS (PAD_TRIGGER_L | (WPAD_BUTTON_MINUS << 16))
#define PADS_PLUS (PAD_TRIGGER_R | (WPAD_BUTTON_PLUS << 16))
#define PADS_1 (PAD_BUTTON_X | (WPAD_BUTTON_1 << 16))
#define PADS_2 (PAD_BUTTON_Y | (WPAD_BUTTON_2 << 16))
#define PADS_HOME (WPAD_BUTTON_HOME << 16)
// GameCube controller: HOME is Z and START together, either pressed first.
#define PADS_GC_HOME (PAD_TRIGGER_Z | PAD_BUTTON_START)
#define PADS_UP (PAD_BUTTON_UP | (WPAD_BUTTON_UP << 16))
#define PADS_DOWN (PAD_BUTTON_DOWN | (WPAD_BUTTON_DOWN << 16))
#define PADS_LEFT (PAD_BUTTON_LEFT | (WPAD_BUTTON_LEFT << 16))
#define PADS_RIGHT (PAD_BUTTON_RIGHT | (WPAD_BUTTON_RIGHT << 16))
#define PADS_DPAD (PADS_UP | PADS_DOWN | PADS_LEFT | PADS_RIGHT)
#define PADS_NET_INIT (PAD_TRIGGER_Z | (PADW_BUTTON_NET_INIT << 16))
#define PADS_SCREENSHOT (PADW_BUTTON_SCREENSHOT << 16)

void controls_init (void);
void controls_deinit (void);

void controls_scan (u32 *down, u32 *held, u32 *up);
bool controls_ir (s32 *x, s32 *y, f32 *roll);
// HBC's pulse goes to the controller that moved the focus, and only to it.
typedef enum {
	CONTROLS_RUMBLE_STOP,      // stops the motors it started
	CONTROLS_RUMBLE_POINTER,   // the remote pointing at the screen
	// The controller whose D-pad went down in the last controls_scan; when
	// none pressed it that frame, the one holding it (a press this frame wins
	// over a hold). A Wii Remote (its D-pad, or a Classic Controller's on it)
	// and, with HOME > Controller settings > GameCube rumble on, a GameCube
	// controller (not a WaveBird, which has no motor). The USB keyboard and
	// the PC's presses have none.
	CONTROLS_RUMBLE_DPAD
} controls_rumble_to;

// The motors of one pulse: a Wii Remote's channel and a GameCube port, -1
// for none.
typedef struct {
	s32 remote;
	s32 gc;
} controls_motors;

// Picks the motors for a pulse now, while the last controls_scan still says
// which controller moved the focus: that controller's, a remote only unless
// HOME > Controller settings turned its rumble off. True when there is one.
// Starts nothing (view.c starts them a frame later, as the Wii Menu does).
bool controls_rumble_pick(controls_rumble_to to, controls_motors *m);
// Starts the motors picked. True when one started.
bool controls_rumble_start(const controls_motors *m);
// Stops the motors started (CONTROLS_RUMBLE_STOP), or picks and starts them
// at once. True when a motor started.
bool controls_rumble(controls_rumble_to to);
s32 controls_sticky(void);
void controls_set_ir_threshold(int on);

// Presses from the PC (devnet.c's HBCB, `hbc.py buttons`), PADS_* masks:
// controls_scan presses one a frame and lets it go the next. Returns false
// when the queue is full.
bool controls_queue_press(u32 buttons);
// The last controls_scan saw a button down or held on a Wii Remote, a
// GameCube pad or a USB keyboard, or a Wii Remote pointing at the screen:
// someone at the Wii. The PC's presses above do not count.
bool controls_local(void);

// The power or reset button was pressed (main.c): every loop but main's own (a
// dialog, the HOME overlay, the playgrounds, the Mii picker) closes, so main's
// loop sees it.
bool main_exit_asked(void);

#endif

