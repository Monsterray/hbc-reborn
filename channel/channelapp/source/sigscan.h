#ifndef _SIGSCAN_H_
#define _SIGSCAN_H_

#include <stddef.h>

// The search for IOS's signature check sites (see nandperm.c), apart from
// libogc so that a PC can test it.

#define SIGSCAN_PATTERNS 2
#define SIGSCAN_MAX_PER_PATTERN 2
#define SIGSCAN_MAX_SITES (SIGSCAN_PATTERNS * SIGSCAN_MAX_PER_PATTERN)

// Looks in buf[0..len) for the two exact 4 byte patterns, at even offsets
// only (buf itself must be 2 byte aligned in the real address space). Stores
// the offsets of the matches, at most SIGSCAN_MAX_SITES, and returns how many.
// Returns -1, with nothing to patch, if one pattern matches more than
// SIGSCAN_MAX_PER_PATTERN times: then IOS is not the one this was made for.
// The 2 offset byte (the 7 to patch) is at offsets[i] + 1.
int sigscan_find(const unsigned char *buf, size_t len, size_t offsets[SIGSCAN_MAX_SITES]);

#endif
