#include <ogcsys.h>
#include <ogc/system.h>

#include "../../../sdk/hbc_agent/agent_int.h"
#include "../../../sdk/hbc_agent/way_out.h"
#include "../config.h"
#include "leave.h"

// The reset may be an ES launch (the System Menu's): never cut one short.
_Static_assert(LEAVE_RESET_MS >= WAY_OUT_LAUNCH_MS + 5000, "a slow launch would be reset");

// In the timer interrupt, whatever the threads are stuck in.
static void too_long(syswd_t alarm, void *arg) {
	(void) alarm;
	(void) arg;
	agent_reset_only();   // returns only where nothing resets (Dolphin)
}

void leave_watchdog(u32 ms) {
	static syswd_t alarm = SYS_WD_NULL;
	struct timespec ts = { ms / 1000, (ms % 1000) * 1000000 };

	if (alarm == SYS_WD_NULL && SYS_CreateAlarm(&alarm) < 0)
		return;
	SYS_CancelAlarm(alarm);
	if (ms)
		SYS_SetAlarm(alarm, &ts, too_long, NULL);
}
