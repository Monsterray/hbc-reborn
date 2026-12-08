// Host stand-in: controls.c includes it but uses nothing from it; kbdui's
// ku_app.c reads the clock (tests/host/kbdui_app_host: a tick is a ms).
#ifndef __LWP_WATCHDOG_H__
#define __LWP_WATCHDOG_H__
#include <gctypes.h>
u64 gettime(void);
#define ticks_to_millisecs(ticks) (ticks)
#endif
