// The harness's clock: milliseconds the harness sets.
#pragma once
#include <ogc/machine/processor.h>
extern u64 now;
static inline u64 gettime(void) { return now; }
#define ticks_to_millisecs(t) (t)
