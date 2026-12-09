// No interrupts on a PC: disabling them is a no-op.
#pragma once
#include <gctypes.h>
#define _CPU_ISR_Disable(x) ((x) = 0)
#define _CPU_ISR_Restore(x) ((void) (x))
