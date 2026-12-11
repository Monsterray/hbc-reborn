/* Host stand-in for libogc's lwp_watchdog.h (tests/host/miigx_host): the
 * time base, counting one a call so a mii_gpu_begin/end pair spans a tick. */
#ifndef __LWP_WATCHDOG_H__
#define __LWP_WATCHDOG_H__

#include <gctypes.h>

static inline u64 gettime(void) {
	static u64 t;

	return ++t;
}

#endif
