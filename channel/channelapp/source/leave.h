#ifndef HBC_LEAVE_H
#define HBC_LEAVE_H

#include <gctypes.h>

// HBC leaves behind a black screen, through IOS calls with no time limit:
// libogc's way to the System Menu ends WiiConnect24 first (net_wc24cleanup()),
// and with that part of IOS stuck the Wii would sit there until the power is
// cut. leave_watchdog() is the limit: after ms the Wii resets, as the agent does
// when IOS is wedged (STM's hot reset, then HW_RESETS with AHBPROT open; never
// HW_RESETS on a vWii). It runs from an alarm, so it waits for no thread and for
// no answer from IOS. Calling it again moves the limit; 0 ends it.
#define LEAVE_CLEANUP_MS 30000   // HBC's own clean-up, NAND writes and all
#define LEAVE_RESET_MS 5000      // the reset itself
#define LEAVE_RELOAD_MS 20000    // a fresh IOS and the channel again

void leave_watchdog(u32 ms);

#endif
