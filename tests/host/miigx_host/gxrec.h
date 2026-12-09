/* The recording GX's registers (gxrec.c): what libogc keeps a copy of
 * (gxr_shadow) and what the GPU has (gxr_hw). */
#ifndef GXREC_H
#define GXREC_H

#include <gctypes.h>

enum {
	GXR_TREF0, GXR_TEVC0 = GXR_TREF0 + 8, GXR_TEVA0 = GXR_TEVC0 + 4, GXR_KSEL0 = GXR_TEVA0 + 4,
	GXR_SWAP0 = GXR_KSEL0 + 4, GXR_CULL = GXR_SWAP0 + 4, GXR_ZMODE, GXR_ZCOMPLOC, GXR_ACMP, GXR_BLEND,
	GXR_CUPDATE, GXR_AUPDATE, GXR_DSTALPHA, GXR_CURMTX, GXR_VCD, GXR_NUMTEV, GXR_NUMTEXGEN, GXR_NUMCHANS,
	GXR_CHAN0, GXR_MAT0 = GXR_CHAN0 + 4, GXR_AMB0 = GXR_MAT0 + 2, GXR_COUNT = GXR_AMB0 + 2
};

extern u32 gxr_shadow[GXR_COUNT], gxr_hw[GXR_COUNT];
extern int gxr_lists_recorded, gxr_lists_called, gxr_prims_called;

void gxr_reset(void);
const char *gxr_name(int reg);

#endif
