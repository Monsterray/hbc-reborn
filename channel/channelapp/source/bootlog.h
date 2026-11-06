#ifndef _BOOTLOG_H_
#define _BOOTLOG_H_

#include <gctypes.h>

// Timed breadcrumbs around the blocking IOS calls of HBC's start-up (USB,
// ISFS, ES, WPAD, the network, the drive scan). A call logged in with no
// way out names the one IOS never answered; the calls that started after it
// and are still in show what waits behind it.
//
// They are kept in memory and reach the PC three ways:
//  - `hbc.py status`, "calls" (in and out in ms since the start of main,
//    the thread, the return code), once HBC answers on the network;
//  - the TV: when the menu is not up 5 s after the start, a list of the
//    calls is drawn on the framebuffer and redrawn twice a second, so a
//    black screen shows what it waits on (and the bench capture records it);
//  - DEV > Log and `hbc.py log`: one line for each call that took 50 ms or
//    more, as it comes back.
//
// Times are in ms on devnet_boot_mark's clock (devnet_early_init).

// Logs the call in; returns its slot for bootlog_out (-1 when none is free).
int bootlog_in(const char *call);
// Logs the call out with its return code.
void bootlog_out(int slot, s32 rc);

// rc = BOOTLOG("name", expr): expr timed, its value as the return code.
#define BOOTLOG(call, expr) ({ \
	int _bl_slot = bootlog_in(call); \
	s32 _bl_rc = (s32) (expr); \
	bootlog_out(_bl_slot, _bl_rc); \
	_bl_rc; })
// The same for a call with no value.
#define BOOTLOG_VOID(call, stmt) do { \
	int _bl_slot = bootlog_in(call); \
	stmt; \
	bootlog_out(_bl_slot, 0); } while (0)

// Names the calling thread in the log ("main", "net", "scan", ...).
void bootlog_thread(const char *name);

// Opens the IOS device nodes start-up uses (USB, NAND, network) without
// waiting, each logged as a "probe" call: one IOS never answers stays in.
// Then starts the thread that shows the calls on the TV when the menu is
// late. After gfx_init_video.
void bootlog_start(void);
// The menu is about to draw its first frame: the TV list stops (and a draw
// in progress ends first). Logs the "first_frame" startup mark.
void bootlog_menu_up(void);

// ,"calls":{...} for HBCS.
int bootlog_json(char *buf, int size);

#endif
