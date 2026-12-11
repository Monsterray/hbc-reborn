/* Host stand-in for libogc's irq.h (tests/host/miigx_host): no interrupts
 * on the PC; the draw-sync callback (gxrec.c) runs inside GX_SetDrawSync. */
#ifndef __IRQ_H__
#define __IRQ_H__

#include <gctypes.h>

static inline u32 IRQ_Disable(void) {
	return 0;
}

static inline void IRQ_Restore(u32 level) {
	(void) level;
}

#endif
