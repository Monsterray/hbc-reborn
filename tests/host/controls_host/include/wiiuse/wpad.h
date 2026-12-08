// Host stand-in for what controls.c takes from libogc's wpad.h: WPADData's
// fields it reads, the buttons it maps, and the calls (tests/host/controls_host; sdk/kbdui/ku_app.c too, tests/host/kbdui_app_host).
#ifndef __WPAD_H__
#define __WPAD_H__

#include <gctypes.h>

#define WPAD_MAX_WIIMOTES 4
#define WPAD_FMT_BTNS_ACC_IR 2
#define WPAD_ERR_NONE 0
#define WPAD_ERR_NO_CONTROLLER -1
#define WPAD_ERR_NOT_READY -2

#define WPAD_EXP_NONE 0
#define WPAD_EXP_NUNCHUK 1
#define WPAD_EXP_CLASSIC 2
#define WPAD_EXP_GUITARHERO3 3

#define WPAD_BUTTON_2 0x0001
#define WPAD_BUTTON_1 0x0002
#define WPAD_BUTTON_B 0x0004
#define WPAD_BUTTON_A 0x0008
#define WPAD_BUTTON_MINUS 0x0010
#define WPAD_BUTTON_HOME 0x0080
#define WPAD_BUTTON_LEFT 0x0100
#define WPAD_BUTTON_RIGHT 0x0200
#define WPAD_BUTTON_DOWN 0x0400
#define WPAD_BUTTON_UP 0x0800
#define WPAD_BUTTON_PLUS 0x1000

#define WPAD_NUNCHUK_BUTTON_Z (0x0001u << 16)
#define WPAD_NUNCHUK_BUTTON_C (0x0002u << 16)

#define WPAD_CLASSIC_BUTTON_UP (0x0001u << 16)
#define WPAD_CLASSIC_BUTTON_LEFT (0x0002u << 16)
#define WPAD_CLASSIC_BUTTON_ZR (0x0004u << 16)
#define WPAD_CLASSIC_BUTTON_X (0x0008u << 16)
#define WPAD_CLASSIC_BUTTON_A (0x0010u << 16)
#define WPAD_CLASSIC_BUTTON_Y (0x0020u << 16)
#define WPAD_CLASSIC_BUTTON_B (0x0040u << 16)
#define WPAD_CLASSIC_BUTTON_ZL (0x0080u << 16)
#define WPAD_CLASSIC_BUTTON_FULL_R (0x0200u << 16)
#define WPAD_CLASSIC_BUTTON_PLUS (0x0400u << 16)
#define WPAD_CLASSIC_BUTTON_HOME (0x0800u << 16)
#define WPAD_CLASSIC_BUTTON_MINUS (0x1000u << 16)
#define WPAD_CLASSIC_BUTTON_FULL_L (0x2000u << 16)
#define WPAD_CLASSIC_BUTTON_DOWN (0x4000u << 16)
#define WPAD_CLASSIC_BUTTON_RIGHT (0x8000u << 16)

#define WPAD_GUITAR_HERO_3_BUTTON_STRUM_UP (0x0001u << 16)
#define WPAD_GUITAR_HERO_3_BUTTON_YELLOW (0x0008u << 16)
#define WPAD_GUITAR_HERO_3_BUTTON_GREEN (0x0010u << 16)
#define WPAD_GUITAR_HERO_3_BUTTON_BLUE (0x0020u << 16)
#define WPAD_GUITAR_HERO_3_BUTTON_RED (0x0040u << 16)
#define WPAD_GUITAR_HERO_3_BUTTON_ORANGE (0x0080u << 16)
#define WPAD_GUITAR_HERO_3_BUTTON_PLUS (0x0400u << 16)
#define WPAD_GUITAR_HERO_3_BUTTON_MINUS (0x1000u << 16)
#define WPAD_GUITAR_HERO_3_BUTTON_STRUM_DOWN (0x4000u << 16)

#define WPAD_THRESH_DEFAULT_BUTTONS 0
#define WPAD_THRESH_DEFAULT_IR 1
#define WPAD_THRESH_DEFAULT_ACCEL 20
#define WPAD_THRESH_DEFAULT_JOYSTICK 2
#define WPAD_THRESH_DEFAULT_BALANCEBOARD 60
#define WPAD_THRESH_DEFAULT_MOTION_PLUS 100

typedef struct {
	struct { int y; } pos, center;
} stub_joystick;

typedef struct {
	struct {
		int type;
		struct { stub_joystick js; } nunchuk;
		struct { stub_joystick ljs; } classic;
		struct { stub_joystick js; } gh3;
	} exp;
	struct {
		int valid;
		float x, y, angle;
		unsigned int vres[2];
	} ir;
	u32 btns_d, btns_h, btns_u;
} WPADData;

s32 WPAD_Init(void);
s32 WPAD_Shutdown(void);
s32 WPAD_SetDataFormat(s32 chan, s32 fmt);
s32 WPAD_SetVRes(s32 chan, u32 xres, u32 yres);
void WPAD_SetIdleTimeout(u32 seconds);
s32 WPAD_ScanPads(void);
s32 WPAD_Probe(s32 chan, u32 *type);
WPADData *WPAD_Data(int chan);
s32 WPAD_Rumble(s32 chan, int status);
s32 WPAD_SetIdleThresholds(s32 chan, s32 btns, s32 ir, s32 accel, s32 js, s32 wb, s32 mp);

#endif
