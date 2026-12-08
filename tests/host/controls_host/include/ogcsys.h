// Host stand-in for what controls.c takes from ogcsys.h: the GameCube pad
// API, with libogc's values (tests/host/controls_host; sdk/kbdui/ku_app.c too, tests/host/kbdui_app_host).
#ifndef __OGCSYS_H__
#define __OGCSYS_H__

#include <gctypes.h>

#define PAD_CHANMAX 4

#define PAD_BUTTON_LEFT 0x0001
#define PAD_BUTTON_RIGHT 0x0002
#define PAD_BUTTON_DOWN 0x0004
#define PAD_BUTTON_UP 0x0008
#define PAD_TRIGGER_Z 0x0010
#define PAD_TRIGGER_R 0x0020
#define PAD_TRIGGER_L 0x0040
#define PAD_BUTTON_A 0x0100
#define PAD_BUTTON_B 0x0200
#define PAD_BUTTON_X 0x0400
#define PAD_BUTTON_Y 0x0800
#define PAD_BUTTON_START 0x1000

#define PAD_MOTOR_STOP 0
#define PAD_MOTOR_RUMBLE 1
#define PAD_MOTOR_STOP_HARD 2

u32 PAD_ScanPads(void);
u16 PAD_ButtonsDown(int chan);
u16 PAD_ButtonsHeld(int chan);
u16 PAD_ButtonsUp(int chan);
s8 PAD_StickY(int chan);
void PAD_ControlMotor(s32 chan, u32 cmd);

s32 CONF_GetPadMotorMode(void);

#endif
