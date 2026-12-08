// Host stand-in for libogc's ogc/lwp_watchdog.h: test.c's clock, one tick a
// millisecond, which moves only when the code waits (usleep, net_poll).
#ifndef __LWP_WATCHDOG_H__
#define __LWP_WATCHDOG_H__
#include <gctypes.h>
u64 gettime(void);
#define ticks_to_millisecs(ticks) ((u64) (ticks))
#define diff_ticks(t0, t1) ((u64) (t1) - (u64) (t0))
#endif
