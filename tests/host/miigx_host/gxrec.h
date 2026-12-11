/* The recording GX's registers (gxrec.c): what libogc keeps a copy of
 * (gxr_shadow) and what the GPU has (gxr_hw). */
#ifndef GXREC_H
#define GXREC_H

#include <gctypes.h>

/* As libogc keeps them: TREF n and KSEL n each hold stages 2n and 2n+1
 * (KSEL also half a swap table), TEVC and TEVA one a stage. */
enum {
	GXR_TREF0, GXR_TEVC0 = GXR_TREF0 + 8, GXR_TEVA0 = GXR_TEVC0 + 16, GXR_KSEL0 = GXR_TEVA0 + 16,
	GXR_CULL = GXR_KSEL0 + 8, GXR_ZMODE, GXR_ZCOMPLOC, GXR_ACMP, GXR_BLEND,
	GXR_CUPDATE, GXR_AUPDATE, GXR_DSTALPHA, GXR_CURMTX, GXR_VCD, GXR_NUMTEV, GXR_NUMTEXGEN, GXR_NUMCHANS,
	GXR_CHAN0, GXR_MAT0 = GXR_CHAN0 + 4, GXR_AMB0 = GXR_MAT0 + 2, GXR_DITHER = GXR_AMB0 + 2, GXR_PIXFMT,
	GXR_COUNT
};

extern u32 gxr_shadow[GXR_COUNT], gxr_hw[GXR_COUNT];
extern int gxr_lists_recorded, gxr_lists_called, gxr_prims_called;
/* Called where the GPU draws, with gxr_hw as it draws with: each GX_Begin
 * outside a list, each primitive of a recorded list as it is replayed, and
 * once for a call of a list of primitives. NULL: none. */
extern void (*gxr_draw_hook)(void);
/* Called with each register word sent, to the GPU or into a list (pack.c
 * compares them with libogc's). NULL: none. */
extern void (*gxr_send_hook)(int reg, u32 v);

void gxr_reset(void);
const char *gxr_name(int reg);

#endif
