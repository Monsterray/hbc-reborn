#include <string.h>

#include "sigscan.h"

static const unsigned char sig_sites[SIGSCAN_PATTERNS][4] = {
	{ 0x20, 0x07, 0x23, 0xA2 },	// movs r0, #7; movs r3, #0xA2
	{ 0x20, 0x07, 0x4B, 0x0B },	// movs r0, #7; ldr r3, [pc, #44]
};

int sigscan_find(const unsigned char *buf, size_t len, size_t offsets[SIGSCAN_MAX_SITES]) {
	int per[SIGSCAN_PATTERNS] = { 0 };
	int n = 0, i;
	size_t p;

	for (p = 0; p + 4 <= len; p += 2) {
		for (i = 0; i < SIGSCAN_PATTERNS; ++i) {
			if (memcmp(buf + p, sig_sites[i], 4))
				continue;
			if (++per[i] > SIGSCAN_MAX_PER_PATTERN)
				return -1;
			offsets[n++] = p;
			break;
		}
	}
	return n;
}
