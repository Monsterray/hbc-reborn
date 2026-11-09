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

// Starts the thread that shows the calls on the TV when the menu is late,
// and opens IOS's NAND, ES, SD and network nodes without waiting, each
// logged as a "probe" call: one IOS never answers stays in. After
// gfx_init_video, so the list has a framebuffer.
void bootlog_start(void);

// Whether IOS's USB module answers the requests WPAD_Init starts with
// (/dev/usb/ven, its version, the Bluetooth device), all within `ms`. IOS58's USB module can wedge at IOS boot on a
// USB drive a reset left mid-transfer, until the drive is unplugged, and
// while USB requests wait in it every other IOS request waits too (the dev
// Wii, 2026-11-06: ES and NAND for 88 minutes). So nothing else should ask
// USB anything when this says false. The open stays pending in IOS.
bool bootlog_usb_check(u32 ms);
// bootlog_usb_check said no: HBC starts without USB drives and keyboards.
bool bootlog_usb_stuck(void);
// After bootlog_usb_check said no: disables every EHCI port with a device and
// waits up to `ms` for the stuck request to answer; if it does not, resets
// those ports (left disabled) and waits `ms` again. Only pulling the drive
// freed IOS on the dev Wii (2026-11-08): IOS_ReloadIOS waited 217 s behind
// the stuck request, and handing the port to the companion did nothing. The
// registers are written directly (AHBPROT), so this does not queue behind
// IOS. True: the stuck request answered. The drive is not seen at USB 2.0
// again until it is replugged or IOS resets the controller.
bool bootlog_usb_unplug(u32 ms);
// bootlog_usb_unplug freed USB: Wii Remotes work, USB drives stay off.
bool bootlog_usb_unplugged(void);
// USB was stuck at start-up and the drive has not been unplugged since: an
// app that reloads IOS would hang on it (IOS58, d2x rc1 and older cIOSes;
// d2x rc3 gives up after about 7 s). Only a pull or a replug clears the
// drive, not a reset. Reads the ports bootlog_usb_unplug disabled each call;
// once it sees the drive out it stays false. HBC asks before a menu launch
// and refuses a network one while this is true.
bool bootlog_usb_replug_needed(void);
// bootlog_usb_replug_needed saw the stuck drive come out.
bool bootlog_usb_replugged(void);
// HBC left that IOS for one whose USB answers (main_pre).
void bootlog_usb_reloaded(void);
// USB is stuck on the IOS HBC runs on: no Wii Remotes either (Bluetooth is
// /dev/usb/oh1, the stuck module); the GameCube controller still works.
bool bootlog_remotes_off(void);
// The menu is about to draw its first frame: the TV list stops (and a draw
// in progress ends first). Logs the "first_frame" startup mark.
void bootlog_menu_up(void);

// ,"calls":{...} for HBCS.
int bootlog_json(char *buf, int size);
// ,"ehci":"..." for HBCS: the EHCI schedule at each unplug step (none: "").
int bootlog_ehci_json(char *buf, int size);

#endif
