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

// Sites seen on real IOS builds (tests/wii/wii_sigscan_probe.py prints the
// lines to add). On the dev Wii, 2026-11-09, bench job 20261109-093314-9a8fe6:
// IOS 58 v6175 has one site, 20 07 4B 0B at 0x93A75626, in ES above IOS's
// heap start (0x93600000). The same bytes also sit at 0x91009696, below the
// heap start, in the PPC's half of MEM2: a copy, which the scan never sees
// because it starts at the heap. An IOS not listed here is not patched, so
// the update install refuses on it until its probe report is added.
const sigscan_site sigscan_sites[] = {
	{ 58, 6175, 0x93A75626ul, {
		0x20, 0x00, 0x31, 0x01, 0x29, 0x13, 0xd9, 0xf1, 0x28, 0x00, 0xd0, 0x01, 0x20, 0x00, 0xe0, 0x00,
		0x20, 0x07, 0x4b, 0x0b, 0x44, 0x9d, 0xbc, 0x78, 0x46, 0x98, 0x46, 0xa1, 0x46, 0xaa, 0x46, 0xb3 } },
};
const int sigscan_site_count = sizeof(sigscan_sites) / sizeof(sigscan_sites[0]);

int sigscan_known(int ios, int revision, const unsigned char *buf, size_t len, unsigned long base,
				  const size_t *offsets, int found) {
	int i, j, expected = 0;

	if (found <= 0)
		return -1;
	for (i = 0; i < sigscan_site_count; ++i)
		if (sigscan_sites[i].ios == ios && sigscan_sites[i].revision == revision)
			++expected;
	if (expected != found)
		return -1;
	for (j = 0; j < found; ++j) {
		size_t at = offsets[j];
		int ok = 0;

		if (at < SIGSCAN_AROUND / 2 || at + SIGSCAN_AROUND / 2 > len)
			return -1;
		for (i = 0; i < sigscan_site_count && !ok; ++i) {
			const sigscan_site *s = &sigscan_sites[i];

			ok = s->ios == ios && s->revision == revision && s->addr == base + at &&
				 !memcmp(buf + at - SIGSCAN_AROUND / 2, s->around, SIGSCAN_AROUND);
		}
		if (!ok)
			return -1;
	}
	return 0;
}
