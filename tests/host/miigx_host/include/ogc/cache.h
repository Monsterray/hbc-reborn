/* Host stand-in for libogc's cache.h (tests/host/miigx_host): no cache on a
 * PC; DCZeroRange zeroes, as the Wii's dcbz does. memalign for Windows,
 * whose malloc.h has none. */
#ifndef __CACHE_H__
#define __CACHE_H__

#include <gctypes.h>

void DCFlushRange(void *start, u32 len);
void DCInvalidateRange(void *start, u32 len);
void DCZeroRange(void *start, u32 len);

#ifdef _WIN32
#include <stddef.h>
void *memalign(size_t align, size_t size);
#endif

#endif
