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

static int rumbling = 0;

// GameCube controllers for HBC's pulse (controls_rumble): the ports PAD_ScanPads
// last found, the one that last pressed a button (-1: none yet), and the one
// whose motor runs (-1: none).
static u32 gc_connected;
static s32 gc_owner = -1;
static s32 gc_rumbling = -1;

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
	controls_rumble (0);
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

void controls_scan (u32 *down, u32 *held, u32 *up) {
	u32 bd, bh, bu;
	int i;
	s32 last_owner;

	gc_connected = PAD_ScanPads ();

	// Every GameCube port, as the HOME overlay reads them.
	bd = bh = bu = 0;
	for(i=0;i<PAD_CHANMAX;i++) {
		u32 d = PAD_ButtonsDown (i);

		if (d)
			gc_owner = i;
		bd |= d;
		bh |= PAD_ButtonsHeld (i);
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

	last_owner = pointer_owner;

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
		bd |= wpad_button_transform(pointer_owner, wpads[pointer_owner]->btns_d);
		bh |= wpad_button_transform(pointer_owner, wpads[pointer_owner]->btns_h);
		bu |= wpad_button_transform(pointer_owner, wpads[pointer_owner]->btns_u);
	} else {
	// otherwise just mix all buttons together
		for(i=0;i<WPAD_MAX_WIIMOTES;i++) {
			if(wpads[i]) {
				bd |= wpad_button_transform(i, wpads[i]->btns_d);
				bh |= wpad_button_transform(i, wpads[i]->btns_h);
				bu |= wpad_button_transform(i, wpads[i]->btns_u);
			}
		}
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

	if(last_owner >= 0 && last_owner != pointer_owner && rumbling) {
		WPAD_Rumble (last_owner, 0);
		if(pointer_owner >= 0 && hbc_agent_remote_rumble(pointer_owner))
			WPAD_Rumble(pointer_owner, 1);
		else
			rumbling = 0;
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

bool controls_rumble(int rumble) {
	bool started = false;

	if (!rumble) {
		if(pointer_owner >= 0)
			WPAD_Rumble(pointer_owner, 0);
		rumbling = 0;
		gc_motor_stop();
		return false;
	}

	// The remote pointing at the screen, unless HOME > Controller settings
	// turned its rumble off (the agent would stop the motor at once).
	if (pointer_owner >= 0 && hbc_agent_remote_rumble(pointer_owner) &&
		WPAD_Rumble(pointer_owner, 1) == WPAD_ERR_NONE) {
		rumbling = 1;
		started = true;
	}

	// The GameCube controller last used, with Controller settings >
	// GameCube rumble on: the one in the user's hands, not every one plugged
	// in (a second player's, or one lying on the floor).
	if (hbc_agent_gc_rumble() && gc_motor(gc_owner)) {
		if (gc_rumbling != gc_owner)
			gc_motor_stop();
		PAD_ControlMotor(gc_owner, PAD_MOTOR_RUMBLE);
		gc_rumbling = gc_owner;
		started = true;
	}

	return started;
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
