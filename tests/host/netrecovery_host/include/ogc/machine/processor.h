// No interrupts on a PC: disabling them is a no-op.
#pragma once
#include <stdint.h>
typedef uint32_t u32;
typedef uint64_t u64;
#define _CPU_ISR_Disable(x) ((x) = 0)
#define _CPU_ISR_Restore(x) ((void) (x))
