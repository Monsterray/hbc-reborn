// Host stand-in for libogc's ogc/cache.h: a PC has no cache to invalidate.
#ifndef __CACHE_H__
#define __CACHE_H__
#define DCInvalidateRange(p, n) ((void) (p), (void) (n))
#define DCFlushRange(p, n) ((void) (p), (void) (n))
#endif
