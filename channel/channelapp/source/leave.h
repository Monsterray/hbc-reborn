#ifndef HBC_LEAVE_H
#define HBC_LEAVE_H

#include <gctypes.h>

// HBC leaves behind a black screen, through IOS calls with no time limit:
// libogc's way to the System Menu ends WiiConnect24 first (net_wc24cleanup()),
// and with that part of IOS stuck the Wii would sit there until the power is
// cut. leave_watchdog() is the limit: after ms the Wii resets, as the agent does
// when IOS is wedged (STM's hot reset, then HW_RESETS with AHBPROT open; never
// HW_RESETS on a vWii). It runs from an alarm, so it waits for no thread. It does
// ask IOS for STM's reset, but polls for the answer with a limit (0.5 s for an
// ack, 1 s for a reply) and goes on to HW_RESETS without one. Calling it again
// moves the limit; 0 ends it.
#define LEAVE_CLEANUP_MS 30000   // HBC's own clean-up, NAND writes and all
#define LEAVE_RESET_MS 15000     // the reset itself: an ES launch may take 10 s
#define LEAVE_RELOAD_MS 20000    // a fresh IOS and the channel again
#define LEAVE_PRESS_MS 10000     // RESET or Power, and no frame drawn since

// Makes the alarm. In a thread, before the button callbacks are set.
void leave_init(void);
void leave_watchdog(u32 ms);

// RESET or Power was pressed (from its callback). A frozen menu never looks at
// the press, so the Wii resets the same way once the menu (or the HOME overlay)
// has drawn no frame for LEAVE_PRESS_MS. Ends at the first leave_watchdog().
void leave_pressed(void);
// The main thread draws nothing for a while and is fine: a launch, a theme.
void leave_busy(bool on);

#endif
