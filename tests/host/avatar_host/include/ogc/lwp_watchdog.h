// Host stand-in for libogc's clock (tests/host/avatar_host): main.c's
// gettime() is a fake clock, one tick a microsecond.
#ifndef __LWP_WATCHDOG_H__
#define __LWP_WATCHDOG_H__
#include <gctypes.h>
u64 gettime(void);
#define diff_msec(start, end) ((u32) (((end) - (start)) / 1000))
#define diff_usec(start, end) ((u32) ((end) - (start)))
#define secs_to_ticks(s) ((u64) (s) * 1000000)
#define ticks_to_microsecs(t) ((u64) (t))
#endif
