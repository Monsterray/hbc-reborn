// The transfer line's progress circle (channel/channelapp/source/transfer_arc)
// on a PC; tests/host/test_transfer_arc.py drives it.
//
// usage: transfer_arc_host check
//            the renderer against the circle worked out pixel by pixel, for
//            fills 0..256 step 5 and starts 0..255 step 7, and
//            transfer_arc_amount's rounding; exits nonzero on a difference
//        transfer_arc_host FILLED START [FILLED START ...]
//            each circle's alpha, one byte per pixel in rows (24 x 24 each)

#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "transfer_arc.h"
#ifdef _WIN32
#include <fcntl.h>
#include <io.h>
#endif

// The circle worked out pixel by pixel, with no table: what the renderer
// must give.
static void direct(unsigned char *pixels, unsigned filled, unsigned start)
{
	const float tau = 6.28318530718f;

	for (unsigned y = 0; y < TRANSFER_ARC_SIZE; ++y)
		for (unsigned x = 0; x < TRANSFER_ARC_SIZE; ++x) {
			unsigned alpha = 0;

			for (unsigned sy = 0; sy < 2; ++sy)
				for (unsigned sx = 0; sx < 2; ++sx) {
					float dx = x + 0.25f + 0.5f * sx - TRANSFER_ARC_SIZE / 2;
					float dy = y + 0.25f + 0.5f * sy - TRANSFER_ARC_SIZE / 2;
					float radius = sqrtf(dx * dx + dy * dy);

					if (radius < 7.5f || radius > 10.0f)
						continue;
					float angle = atan2f(dx, -dy);
					if (angle < 0)
						angle += tau;
					unsigned turn = (unsigned) (angle * TRANSFER_ARC_TURN / tau);
					turn = (turn + TRANSFER_ARC_TURN - start) % TRANSFER_ARC_TURN;
					alpha += turn < filled ? 255 : 48;
				}
			unsigned offset = ((y / 4) * (TRANSFER_ARC_SIZE / 4) + x / 4) * 64 +
					  ((y % 4) * 4 + x % 4) * 2;
			pixels[offset] = (alpha + 2) / 4;
			pixels[offset + 1] = 255;
			pixels[offset + 32] = 255;
			pixels[offset + 33] = 255;
		}
}

static int check(void)
{
	unsigned char want[TRANSFER_ARC_SIZE * TRANSFER_ARC_SIZE * 4];
	unsigned char got[TRANSFER_ARC_SIZE * TRANSFER_ARC_SIZE * 4];
	int bad = 0;

	for (unsigned filled = 0; filled <= TRANSFER_ARC_TURN; filled += 5)
		for (unsigned start = 0; start < TRANSFER_ARC_TURN; start += 7) {
			direct(want, filled, start);
			transfer_arc_render(got, filled, start);
			if (memcmp(want, got, sizeof(got))) {
				printf("differs: filled %u start %u\n", filled, start);
				bad = 1;
			}
		}
	assert(transfer_arc_amount(0, 0) == 0);
	assert(transfer_arc_amount(0, 100) == 0);
	assert(transfer_arc_amount(25, 100) == 64);
	assert(transfer_arc_amount(100, 100) == 256);
	assert(transfer_arc_amount(101, 100) == 256);
	assert(transfer_arc_amount(UINT32_MAX - 1, UINT32_MAX) == 255);
	return bad;
}

int main(int argc, char **argv)
{
	unsigned char pixels[TRANSFER_ARC_SIZE * TRANSFER_ARC_SIZE * 4 + 2];

	if (argc == 2 && !strcmp(argv[1], "check"))
		return check();
	assert(argc % 2 == 1);
#ifdef _WIN32
	_setmode(_fileno(stdout), _O_BINARY);	// alpha 10 is a byte, not a line end
#endif
	for (int i = 1; i + 1 < argc; i += 2) {
		// A guard byte on each side: the renderer writes its 4 bytes a pixel only.
		pixels[0] = pixels[sizeof(pixels) - 1] = 123;
		transfer_arc_render(pixels + 1, strtoul(argv[i], NULL, 10), strtoul(argv[i + 1], NULL, 10));
		assert(pixels[0] == 123 && pixels[sizeof(pixels) - 1] == 123);
		for (unsigned y = 0; y < TRANSFER_ARC_SIZE; ++y)
			for (unsigned x = 0; x < TRANSFER_ARC_SIZE; ++x) {
				unsigned offset = 1 + ((y / 4) * (TRANSFER_ARC_SIZE / 4) + x / 4) * 64 +
						  ((y % 4) * 4 + x % 4) * 2;

				assert(pixels[offset + 1] == 255);
				assert(pixels[offset + 32] == 255 && pixels[offset + 33] == 255);
				putchar(pixels[offset]);
			}
	}
	return 0;
}
