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

// The bytes compared around a known site: 16 before it and 16 from it.
#define SIGSCAN_AROUND 32

// A site seen on a real IOS build: its address and the bytes around it,
// read on a Wii by tests/apps/sigscan_probe.
typedef struct {
	int ios, revision;
	unsigned long addr;
	unsigned char around[SIGSCAN_AROUND];
} sigscan_site;

// 0 when the IOS running is a build in the table and the scan found exactly
// that build's sites: every one at its address, with the same 32 bytes around
// it, and none missing. -1 otherwise: an IOS nobody has checked, or bytes
// that differ, and then nothing is patched. base is buf's address in the
// Wii's memory (the address offsets[] count from).
int sigscan_known(int ios, int revision, const unsigned char *buf, size_t len, unsigned long base,
				  const size_t *offsets, int found);

// The table itself, for the host tests.
extern const sigscan_site sigscan_sites[];
extern const int sigscan_site_count;

#endif
