/* The TEV setters' register words (tests/host/miigx_host), for
 * test_miidraw.py's MiiGXTest.test_tev_words_are_libogcs: a fixed run of
 * calls (GX_SetTevOrder, ColorIn, AlphaIn, ColorOp, AlphaOp, KColorSel,
 * SwapMode, SwapModeTable), one line each, "call args: words", every word
 * as the GPU gets it (the BP register's address in the top byte). Built
 * twice: with gxrec.c, and with -DPACK_LIBOGC against libogc's own setters
 * (the test cuts them out of a libogc source tree), which define
 * pack_init, pack_words and pack_n. */

#include <stdio.h>

#ifdef PACK_LIBOGC
#include <stdint.h>
typedef uint8_t u8;
typedef uint32_t u32;
void GX_SetTevOrder(u8 stage, u8 texcoord, u32 texmap, u8 color);
void GX_SetTevColorIn(u8 stage, u8 a, u8 b, u8 c, u8 d);
void GX_SetTevAlphaIn(u8 stage, u8 a, u8 b, u8 c, u8 d);
void GX_SetTevColorOp(u8 stage, u8 op, u8 bias, u8 scale, u8 clamp, u8 reg);
void GX_SetTevAlphaOp(u8 stage, u8 op, u8 bias, u8 scale, u8 clamp, u8 reg);
void GX_SetTevKColorSel(u8 stage, u8 sel);
void GX_SetTevSwapMode(u8 stage, u8 ras, u8 tex);
void GX_SetTevSwapModeTable(u8 id, u8 r, u8 g, u8 b, u8 a);
void pack_init(void);
extern u32 pack_words[4];
extern int pack_n;
#else
#include <ogc/gx.h>
#include "gxrec.h"

u32 pack_words[4];
int pack_n;

/* gxrec's registers at libogc's BP addresses (GX_Init): RAS1_TREF n 0x28 + n,
 * TEV_COLOR_ENV and TEV_ALPHA_ENV of stage i 0xc0 + 2i and 0xc1 + 2i,
 * TEV_KSEL n 0xf6 + n. */
static void sent(int reg, u32 v) {
	u32 bp = reg >= GXR_CULL ? 0 : reg >= GXR_KSEL0 ? 0xf6u + (u32) (reg - GXR_KSEL0) :
			 reg >= GXR_TEVA0 ? 0xc1u + 2u * (u32) (reg - GXR_TEVA0) :
			 reg >= GXR_TEVC0 ? 0xc0u + 2u * (u32) (reg - GXR_TEVC0) : 0x28u + (u32) reg;

	if (pack_n < 4)
		pack_words[pack_n++] = bp << 24 | v;
}

static void pack_init(void) {
	gxr_reset();
	gxr_send_hook = sent;
}
#endif

static u32 seed = 1;

static u32 rnd(u32 n) {
	seed = seed * 1103515245u + 12345u;
	return (seed >> 8) % n;
}

/* Arguments as an app may pass them, past each field's width too (both
 * mask); not those libogc would index its tables with out of range. */
static u8 any(void) {
	return (u8) rnd(256);
}

int main(void) {
	static const u32 maps[] = { 0, 1, 2, 3, 4, 5, 6, 7, 8, 0x100, 0x103, 0xff };
	static const u8 coords[] = { 0, 1, 2, 3, 4, 5, 6, 7, 8, 0xff };
	static const u8 colors[] = { 0, 1, 2, 3, 4, 5, 6, 7, 8, 0xff };
	int i, k;

	pack_init();
	for (i = 0; i < 6000; ++i) {
		u8 s = (u8) rnd(16), a = any(), b = any(), c = any(), d = any(), e = any();
		u8 op = rnd(2) ? (u8) rnd(2) : a, id = (u8) rnd(4);   /* add or sub half the time */

		pack_n = 0;
		switch (rnd(8)) {
		case 0: {
			u8 tc = coords[rnd(10)], col = colors[rnd(10)];
			u32 map = maps[rnd(12)];

			GX_SetTevOrder(s, tc, map, col);
			printf("order %u %u %x %u:", s, tc, (unsigned) map, col);
			break;
		}
		case 1:
			GX_SetTevColorIn(s, a, b, c, d);
			printf("colorin %u %u %u %u %u:", s, a, b, c, d);
			break;
		case 2:
			GX_SetTevAlphaIn(s, a, b, c, d);
			printf("alphain %u %u %u %u %u:", s, a, b, c, d);
			break;
		case 3:
			GX_SetTevColorOp(s, op, b, c, d, e);
			printf("colorop %u %u %u %u %u %u:", s, op, b, c, d, e);
			break;
		case 4:
			GX_SetTevAlphaOp(s, op, b, c, d, e);
			printf("alphaop %u %u %u %u %u %u:", s, op, b, c, d, e);
			break;
		case 5:
			GX_SetTevKColorSel(s, a);
			printf("ksel %u %u:", s, a);
			break;
		case 6:
			GX_SetTevSwapMode(s, a, b);
			printf("swap %u %u %u:", s, a, b);
			break;
		default:
			GX_SetTevSwapModeTable(id, a, b, c, d);
			printf("table %u %u %u %u %u:", id, a, b, c, d);
			break;
		}
		for (k = 0; k < pack_n; ++k)
			printf(" %08x", (unsigned) pack_words[k]);
		printf("\n");
	}
	return 0;
}
