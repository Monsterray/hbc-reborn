#include <ogcsys.h>
#include <ogc/system.h>

#include "../../../sdk/hbc_agent/agent_int.h"
#include "../../../sdk/hbc_agent/way_out.h"
#include "../config.h"
#include "bootscreen.h"
#include "controls.h"
#include "leave.h"

// The reset may be an ES launch (the System Menu's): never cut one short.
_Static_assert(LEAVE_RESET_MS >= WAY_OUT_LAUNCH_MS + 5000, "a slow launch would be reset");

// In the timer interrupt, whatever the threads are stuck in.
static void too_long(syswd_t alarm, void *arg) {
	(void) alarm;
	(void) arg;
	agent_reset_only();   // returns only where nothing resets (Dolphin)
}

static syswd_t alarm = SYS_WD_NULL;
static volatile bool leaving, pressed, busy;

static void arm(u32 ms, alarmcallback fn) {
	struct timespec ts = { ms / 1000, (ms % 1000) * 1000000 };

	if (alarm != SYS_WD_NULL)
		SYS_SetAlarm(alarm, &ts, fn, NULL);
}

void leave_init(void) {
	SYS_CreateAlarm(&alarm);
}

void leave_watchdog(u32 ms) {
	leaving = true;
	SYS_CancelAlarm(alarm);
	if (ms)
		arm(ms, too_long);
}

// In the timer interrupt: a press was not acted on yet.
static void pressed_check(syswd_t a, void *arg) {
	if (!main_exit_asked())   // pressed during start-up, which drops it
		pressed = false;
	else if (!busy && bootscreen_still_ms() >= LEAVE_PRESS_MS)
		too_long(a, arg);
	else
		arm(LEAVE_PRESS_MS, pressed_check);
}

void leave_pressed(void) {
	if (leaving || pressed)
		return;
	pressed = true;
	arm(LEAVE_PRESS_MS, pressed_check);
}

void leave_busy(bool on) {
	if (!on)
		bootscreen_tick();   // the count starts again
	busy = on;
}
