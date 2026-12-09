#include <stdio.h>
#include <math.h>
#include <stdlib.h>

#include <ogcsys.h>
#include <ogc/lwp_watchdog.h>
#include <ogc/si.h>

#include "../config.h"

#include "controls.h"
#include "gfx.h"
#include "../../../sdk/hbc_agent/hbc_agent.h"
#include "keyboard.h"
#include "bootlog.h"
#include "usbstart.h"

static s32 pointer_owner = -1;
WPADData *wpads[WPAD_MAX_WIIMOTES];

// HBC's pulse (controls_rumble): the remote and the GameCube port whose motor
// runs (-1: none), and the GameCube ports PAD_ScanPads last found.
static s32 remote_rumbling = -1;
static s32 gc_rumbling = -1;
static u32 gc_connected;

// The controllers that moved the focus with the D-pad in the last
// controls_scan (CONTROLS_RUMBLE_DPAD): those pressing it this frame, else,
// when none did, those holding it (a repeat). A Wii Remote, by its own D-pad
// or that of a Classic Controller plugged into it, and a GameCube port; -1
// for none. A thumb resting on another controller's D-pad takes no pulse
// from the one that pressed. The USB keyboard's arrows and the PC's presses
// are no controller's.
static s32 dpad_remote = -1;
static s32 dpad_gc = -1;
static s32 dpad_remote_held, dpad_gc_held;

#define QUEUED_MAX 64
static u32 queued[QUEUED_MAX];
static volatile u32 queued_head, queued_tail;
static u32 queued_up;
static bool local;

void controls_init (void) {
	int i;

	// The remotes (Bluetooth, /dev/usb/oh1) before the keyboard: a stuck USB
	// drive holds IOS's USB stack, and a WPAD_Init queued behind the keyboard
	// worker's first USB call would wait until the drive is pulled. Opened
	// first, it takes the usual few milliseconds. When USB is stuck on this
	// IOS (usbstart.h) it is not called at all: it would wait for the drive
	// and hold up ES and NAND meanwhile.
	if(usbstart_remotes_off ())
		i = -1;
	else
		i = BOOTLOG("WPAD_Init", WPAD_Init ());

	if(i < 0)
		gprintf("WPAD_Init failed: %d\n",i);
	else {
		for(i=0;i<WPAD_MAX_WIIMOTES;i++) {
			WPAD_SetDataFormat (i, WPAD_FMT_BTNS_ACC_IR);
			WPAD_SetVRes (i, view_width + 128, view_height + 128);
		}
		WPAD_SetIdleTimeout (300);	// 5 minutes, as libogc and the Wii Menu
	}

	keyboard_init ();
}

void controls_deinit (void) {
	// No motor left running into the app, the System Menu or the shutdown.
	controls_rumble (CONTROLS_RUMBLE_STOP);
	keyboard_shutdown ();
	if(!usbstart_remotes_off ())	// never started: its BTE shutdown asks USB
		WPAD_Shutdown ();
}

static u32 wpad_button_transform(int chan, u32 btns) {
	WPADData *wd = wpads[chan];

	// A remote held sideways, if HOME > Controller settings says to look.
	btns = hbc_agent_remote_buttons(chan, btns);
	btns &= ~PADW_BUTTON_NET_INIT;
	btns &= ~PADW_BUTTON_SCREENSHOT;

	switch(wd->exp.type) {
		case WPAD_EXP_NUNCHUK:
			if(btns & WPAD_NUNCHUK_BUTTON_Z)
				btns |= PADW_BUTTON_NET_INIT;
			if(btns & WPAD_NUNCHUK_BUTTON_C)
				btns |= PADW_BUTTON_SCREENSHOT;
			break;
		case WPAD_EXP_CLASSIC:
			if(btns & WPAD_CLASSIC_BUTTON_LEFT)
				btns |= WPAD_BUTTON_LEFT;
			if(btns & WPAD_CLASSIC_BUTTON_RIGHT)
				btns |= WPAD_BUTTON_RIGHT;
			if(btns & WPAD_CLASSIC_BUTTON_UP)
				btns |= WPAD_BUTTON_UP;
			if(btns & WPAD_CLASSIC_BUTTON_DOWN)
				btns |= WPAD_BUTTON_DOWN;
			if(btns & WPAD_CLASSIC_BUTTON_A)
				btns |= WPAD_BUTTON_A;
			if(btns & WPAD_CLASSIC_BUTTON_B)
				btns |= WPAD_BUTTON_B;
			if(btns & WPAD_CLASSIC_BUTTON_X)
				btns |= WPAD_BUTTON_1;
			if(btns & WPAD_CLASSIC_BUTTON_Y)
				btns |= WPAD_BUTTON_2;
			if((btns & WPAD_CLASSIC_BUTTON_FULL_L) || (btns & WPAD_CLASSIC_BUTTON_MINUS))
				btns |= WPAD_BUTTON_MINUS;
			if((btns & WPAD_CLASSIC_BUTTON_FULL_R) || (btns & WPAD_CLASSIC_BUTTON_PLUS))
				btns |= WPAD_BUTTON_PLUS;
			if(btns & WPAD_CLASSIC_BUTTON_HOME)
				btns |= WPAD_BUTTON_HOME;
			if(btns & WPAD_CLASSIC_BUTTON_ZR)
				btns |= PADW_BUTTON_NET_INIT;
			if(btns & WPAD_CLASSIC_BUTTON_ZL)
				btns |= PADW_BUTTON_SCREENSHOT;
			break;
		case WPAD_EXP_GUITARHERO3:
			if(btns & WPAD_GUITAR_HERO_3_BUTTON_STRUM_UP)
				btns |= WPAD_BUTTON_UP;
			if(btns & WPAD_GUITAR_HERO_3_BUTTON_STRUM_DOWN)
				btns |= WPAD_BUTTON_DOWN;
			if(btns & WPAD_GUITAR_HERO_3_BUTTON_GREEN)
				btns |= WPAD_BUTTON_A;
			if(btns & WPAD_GUITAR_HERO_3_BUTTON_RED)
				btns |= WPAD_BUTTON_B;
			if(btns & WPAD_GUITAR_HERO_3_BUTTON_PLUS)
				btns |= WPAD_BUTTON_PLUS;
			if(btns & WPAD_GUITAR_HERO_3_BUTTON_MINUS)
				btns |= WPAD_BUTTON_MINUS;
			if(btns & WPAD_GUITAR_HERO_3_BUTTON_YELLOW)
				btns |= WPAD_BUTTON_LEFT;
			if(btns & WPAD_GUITAR_HERO_3_BUTTON_BLUE)
				btns |= WPAD_BUTTON_RIGHT;
			if(btns & WPAD_GUITAR_HERO_3_BUTTON_ORANGE)
				btns |= WPAD_BUTTON_1;
			break;
	}
	return (btns&0xffff) << 16;
}

// Remote chan's buttons into the frame's; the first remote whose D-pad (or
// its Classic Controller's) is down, and the first whose is held.
static void wpad_merge(int chan, u32 *bd, u32 *bh, u32 *bu) {
	u32 d = wpad_button_transform(chan, wpads[chan]->btns_d);
	u32 h = wpad_button_transform(chan, wpads[chan]->btns_h);

	*bd |= d;
	*bh |= h;
	*bu |= wpad_button_transform(chan, wpads[chan]->btns_u);
	if ((d & PADS_DPAD & 0xffff0000) && dpad_remote < 0)
		dpad_remote = chan;
	if ((h & PADS_DPAD & 0xffff0000) && dpad_remote_held < 0)
		dpad_remote_held = chan;
}

void controls_scan (u32 *down, u32 *held, u32 *up) {
	u32 bd, bh, bu;
	int i;

	gc_connected = PAD_ScanPads ();
	dpad_remote = dpad_gc = dpad_remote_held = dpad_gc_held = -1;

	// Every GameCube port, as the HOME overlay reads them.
	bd = bh = bu = 0;
	for(i=0;i<PAD_CHANMAX;i++) {
		u32 d = PAD_ButtonsDown (i), h = PAD_ButtonsHeld (i);

		if ((d & PADS_DPAD & 0xffff) && dpad_gc < 0)
			dpad_gc = i;
		if ((h & PADS_DPAD & 0xffff) && dpad_gc_held < 0)
			dpad_gc_held = i;
		bd |= d;
		bh |= h;
		bu |= PAD_ButtonsUp (i);
	}

	WPAD_ScanPads ();

	for(i=0;i<WPAD_MAX_WIIMOTES;i++)
		if(WPAD_Probe (i, NULL) == WPAD_ERR_NONE) {
			wpads[i] = WPAD_Data(i);
		} else {
			wpads[i] = NULL;
		}
	hbc_agent_remotes_scanned();

	// kill pointer owner if it stops pointing
	if((pointer_owner >= 0) && (!wpads[pointer_owner] || !wpads[pointer_owner]->ir.valid)) {
		pointer_owner = -1;
	}

	// find a new pointer owner if necessary
	if(pointer_owner < 0) {
		for(i=0;i<WPAD_MAX_WIIMOTES;i++) {
			if(wpads[i] && wpads[i]->ir.valid) {
				pointer_owner = i;
				break;
			}
		}
	}

	// pointer owner owns buttons
	if(pointer_owner >= 0) {
		wpad_merge(pointer_owner, &bd, &bh, &bu);
	} else {
	// otherwise just mix all buttons together
		for(i=0;i<WPAD_MAX_WIIMOTES;i++) {
			if(wpads[i])
				wpad_merge(i, &bd, &bh, &bu);
		}
	}

	// No controller pressed the D-pad this frame: those holding it repeat.
	if (dpad_remote < 0 && dpad_gc < 0) {
		dpad_remote = dpad_remote_held;
		dpad_gc = dpad_gc_held;
	}

	// The USB keyboard, as a Wii Remote. Print Screen is the screenshot button,
	// which takes one (with Z held) only in an ENABLE_SCREENSHOTS build.
	keyboard_scan ();
	bd |= (keyboard_down () & 0xffff) << 16;
	bh |= (keyboard_held () & 0xffff) << 16;
	bu |= (keyboard_up () & 0xffff) << 16;
	if(keyboard_key_down (KEYMAP_PRINT_SCREEN))
		bd |= PADS_SCREENSHOT;

	// Everything so far is at the Wii; the PC's press below is not.
	local = (bd | bh) != 0 || pointer_owner >= 0;

	// A press from the PC: down this frame, up the next.
	if (queued_up) {
		bu |= queued_up;
		queued_up = 0;
	} else if (queued_tail != queued_head) {
		queued_up = queued[queued_tail % QUEUED_MAX];
		bd |= queued_up;
		bh |= queued_up;
		++queued_tail;
	}

	if (down)
		*down = bd;

	if (held)
		*held = bh;

	if (up)
		*up = bu;
}

bool controls_local(void) {
	return local;
}

bool controls_queue_press(u32 buttons) {
	if (queued_head - queued_tail >= QUEUED_MAX)
		return false;
	queued[queued_head % QUEUED_MAX] = buttons;
	++queued_head;
	return true;
}

bool controls_ir (s32 *x, s32 *y, f32 *roll) {
	if (pointer_owner >= 0 && wpads[pointer_owner] && wpads[pointer_owner]->ir.valid) {
		*x = wpads[pointer_owner]->ir.x - 64;
		*y = wpads[pointer_owner]->ir.y - 64;

		if(roll)
			*roll = -wpads[pointer_owner]->ir.angle / 180.0 * M_PI;
		return true;
	} else {
		return false;
	}
}

// Whether GameCube port chan has a controller with a motor: found by the last
// scan, and not a WaveBird (SI_GetType answers from its cache, at once).
static bool gc_motor(s32 chan) {
	u32 type;

	if (chan < 0 || !(gc_connected & (1 << chan)))
		return false;
	type = SI_GetType(chan);
	return (type & SI_TYPE_MASK) == SI_TYPE_GC && !(type & SI_GC_NOMOTOR);
}

static void gc_motor_stop(void) {
	if (gc_rumbling >= 0) {
		PAD_ControlMotor(gc_rumbling, PAD_MOTOR_STOP_HARD);
		gc_rumbling = -1;
	}
}

static void remote_motor_stop(void) {
	if (remote_rumbling >= 0) {
		WPAD_Rumble(remote_rumbling, 0);
		remote_rumbling = -1;
	}
}

bool controls_rumble_pick(controls_rumble_to to, controls_motors *m) {
	m->remote = m->gc = -1;

	// The controller that moved the focus, and only it: not every remote
	// connected nor every GameCube pad plugged in (a second player's, or one
	// lying on the floor).
	if (to == CONTROLS_RUMBLE_POINTER) {
		m->remote = pointer_owner;
	} else if (to == CONTROLS_RUMBLE_DPAD) {
		m->remote = dpad_remote;
		m->gc = dpad_gc;
	}

	// A remote, unless HOME > Controller settings turned its rumble off (the
	// agent would stop the motor at once).
	if (m->remote >= 0 && !hbc_agent_remote_rumble(m->remote))
		m->remote = -1;

	// A GameCube controller, with Controller settings > GameCube rumble on.
	if (m->gc >= 0 && !(hbc_agent_gc_rumble() && gc_motor(m->gc)))
		m->gc = -1;

	return m->remote >= 0 || m->gc >= 0;
}

bool controls_rumble_start(const controls_motors *m) {
	bool started = false;

	if (m->remote >= 0) {
		if (remote_rumbling != m->remote)
			remote_motor_stop();
		if (WPAD_Rumble(m->remote, 1) == WPAD_ERR_NONE) {
			remote_rumbling = m->remote;
			started = true;
		}
	}

	if (m->gc >= 0) {
		if (gc_rumbling != m->gc)
			gc_motor_stop();
		PAD_ControlMotor(m->gc, PAD_MOTOR_RUMBLE);
		gc_rumbling = m->gc;
		started = true;
	}

	return started;
}

bool controls_rumble(controls_rumble_to to) {
	controls_motors m;

	if (to == CONTROLS_RUMBLE_STOP) {
		remote_motor_stop();
		gc_motor_stop();
		return false;
	}

	return controls_rumble_pick(to, &m) && controls_rumble_start(&m);
}

static s32 wpad_sticky(int chan) {
	s32 sy = 0;
	if(wpads[chan]) {
		switch(wpads[chan]->exp.type) {
			case WPAD_EXP_NUNCHUK:
				sy = wpads[chan]->exp.nunchuk.js.pos.y - wpads[chan]->exp.nunchuk.js.center.y;
				break;
			case WPAD_EXP_CLASSIC:
				sy = (wpads[chan]->exp.classic.ljs.pos.y - wpads[chan]->exp.classic.ljs.center.y) * 4;
				break;
			case WPAD_EXP_GUITARHERO3:
				sy = (wpads[chan]->exp.gh3.js.pos.y - wpads[chan]->exp.gh3.js.center.y) * 4;
				break;
		}
	}
	return sy;
}

#define DEADZONE 10

s32 deadzone(s32 v) {
	if(v > DEADZONE)
		return v - DEADZONE;
	if(v < -DEADZONE)
		return v + DEADZONE;
	return 0;
}

s32 controls_sticky(void) {
	s32 sy;
	int i;
	sy = 0;
	for(i=0;i<PAD_CHANMAX;i++)
		sy += deadzone(PAD_StickY(i));
	if(pointer_owner >= 0) {
		sy += deadzone(wpad_sticky(pointer_owner));
	} else {
		for(i=0;i<WPAD_MAX_WIIMOTES;i++) {
			sy += deadzone(wpad_sticky(i));
		}
	}
	return sy;
}

void controls_set_ir_threshold(int on) {
	int i;
	for(i=0;i<WPAD_MAX_WIIMOTES;i++) {
		if(on)
			WPAD_SetIdleThresholds(i, WPAD_THRESH_DEFAULT_BUTTONS, 10, WPAD_THRESH_DEFAULT_ACCEL, WPAD_THRESH_DEFAULT_JOYSTICK, WPAD_THRESH_DEFAULT_BALANCEBOARD, WPAD_THRESH_DEFAULT_MOTION_PLUS);
		else
			WPAD_SetIdleThresholds(i, WPAD_THRESH_DEFAULT_BUTTONS, WPAD_THRESH_DEFAULT_IR, WPAD_THRESH_DEFAULT_ACCEL, WPAD_THRESH_DEFAULT_JOYSTICK, WPAD_THRESH_DEFAULT_BALANCEBOARD, WPAD_THRESH_DEFAULT_MOTION_PLUS);
	}
}
