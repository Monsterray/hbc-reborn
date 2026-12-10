/* Host stand-in for libogc's gccore.h (tests/host/gfx_host): the recording
 * GX (tests/host/miigx_host) for what HBC's gfx.c draws with, and what
 * gfx.c's video set-up names on top of it. Values as libogc's. */
#ifndef __GCCORE_H__
#define __GCCORE_H__

#include <stdio.h>
#include <stdlib.h>

#include <gctypes.h>
#include <ogc/cache.h>
#include <ogc/gu.h>
#include <ogc/gx.h>

#define GX_VA_CLR0 11
#define GX_CLR_RGBA 1
#define GX_RGBA8 5
#define GX_SRC_VTX 1
#define GX_LO_NOOP 5
#define GX_NEAR 0
#define GX_GM_1_0 0

#define TRUE 1
#define FALSE 0

#define VI_MAX_WIDTH_NTSC 720
#define VI_MAX_HEIGHT_NTSC 480
#define VI_MAX_WIDTH_PAL 720
#define VI_MAX_HEIGHT_PAL 574
#define COLOR_BLACK 0x00800080
#define MEM_K0_TO_K1(x) (x)

typedef struct _gx_rmodeobj {
	u32 viTVMode;
	u16 fbWidth;
	u16 efbHeight;
	u16 xfbHeight;
	u16 viXOrigin;
	u16 viYOrigin;
	u16 viWidth;
	u16 viHeight;
	u32 xfbMode;
	u8 field_rendering;
	u8 aa;
	u8 sample_pattern[12][2];
	u8 vfilter[7];
} GXRModeObj;

extern GXRModeObj TVPal576IntDfScale, TVPal576ProgScale;

void VIDEO_Init(void);
GXRModeObj *VIDEO_GetPreferredMode(GXRModeObj *mode);
void VIDEO_Configure(GXRModeObj *mode);
void VIDEO_Flush(void);
void VIDEO_WaitVSync(void);
void VIDEO_SetBlack(bool black);
void VIDEO_SetNextFramebuffer(void *fb);
void VIDEO_ClearFrameBuffer(GXRModeObj *mode, void *fb, u32 color);
u32 VIDEO_GetFrameBufferSize(GXRModeObj *mode);
void *SYS_AllocateFramebuffer(GXRModeObj *mode);

void *GX_Init(void *base, u32 size);
void GX_AbortFrame(void);
void GX_Flush(void);
void GX_SetDispCopyYScale(f32 scale);
void GX_SetDispCopySrc(u16 left, u16 top, u16 wd, u16 ht);
void GX_SetDispCopyDst(u16 wd, u16 ht);
void GX_SetDispCopyGamma(u8 gamma);
void GX_SetFieldMode(u8 field_mode, u8 half_aspect_ratio);
void GX_CopyDisp(void *dest, u8 clear);
void GX_PeekARGB(u16 x, u16 y, GXColor *color);
void GX_Color1u32(u32 c);

#endif
