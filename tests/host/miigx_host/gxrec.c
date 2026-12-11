/* A GX that records what it sends (tests/host/miigx_host), for sdk/mii's
 * drawing on the PC. It models what libogc does with the state the drawing
 * leans on:
 *
 * - each setter keeps libogc's copy (the shadow) and sends the register
 *   from it: to the GPU (hw) or, between GX_BeginDispList and
 *   GX_EndDispList, into the list's bytes;
 * - GX_SetTevOrder keeps stages 2n and 2n+1 in one register (RAS1_TREF n)
 *   and sends both from its copy, as libogc's does; so do
 *   GX_SetTevKColorSel, GX_SetTevKAlphaSel and GX_SetTevSwapModeTable
 *   (TEV_KSEL n), and the
 *   TEV combiners are packed as libogc packs them;
 * - GX_EndDispList puts libogc's copy back as it was at GX_BeginDispList
 *   (saveDLctx), so state set in a list is in the list, not in the copy;
 * - GX_CallDispList of a recorded list sends its registers to hw; a list
 *   of primitives made by the CPU (no GXRL mark) sends none;
 * - gxr_draw_hook sees hw at each primitive, those in a list too.
 *
 * So after a draw, a register whose hw value differs from the shadow is
 * one the app's next GX call would not expect: libogc thinks it set; and
 * the hook sees the state each primitive is drawn with. The rest
 * (vertices, textures, matrices' contents, copies) do nothing. Matrix
 * calls are libogc's C versions. */

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <ogc/cache.h>
#include <ogc/gx.h>

#include "gxrec.h"

static const char *const names[GXR_COUNT - GXR_CULL] = {
	"CULL", "ZMODE", "ZCOMPLOC", "ACMP", "BLEND", "CUPDATE", "AUPDATE", "DSTALPHA",
	"CURMTX", "VCD", "NUMTEV", "NUMTEXGEN", "NUMCHANS",
	"CHAN0", "CHAN1", "CHAN2", "CHAN3", "MAT0", "MAT1", "AMB0", "AMB1", "DITHER", "PIXFMT",
};

u32 gxr_shadow[GXR_COUNT], gxr_hw[GXR_COUNT];
int gxr_lists_recorded, gxr_lists_called, gxr_prims_called;
static u32 saved[GXR_COUNT];
static u32 order[16];   /* each stage's TEV order as libogc packs it, its copy */
static u32 saved_order[16];
static u8 *dl;          /* the list being recorded */
static u32 dl_len, dl_cap;
static int dl_over;

const char *gxr_name(int reg) {
	static char buf[8];

	if (reg < 0 || reg >= GXR_COUNT)
		return "?";
	if (reg >= GXR_CULL)
		return names[reg - GXR_CULL];
	if (reg >= GXR_KSEL0)
		snprintf(buf, sizeof(buf), "KSEL%d", reg - GXR_KSEL0);
	else if (reg >= GXR_TEVA0)
		snprintf(buf, sizeof(buf), "TEVA%d", reg - GXR_TEVA0);
	else if (reg >= GXR_TEVC0)
		snprintf(buf, sizeof(buf), "TEVC%d", reg - GXR_TEVC0);
	else
		snprintf(buf, sizeof(buf), "TREF%d", reg);
	return buf;
}

void gxr_reset(void) {
	memset(gxr_shadow, 0, sizeof(gxr_shadow));
	memset(gxr_hw, 0, sizeof(gxr_hw));
	memset(order, 0, sizeof(order));
	dl = NULL;
	gxr_lists_recorded = gxr_lists_called = gxr_prims_called = 0;
}

void (*gxr_send_hook)(int reg, u32 v);

static void send(int reg, u32 v) {
	if (gxr_send_hook)
		gxr_send_hook(reg, v);
	if (!dl) {
		gxr_hw[reg] = v;
		return;
	}
	if (dl_len + 5 > dl_cap - 4) {   /* libogc's list ends 4 bytes short */
		dl_over = 1;
		return;
	}
	dl[dl_len] = (u8) reg;
	memcpy(dl + dl_len + 1, &v, 4);
	dl_len += 5;
}

static void set(int reg, u32 v) {
	gxr_shadow[reg] = v;
	send(reg, v);
}

#define DRAW 0xFF   /* in a recorded list: a primitive here */

void (*gxr_draw_hook)(void);

static void drawn(void) {
	if (gxr_draw_hook)
		gxr_draw_hook();
}

/* ---- Display lists ------------------------------------------------------------ */

void GX_BeginDispList(void *list, u32 size) {
	memcpy(saved, gxr_shadow, sizeof(saved));
	memcpy(saved_order, order, sizeof(order));
	dl = list;
	dl_cap = size;
	dl_over = 0;
	memcpy(dl, "GXRL", 4);
	dl_len = 4;
}

u32 GX_EndDispList(void) {
	u32 n = dl_len;

	memcpy(gxr_shadow, saved, sizeof(saved));
	memcpy(order, saved_order, sizeof(order));
	dl = NULL;
	++gxr_lists_recorded;
	return dl_over ? 0 : n;
}

void GX_CallDispList(void *list, u32 nbytes) {
	const u8 *p = list;
	u32 at;

	if (nbytes < 4 || memcmp(p, "GXRL", 4)) {
		++gxr_prims_called;   /* the CPU's primitives: no state */
		drawn();
		return;
	}
	++gxr_lists_called;
	for (at = 4; at + 5 <= nbytes; at += 5) {
		u32 v;

		memcpy(&v, p + at + 1, 4);
		if (p[at] < GXR_COUNT)
			gxr_hw[p[at]] = v;
		else if (p[at] == DRAW)
			drawn();
	}
}

/* ---- TEV ------------------------------------------------------------------------ */

void GX_SetTevOrder(u8 stage, u8 texcoord, u32 texmap, u8 color) {
	static const u8 colid[] = { 0, 1, 0, 1, 0, 1, 7, 5, 6 };   /* libogc's _gxtevcolid */
	u32 texm = texmap & ~0x100u, texc = texcoord, c = color < 9 ? colid[color] : 7;
	u32 enable = !(texmap == GX_TEXMAP_NULL || (texmap & 0x100));
	int pair = (stage & 15) >> 1;

	if (texm >= 8)
		texm = 0;
	if (texc >= 8)
		texc = 0;
	order[stage & 15] = texm | texc << 3 | enable << 6 | c << 7;
	set(GXR_TREF0 + pair, order[2 * pair] | order[2 * pair + 1] << 12);
}

/* The combiners' bits as libogc packs them (gx.c). */
void GX_SetTevColorIn(u8 stage, u8 a, u8 b, u8 c, u8 d) {
	int r = GXR_TEVC0 + (stage & 15);

	set(r, (gxr_shadow[r] & ~0xFFFFu) | (u32) (a & 15) << 12 | (u32) (b & 15) << 8 | (u32) (c & 15) << 4 | (d & 15u));
}

void GX_SetTevAlphaIn(u8 stage, u8 a, u8 b, u8 c, u8 d) {
	int r = GXR_TEVA0 + (stage & 15);

	set(r, (gxr_shadow[r] & ~0xFFF0u) | (u32) (a & 7) << 13 | (u32) (b & 7) << 10 | (u32) (c & 7) << 7 |
			   (u32) (d & 7) << 4);
}

static u32 tev_op(u32 v, u8 op, u8 bias, u8 scale, u8 clamp, u8 reg) {
	v = (v & ~0x40000u) | (u32) (op & 1) << 18;
	if (op <= GX_TEV_SUB)
		v = (v & ~0x330000u) | (u32) (scale & 3) << 20 | (u32) (bias & 3) << 16;
	else
		v = (v & ~0x330000u) | (((u32) op << 19) & 0x300000u) | 0x30000u;
	return (v & ~0xC80000u) | (u32) (clamp & 1) << 19 | (u32) (reg & 3) << 22;
}

void GX_SetTevColorOp(u8 stage, u8 op, u8 bias, u8 scale, u8 clamp, u8 reg) {
	int r = GXR_TEVC0 + (stage & 15);

	set(r, tev_op(gxr_shadow[r], op, bias, scale, clamp, reg));
}

void GX_SetTevAlphaOp(u8 stage, u8 op, u8 bias, u8 scale, u8 clamp, u8 reg) {
	int r = GXR_TEVA0 + (stage & 15);

	set(r, tev_op(gxr_shadow[r], op, bias, scale, clamp, reg));
}

/* libogc's: In for the mode, then Op. */
void GX_SetTevOp(u8 stage, u8 mode) {
	u8 c = stage ? GX_CC_CPREV : GX_CC_RASC, a = stage ? GX_CA_APREV : GX_CA_RASA;

	switch (mode) {
	case GX_MODULATE:
		GX_SetTevColorIn(stage, GX_CC_ZERO, GX_CC_TEXC, c, GX_CC_ZERO);
		GX_SetTevAlphaIn(stage, GX_CA_ZERO, GX_CA_TEXA, a, GX_CA_ZERO);
		break;
	case GX_DECAL:
		GX_SetTevColorIn(stage, c, GX_CC_TEXC, GX_CC_TEXA, GX_CC_ZERO);
		GX_SetTevAlphaIn(stage, GX_CA_ZERO, GX_CA_ZERO, GX_CA_ZERO, a);
		break;
	case GX_BLEND:
		GX_SetTevColorIn(stage, c, GX_CC_ONE, GX_CC_TEXC, GX_CC_ZERO);
		GX_SetTevAlphaIn(stage, GX_CA_ZERO, GX_CA_TEXA, a, GX_CA_RASA);
		break;
	case GX_REPLACE:
		GX_SetTevColorIn(stage, GX_CC_ZERO, GX_CC_ZERO, GX_CC_ZERO, GX_CC_TEXC);
		GX_SetTevAlphaIn(stage, GX_CA_ZERO, GX_CA_ZERO, GX_CA_ZERO, GX_CA_TEXA);
		break;
	case GX_PASSCLR:
		GX_SetTevColorIn(stage, GX_CC_ZERO, GX_CC_ZERO, GX_CC_ZERO, c);
		GX_SetTevAlphaIn(stage, GX_CA_ZERO, GX_CA_ZERO, GX_CA_ZERO, a);
		break;
	}
	GX_SetTevColorOp(stage, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);
	GX_SetTevAlphaOp(stage, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);
}

/* KSEL n: stage 2n's konstant colour select in bits 4-8, 2n+1's in 14-18,
 * and half of swap table n / 2 in bits 0-3; sent whole from libogc's copy,
 * as TREF. */
void GX_SetTevKColorSel(u8 stage, u8 sel) {
	int r = GXR_KSEL0 + ((stage & 15) >> 1);

	if (stage & 1)
		set(r, (gxr_shadow[r] & ~0x7C000u) | (u32) (sel & 31) << 14);
	else
		set(r, (gxr_shadow[r] & ~0x1F0u) | (u32) (sel & 31) << 4);
}

/* Its konstant alpha selects: stage 2n's in bits 9-13, 2n+1's in 19-23. */
void GX_SetTevKAlphaSel(u8 stage, u8 sel) {
	int r = GXR_KSEL0 + ((stage & 15) >> 1);

	if (stage & 1)
		set(r, (gxr_shadow[r] & ~0xF80000u) | (u32) (sel & 31) << 19);
	else
		set(r, (gxr_shadow[r] & ~0x3E00u) | (u32) (sel & 31) << 9);
}

/* The swap tables a stage uses: in its TEVA's bits 0-3. */
void GX_SetTevSwapMode(u8 stage, u8 ras, u8 tex) {
	int r = GXR_TEVA0 + (stage & 15);

	set(r, (gxr_shadow[r] & ~0xFu) | (ras & 3u) | (u32) (tex & 3) << 2);
}

void GX_SetTevSwapModeTable(u8 id, u8 r, u8 g, u8 b, u8 a) {
	int ra = GXR_KSEL0 + ((id & 3) << 1);

	set(ra, (gxr_shadow[ra] & ~0xFu) | (r & 3u) | (u32) (g & 3) << 2);
	set(ra + 1, (gxr_shadow[ra + 1] & ~0xFu) | (b & 3u) | (u32) (a & 3) << 2);
}

void GX_SetNumTevStages(u8 num) {
	set(GXR_NUMTEV, num);
}

/* Colours and konstants are loaded into registers the shadow does not
 * keep (libogc sends them as set). */
void GX_SetTevColor(u8 id, GXColor c) {
	(void) id, (void) c;
}

void GX_SetTevKColor(u8 id, GXColor c) {
	(void) id, (void) c;
}

/* ---- Pixels, Z, culling --------------------------------------------------------- */

void GX_SetCullMode(u8 mode) {
	set(GXR_CULL, mode);
}

void GX_SetZMode(u8 enable, u8 func, u8 update) {
	set(GXR_ZMODE, (u32) enable | (u32) func << 1 | (u32) update << 4);
}

void GX_SetZCompLoc(u8 before_tex) {
	set(GXR_ZCOMPLOC, before_tex);
}

void GX_SetAlphaCompare(u8 c0, u8 r0, u8 op, u8 c1, u8 r1) {
	set(GXR_ACMP, (u32) c0 | (u32) r0 << 3 | (u32) op << 11 | (u32) c1 << 13 | (u32) r1 << 16);
}

void GX_SetBlendMode(u8 type, u8 src, u8 dst, u8 op) {
	set(GXR_BLEND, (u32) type | (u32) src << 2 | (u32) dst << 5 | (u32) op << 8);
}

void GX_SetColorUpdate(u8 enable) {
	set(GXR_CUPDATE, enable);
}

void GX_SetAlphaUpdate(u8 enable) {
	set(GXR_AUPDATE, enable);
}

void GX_SetDither(u8 dither) {
	set(GXR_DITHER, dither);
}

void GX_SetDstAlpha(u8 enable, u8 a) {
	set(GXR_DSTALPHA, (u32) enable << 8 | a);
}

void GX_SetPixelFmt(u8 pix, u8 z) {
	set(GXR_PIXFMT, (u32) pix | (u32) z << 3);
}

/* ---- Vertices, matrices, lighting, texture coordinates --------------------------- */

void GX_SetCurrentMtx(u32 mtx) {
	set(GXR_CURMTX, mtx);
}

void GX_ClearVtxDesc(void) {
	set(GXR_VCD, 0);
}

void GX_SetVtxDesc(u8 attr, u8 type) {
	if (attr < 16)
		set(GXR_VCD, (gxr_shadow[GXR_VCD] & ~(3u << (2 * attr))) | (u32) (type & 3) << (2 * attr));
}

void GX_SetNumTexGens(u32 nr) {
	set(GXR_NUMTEXGEN, nr);
}

void GX_SetNumChans(u8 num) {
	set(GXR_NUMCHANS, num);
}

void GX_SetChanCtrl(s32 ch, u8 enable, u8 amb, u8 mat, u8 lit, u8 diff, u8 attn) {
	set(GXR_CHAN0 + (ch & 3), (u32) enable | (u32) amb << 1 | (u32) mat << 2 | (u32) lit << 3 | (u32) diff << 12 |
								  (u32) attn << 14);
}

static u32 rgba(GXColor c) {
	return (u32) c.r << 24 | (u32) c.g << 16 | (u32) c.b << 8 | c.a;
}

void GX_SetChanMatColor(s32 ch, GXColor c) {
	set(GXR_MAT0 + (ch & 1), rgba(c));
}

void GX_SetChanAmbColor(s32 ch, GXColor c) {
	set(GXR_AMB0 + (ch & 1), rgba(c));
}

void GX_SetVtxAttrFmt(u8 fmt, u32 attr, u32 type, u32 size, u32 frac) {
	(void) fmt, (void) attr, (void) type, (void) size, (void) frac;
}

void GX_SetArray(u32 attr, void *ptr, u8 stride) {
	(void) attr, (void) ptr, (void) stride;
}

void GX_SetTexCoordGen(u16 tc, u32 type, u32 src, u32 mtx) {
	(void) tc, (void) type, (void) src, (void) mtx;
}

void GX_LoadPosMtxImm(Mtx mt, u32 id) {
	(void) mt, (void) id;
}

void GX_LoadNrmMtxImm(Mtx mt, u32 id) {
	(void) mt, (void) id;
}

void GX_LoadProjectionMtx(Mtx44 mt, u8 type) {
	(void) mt, (void) type;
}

void GX_SetViewport(f32 x, f32 y, f32 w, f32 h, f32 n, f32 f) {
	(void) x, (void) y, (void) w, (void) h, (void) n, (void) f;
}

void GX_SetScissor(u32 x, u32 y, u32 w, u32 h) {
	(void) x, (void) y, (void) w, (void) h;
}

void GX_InitLightAttn(GXLightObj *l, f32 a0, f32 a1, f32 a2, f32 k0, f32 k1, f32 k2) {
	(void) l, (void) a0, (void) a1, (void) a2, (void) k0, (void) k1, (void) k2;
}

void GX_InitLightColor(GXLightObj *l, GXColor c) {
	(void) l, (void) c;
}

void GX_InitLightPos(GXLightObj *l, f32 x, f32 y, f32 z) {
	(void) l, (void) x, (void) y, (void) z;
}

void GX_LoadLightObj(const GXLightObj *l, u8 id) {
	(void) l, (void) id;
}

/* ---- Primitives: where the GPU draws (gxr_draw_hook) ------------------------------- */

void GX_Begin(u8 prim, u8 fmt, u16 n) {
	(void) prim, (void) fmt, (void) n;
	if (dl)
		send(DRAW, 0);
	else
		drawn();
}

void GX_End(void) {}

void GX_Position3f32(f32 x, f32 y, f32 z) {
	(void) x, (void) y, (void) z;
}

void GX_Position1x8(u8 i) {
	(void) i;
}

void GX_Position1x16(u16 i) {
	(void) i;
}

void GX_Normal1x8(u8 i) {
	(void) i;
}

void GX_Normal1x16(u16 i) {
	(void) i;
}

void GX_TexCoord2f32(f32 s, f32 t) {
	(void) s, (void) t;
}

void GX_TexCoord1x8(u8 i) {
	(void) i;
}

void GX_TexCoord1x16(u16 i) {
	(void) i;
}

void GX_DrawDone(void) {}
void GX_PixModeSync(void) {}
void GX_InvVtxCache(void) {}
void GX_InvalidateTexAll(void) {}

/* Draw-sync tokens: the GPU "reaches" each at once (mii_gpu_*). */
static GXDrawSyncCallback sync_cb;

void GX_SetDrawSync(u16 token) {
	if (sync_cb)
		sync_cb(token);
}

GXDrawSyncCallback GX_SetDrawSyncCallback(GXDrawSyncCallback cb) {
	GXDrawSyncCallback old = sync_cb;

	sync_cb = cb;
	return old;
}

/* ---- Textures and copies ------------------------------------------------------------ */

void GX_InitTexObj(GXTexObj *obj, void *img, u16 w, u16 h, u8 fmt, u8 ws, u8 wt, u8 mip) {
	memset(obj, 0, sizeof(*obj));
	memcpy(&obj->val[0], &img, sizeof(img) < 8 ? sizeof(img) : 8);
	obj->val[2] = (u32) w << 16 | h;
	obj->val[3] = (u32) fmt | (u32) ws << 8 | (u32) wt << 16 | (u32) mip << 24;
}

void GX_InitTexObjFilterMode(GXTexObj *obj, u8 minf, u8 magf) {
	(void) obj, (void) minf, (void) magf;
}

void GX_InitTexObjLOD(GXTexObj *obj, u8 minf, u8 magf, f32 minlod, f32 maxlod, f32 bias, u8 clamp, u8 edge,
					  u8 aniso) {
	(void) obj, (void) minf, (void) magf, (void) minlod, (void) maxlod, (void) bias, (void) clamp, (void) edge,
		(void) aniso;
}

void GX_LoadTexObj(GXTexObj *obj, u8 map) {
	(void) obj, (void) map;
}

void GX_SetCopyClear(GXColor c, u32 z) {
	(void) c, (void) z;
}

void GX_SetCopyFilter(u8 aa, u8 pattern[12][2], u8 vf, u8 vfilter[7]) {
	(void) aa, (void) pattern, (void) vf, (void) vfilter;
}

void GX_SetTexCopySrc(u16 l, u16 t, u16 w, u16 h) {
	(void) l, (void) t, (void) w, (void) h;
}

void GX_SetTexCopyDst(u16 w, u16 h, u32 fmt, u8 mip) {
	(void) w, (void) h, (void) fmt, (void) mip;
}

void GX_CopyTex(void *dest, u8 clear) {
	(void) dest, (void) clear;
}

/* ---- The cache --------------------------------------------------------------------- */

void DCFlushRange(void *p, u32 n) {
	(void) p, (void) n;
}

void DCInvalidateRange(void *p, u32 n) {
	(void) p, (void) n;
}

void DCZeroRange(void *p, u32 n) {
	memset(p, 0, n);
}

#ifdef _WIN32
void *memalign(size_t align, size_t size) {
	(void) align;
	return calloc(1, size);   /* zeroed: GX_CopyTex writes nothing into a face */
}
#endif

/* ---- Matrices: libogc's C versions --------------------------------------------------- */

void c_guMtxIdentity(Mtx mt) {
	int i, j;

	for (i = 0; i < 3; ++i)
		for (j = 0; j < 4; ++j)
			mt[i][j] = i == j ? 1.0f : 0.0f;
}

void c_guMtxCopy(const Mtx src, Mtx dst) {
	if (src != dst)
		memcpy(dst, src, sizeof(Mtx));
}

void c_guMtxConcat(const Mtx a, const Mtx b, Mtx ab) {
	Mtx t;
	int i, j;

	for (i = 0; i < 3; ++i)
		for (j = 0; j < 4; ++j)
			t[i][j] = a[i][0] * b[0][j] + a[i][1] * b[1][j] + a[i][2] * b[2][j] + (j == 3 ? a[i][3] : 0);
	memcpy(ab, t, sizeof(Mtx));
}

void c_guMtxScale(Mtx mt, f32 x, f32 y, f32 z) {
	c_guMtxIdentity(mt);
	mt[0][0] = x;
	mt[1][1] = y;
	mt[2][2] = z;
}

void c_guMtxApplyScale(const Mtx src, Mtx dst, f32 x, f32 y, f32 z) {
	int j;

	for (j = 0; j < 4; ++j) {
		dst[0][j] = src[0][j] * x;
		dst[1][j] = src[1][j] * y;
		dst[2][j] = src[2][j] * z;
	}
}

void c_guMtxTrans(Mtx mt, f32 x, f32 y, f32 z) {
	c_guMtxIdentity(mt);
	mt[0][3] = x;
	mt[1][3] = y;
	mt[2][3] = z;
}

void c_guMtxTransApply(const Mtx src, Mtx dst, f32 x, f32 y, f32 z) {
	c_guMtxCopy(src, dst);
	dst[0][3] += x;
	dst[1][3] += y;
	dst[2][3] += z;
}

u32 c_guMtxInverse(const Mtx s, Mtx inv) {
	f32 det = s[0][0] * (s[1][1] * s[2][2] - s[1][2] * s[2][1]) - s[0][1] * (s[1][0] * s[2][2] - s[1][2] * s[2][0]) +
			  s[0][2] * (s[1][0] * s[2][1] - s[1][1] * s[2][0]);
	Mtx t;
	int i;

	if (det == 0)
		return 0;
	det = 1 / det;
	t[0][0] = (s[1][1] * s[2][2] - s[1][2] * s[2][1]) * det;
	t[0][1] = -(s[0][1] * s[2][2] - s[0][2] * s[2][1]) * det;
	t[0][2] = (s[0][1] * s[1][2] - s[0][2] * s[1][1]) * det;
	t[1][0] = -(s[1][0] * s[2][2] - s[1][2] * s[2][0]) * det;
	t[1][1] = (s[0][0] * s[2][2] - s[0][2] * s[2][0]) * det;
	t[1][2] = -(s[0][0] * s[1][2] - s[0][2] * s[1][0]) * det;
	t[2][0] = (s[1][0] * s[2][1] - s[1][1] * s[2][0]) * det;
	t[2][1] = -(s[0][0] * s[2][1] - s[0][1] * s[2][0]) * det;
	t[2][2] = (s[0][0] * s[1][1] - s[0][1] * s[1][0]) * det;
	for (i = 0; i < 3; ++i)
		t[i][3] = -(t[i][0] * s[0][3] + t[i][1] * s[1][3] + t[i][2] * s[2][3]);
	memcpy(inv, t, sizeof(Mtx));
	return 1;
}

void c_guMtxTranspose(const Mtx src, Mtx x) {
	Mtx t;
	int i, j;

	for (i = 0; i < 3; ++i) {
		for (j = 0; j < 3; ++j)
			t[i][j] = src[j][i];
		t[i][3] = 0;
	}
	memcpy(x, t, sizeof(Mtx));
}

void c_guMtxRotRad(Mtx mt, const char axis, f32 rad) {
	f32 s = sinf(rad), c = cosf(rad);

	c_guMtxIdentity(mt);
	if (axis == 'x' || axis == 'X') {
		mt[1][1] = c, mt[1][2] = -s, mt[2][1] = s, mt[2][2] = c;
	} else if (axis == 'y' || axis == 'Y') {
		mt[0][0] = c, mt[0][2] = s, mt[2][0] = -s, mt[2][2] = c;
	} else if (axis == 'z' || axis == 'Z') {
		mt[0][0] = c, mt[0][1] = -s, mt[1][0] = s, mt[1][1] = c;
	}
}

void guVecMultiply(const Mtx m, const guVector *s, guVector *d) {
	guVector t;

	t.x = m[0][0] * s->x + m[0][1] * s->y + m[0][2] * s->z + m[0][3];
	t.y = m[1][0] * s->x + m[1][1] * s->y + m[1][2] * s->z + m[1][3];
	t.z = m[2][0] * s->x + m[2][1] * s->y + m[2][2] * s->z + m[2][3];
	*d = t;
}

void guPerspective(Mtx44 mt, f32 fovy, f32 aspect, f32 n, f32 f) {
	f32 cot = 1.0f / tanf(fovy * 0.5f * 0.01745329252f), tmp = 1.0f / (f - n);

	memset(mt, 0, sizeof(Mtx44));
	mt[0][0] = cot / aspect;
	mt[1][1] = cot;
	mt[2][2] = -n * tmp;
	mt[2][3] = -(f * n) * tmp;
	mt[3][2] = -1;
}

void guOrtho(Mtx44 mt, f32 t, f32 b, f32 l, f32 r, f32 n, f32 f) {
	memset(mt, 0, sizeof(Mtx44));
	mt[0][0] = 2 / (r - l);
	mt[0][3] = -(r + l) / (r - l);
	mt[1][1] = 2 / (t - b);
	mt[1][3] = -(t + b) / (t - b);
	mt[2][2] = -1 / (f - n);
	mt[2][3] = -f / (f - n);
	mt[3][3] = 1;
}

void guLookAt(Mtx mt, const guVector *eye, const guVector *up, const guVector *target) {
	guVector look = { eye->x - target->x, eye->y - target->y, eye->z - target->z }, right, vup;
	f32 m;

	m = 1 / sqrtf(look.x * look.x + look.y * look.y + look.z * look.z);
	look.x *= m, look.y *= m, look.z *= m;
	right.x = up->y * look.z - up->z * look.y;
	right.y = up->z * look.x - up->x * look.z;
	right.z = up->x * look.y - up->y * look.x;
	m = 1 / sqrtf(right.x * right.x + right.y * right.y + right.z * right.z);
	right.x *= m, right.y *= m, right.z *= m;
	vup.x = look.y * right.z - look.z * right.y;
	vup.y = look.z * right.x - look.x * right.z;
	vup.z = look.x * right.y - look.y * right.x;
	mt[0][0] = right.x, mt[0][1] = right.y, mt[0][2] = right.z;
	mt[0][3] = -(eye->x * right.x + eye->y * right.y + eye->z * right.z);
	mt[1][0] = vup.x, mt[1][1] = vup.y, mt[1][2] = vup.z;
	mt[1][3] = -(eye->x * vup.x + eye->y * vup.y + eye->z * vup.z);
	mt[2][0] = look.x, mt[2][1] = look.y, mt[2][2] = look.z;
	mt[2][3] = -(eye->x * look.x + eye->y * look.y + eye->z * look.z);
}
