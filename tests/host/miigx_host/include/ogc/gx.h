/* Host stand-in for libogc's gx.h (tests/host/miigx_host): the GX calls,
 * types and values sdk/mii's drawing uses (miidraw.c, miibody.c, miifx.c),
 * the values as libogc's. gxrec.c records what they send. */
#ifndef __GX_H__
#define __GX_H__

#include <gctypes.h>
#include <ogc/gu.h>

#define GX_FALSE 0
#define GX_TRUE 1
#define GX_DISABLE 0
#define GX_ENABLE 1

#define GX_PERSPECTIVE 0
#define GX_ORTHOGRAPHIC 1

#define GX_POSMTXARRAY 21
#define GX_NRMMTXARRAY 22
#define GX_TEXMTXARRAY 23

#define GX_VA_PTNMTXIDX 0
#define GX_VA_TEX0MTXIDX 1
#define GX_VA_POS 9
#define GX_VA_NRM 10
#define GX_VA_TEX0 13

#define GX_DIRECT 1
#define GX_INDEX8 2
#define GX_INDEX16 3

#define GX_POS_XYZ 1
#define GX_NRM_XYZ 0
#define GX_TEX_ST 1
#define GX_S8 1
#define GX_S16 3
#define GX_F32 4

#define GX_VTXFMT0 0
#define GX_VTXFMT1 1
#define GX_VTXFMT2 2

#define GX_QUADS 0x80
#define GX_TRIANGLES 0x90
#define GX_TRIANGLESTRIP 0x98

#define GX_PNMTX0 0
#define GX_PNMTX1 3
#define GX_PNMTX2 6
#define GX_TEXMTX0 30
#define GX_IDENTITY 60

#define GX_TG_MTX2x4 1
#define GX_TG_NRM 1
#define GX_TG_TEX0 4

#define GX_TEXCOORD0 0x0
#define GX_TEXCOORD1 0x1
#define GX_TEXCOORD3 0x3
#define GX_TEXCOORDNULL 0xff
#define GX_TEXMAP0 0
#define GX_TEXMAP1 1
#define GX_TEXMAP2 2
#define GX_TEXMAP5 5
#define GX_TEXMAP_NULL 0xff

#define GX_COLOR0 0
#define GX_ALPHA0 2
#define GX_COLOR0A0 4
#define GX_COLORNULL 0xff

#define GX_SRC_REG 0
#define GX_LIGHT0 0x001
#define GX_LIGHTNULL 0x000
#define GX_DF_NONE 0
#define GX_DF_CLAMP 2
#define GX_AF_NONE 2

#define GX_TEVSTAGE0 0
#define GX_TEVSTAGE1 1
#define GX_TEVSTAGE2 2
#define GX_TEVSTAGE3 3

#define GX_MODULATE 0
#define GX_DECAL 1
#define GX_BLEND 2
#define GX_REPLACE 3
#define GX_PASSCLR 4

#define GX_CC_CPREV 0
#define GX_CC_APREV 1
#define GX_CC_C0 2
#define GX_CC_TEXC 8
#define GX_CC_TEXA 9
#define GX_CC_RASC 10
#define GX_CC_ONE 12
#define GX_CC_KONST 14
#define GX_CC_ZERO 15

#define GX_CA_APREV 0
#define GX_CA_A0 1
#define GX_CA_TEXA 4
#define GX_CA_RASA 5
#define GX_CA_KONST 6
#define GX_CA_ZERO 7

#define GX_TEV_ADD 0
#define GX_TEV_SUB 1
#define GX_TB_ZERO 0
#define GX_CS_SCALE_1 0
#define GX_CS_DIVIDE_2 3
#define GX_TEVPREV 0
#define GX_TEVREG0 1

#define GX_KCOLOR0 0
#define GX_KCOLOR1 1
#define GX_TEV_KCSEL_K0 0x0C
#define GX_TEV_KCSEL_K1 0x0D
#define GX_TEV_KASEL_1 0x00

#define GX_TEV_SWAP0 0
#define GX_TEV_SWAP1 1
#define GX_TEV_SWAP2 2
#define GX_TEV_SWAP3 3
#define GX_CH_RED 0
#define GX_CH_GREEN 1
#define GX_CH_BLUE 2
#define GX_CH_ALPHA 3

#define GX_CULL_NONE 0
#define GX_CULL_BACK 2

#define GX_LEQUAL 3
#define GX_GREATER 4
#define GX_ALWAYS 7
#define GX_AOP_AND 0

#define GX_BM_NONE 0
#define GX_BM_BLEND 1
#define GX_BM_SUBTRACT 3
#define GX_BL_ONE 1
#define GX_BL_SRCALPHA 4
#define GX_BL_INVSRCALPHA 5
#define GX_BL_DSTALPHA 6
#define GX_BL_INVDSTALPHA 7
#define GX_LO_CLEAR 0

#define GX_PF_RGB8_Z24 0
#define GX_PF_RGBA6_Z24 1
#define GX_ZC_LINEAR 0

#define GX_CLAMP 0
#define GX_LINEAR 1
#define GX_LIN_MIP_LIN 5
#define GX_ANISO_1 0

#define GX_TF_I4 0x0
#define GX_TF_I8 0x1
#define GX_TF_IA4 0x2
#define GX_TF_IA8 0x3
#define GX_TF_RGB5A3 0x5
#define GX_TF_RGBA8 0x6

typedef struct _gx_color {
	u8 r, g, b, a;
} GXColor;

typedef struct _gx_texobj {
	u32 val[8];
} GXTexObj;

typedef struct _gx_litobj {
	u32 val[16];
} GXLightObj;

void GX_Begin(u8 primitve, u8 vtxfmt, u16 vtxcnt);
void GX_End(void);
void GX_Position3f32(f32 x, f32 y, f32 z);
void GX_Position1x8(u8 index);
void GX_Position1x16(u16 index);
void GX_Normal1x8(u8 index);
void GX_Normal1x16(u16 index);
void GX_TexCoord2f32(f32 s, f32 t);
void GX_TexCoord1x8(u8 index);
void GX_TexCoord1x16(u16 index);

void GX_BeginDispList(void *list, u32 size);
u32 GX_EndDispList(void);
void GX_CallDispList(void *list, u32 nbytes);
void GX_DrawDone(void);
void GX_PixModeSync(void);
void GX_InvVtxCache(void);
void GX_InvalidateTexAll(void);
typedef void (*GXDrawSyncCallback)(u16 token);
void GX_SetDrawSync(u16 token);
GXDrawSyncCallback GX_SetDrawSyncCallback(GXDrawSyncCallback cb);

void GX_ClearVtxDesc(void);
void GX_SetVtxDesc(u8 attr, u8 type);
void GX_SetVtxAttrFmt(u8 vtxfmt, u32 vtxattr, u32 comptype, u32 compsize, u32 frac);
void GX_SetArray(u32 attr, void *ptr, u8 stride);

void GX_InitTexObj(GXTexObj *obj, void *img_ptr, u16 wd, u16 ht, u8 fmt, u8 wrap_s, u8 wrap_t, u8 mipmap);
void GX_InitTexObjFilterMode(GXTexObj *obj, u8 minfilt, u8 magfilt);
void GX_InitTexObjLOD(GXTexObj *obj, u8 minfilt, u8 magfilt, f32 minlod, f32 maxlod, f32 lodbias, u8 biasclamp,
					  u8 edgelod, u8 maxaniso);
void GX_LoadTexObj(GXTexObj *obj, u8 mapid);

void GX_InitLightAttn(GXLightObj *lit_obj, f32 a0, f32 a1, f32 a2, f32 k0, f32 k1, f32 k2);
void GX_InitLightColor(GXLightObj *lit_obj, GXColor col);
void GX_InitLightPos(GXLightObj *lit_obj, f32 x, f32 y, f32 z);
void GX_LoadLightObj(const GXLightObj *lit_obj, u8 lit_id);

void GX_LoadPosMtxImm(Mtx mt, u32 pnidx);
void GX_LoadNrmMtxImm(Mtx mt, u32 pnidx);
void GX_LoadProjectionMtx(Mtx44 mt, u8 type);
void GX_SetCurrentMtx(u32 mtx);
void GX_SetViewport(f32 xOrig, f32 yOrig, f32 wd, f32 ht, f32 nearZ, f32 farZ);
void GX_SetScissor(u32 xOrigin, u32 yOrigin, u32 wd, u32 ht);

void GX_SetNumChans(u8 num);
void GX_SetChanCtrl(s32 channel, u8 enable, u8 ambsrc, u8 matsrc, u8 litmask, u8 diff_fn, u8 attn_fn);
void GX_SetChanAmbColor(s32 channel, GXColor color);
void GX_SetChanMatColor(s32 channel, GXColor color);

void GX_SetNumTexGens(u32 nr);
void GX_SetTexCoordGen(u16 texcoord, u32 tgen_typ, u32 tgen_src, u32 mtxsrc);

void GX_SetNumTevStages(u8 num);
void GX_SetTevOrder(u8 tevstage, u8 texcoord, u32 texmap, u8 color);
void GX_SetTevOp(u8 tevstage, u8 mode);
void GX_SetTevColorIn(u8 tevstage, u8 a, u8 b, u8 c, u8 d);
void GX_SetTevAlphaIn(u8 tevstage, u8 a, u8 b, u8 c, u8 d);
void GX_SetTevColorOp(u8 tevstage, u8 tevop, u8 tevbias, u8 tevscale, u8 clamp, u8 tevregid);
void GX_SetTevAlphaOp(u8 tevstage, u8 tevop, u8 tevbias, u8 tevscale, u8 clamp, u8 tevregid);
void GX_SetTevColor(u8 tev_regid, GXColor color);
void GX_SetTevKColor(u8 sel, GXColor col);
void GX_SetTevKColorSel(u8 tevstage, u8 sel);
void GX_SetTevKAlphaSel(u8 tevstage, u8 sel);
void GX_SetTevSwapMode(u8 tevstage, u8 ras_sel, u8 tex_sel);
void GX_SetTevSwapModeTable(u8 swapid, u8 r, u8 g, u8 b, u8 a);

void GX_SetCullMode(u8 mode);
void GX_SetZMode(u8 enable, u8 func, u8 update_enable);
void GX_SetZCompLoc(u8 before_tex);
void GX_SetAlphaCompare(u8 comp0, u8 ref0, u8 aop, u8 comp1, u8 ref1);
void GX_SetBlendMode(u8 type, u8 src_fact, u8 dst_fact, u8 op);
void GX_SetColorUpdate(u8 enable);
void GX_SetAlphaUpdate(u8 enable);
void GX_SetDither(u8 dither);
void GX_SetDstAlpha(u8 enable, u8 a);
void GX_SetPixelFmt(u8 pix_fmt, u8 z_fmt);

void GX_SetCopyClear(GXColor color, u32 zvalue);
void GX_SetCopyFilter(u8 aa, u8 sample_pattern[12][2], u8 vf, u8 vfilter[7]);
void GX_SetTexCopySrc(u16 left, u16 top, u16 wd, u16 ht);
void GX_SetTexCopyDst(u16 wd, u16 ht, u32 fmt, u8 mipmap);
void GX_CopyTex(void *dest, u8 clear);

#endif
