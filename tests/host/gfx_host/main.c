/* HBC's gfx.c on the PC, against the recording GX (tests/host/miigx_host,
 * gxrec.c): what each sprite is drawn with (tests/host/test_gfx.py).
 *
 * The frame of a badged app tile, in the order widgets.c queues it: the
 * button (RGBA8), the Updated light (I8), the pill (RGBA8), its text (A8),
 * a gradient; then a GFXE_DRAW entity that leaves GX as sdk/mii's effects
 * do (Z test before texturing, no alpha test), and a sprite after it. One
 * line a primitive:
 *
 *   draw LABEL zmode=ENABLE,FUNC,UPDATE zcomploc=BEFORE_TEX acmp=C0,REF0,OP,C1,REF1
 *
 * LABEL "own" is the GFXE_DRAW entity's own primitive. */

#include <stdio.h>
#include <string.h>

#include <gccore.h>
#include <ogc/conf.h>

#include "gfx.h"
#include "gxrec.h"

/* ---- What gfx.c's video set-up calls: nothing to record ---------------- */

static GXRModeObj mode = { 0, 640, 480, 480, 0, 0, 640, 480, 0, 0, 0, { { 6, 6 } }, { 0, 0, 21, 22, 21, 0, 0 } };
GXRModeObj TVPal576IntDfScale, TVPal576ProgScale;
static u8 fb[64] ATTRIBUTE_ALIGN(32);

void VIDEO_Init(void) {}
GXRModeObj *VIDEO_GetPreferredMode(GXRModeObj *m) { (void) m; return &mode; }
void VIDEO_Configure(GXRModeObj *m) { (void) m; }
void VIDEO_Flush(void) {}
void VIDEO_WaitVSync(void) {}
void VIDEO_SetBlack(bool black) { (void) black; }
void VIDEO_SetNextFramebuffer(void *f) { (void) f; }
void VIDEO_ClearFrameBuffer(GXRModeObj *m, void *f, u32 c) { (void) m; (void) f; (void) c; }
u32 VIDEO_GetFrameBufferSize(GXRModeObj *m) { (void) m; return sizeof(fb); }
void *SYS_AllocateFramebuffer(GXRModeObj *m) { (void) m; return fb; }
/* The defaults libogc's GX_Init (__GX_InitGX) sets of what the recorder keeps. */
void *GX_Init(void *base, u32 size) {
	(void) size;
	GX_SetAlphaCompare(GX_ALWAYS, 0, GX_AOP_AND, GX_ALWAYS, 0);
	GX_SetBlendMode(0, GX_BL_SRCALPHA, GX_BL_INVSRCALPHA, GX_LO_CLEAR);
	GX_SetColorUpdate(GX_TRUE);
	GX_SetAlphaUpdate(GX_TRUE);
	GX_SetZMode(GX_TRUE, GX_LEQUAL, GX_TRUE);
	GX_SetZCompLoc(GX_TRUE);
	GX_SetDstAlpha(GX_FALSE, 0);
	return base;
}
void GX_AbortFrame(void) {}
void GX_Flush(void) {}
void GX_SetDispCopyYScale(f32 s) { (void) s; }
void GX_SetDispCopySrc(u16 l, u16 t, u16 w, u16 h) { (void) l; (void) t; (void) w; (void) h; }
void GX_SetDispCopyDst(u16 w, u16 h) { (void) w; (void) h; }
void GX_SetDispCopyGamma(u8 g) { (void) g; }
void GX_SetFieldMode(u8 f, u8 h) { (void) f; (void) h; }
void GX_CopyDisp(void *d, u8 c) { (void) d; (void) c; }
void GX_PeekARGB(u16 x, u16 y, GXColor *c) { (void) x; (void) y; memset(c, 0, sizeof(*c)); }
void GX_Color1u32(u32 c) { (void) c; }
int CONF_GetAspectRatio(void) { return CONF_ASPECT_4_3; }
bool is_vwii(void) { return false; }
#ifdef _WIN32
int usleep(unsigned us) { (void) us; return 0; }
#endif

void _panic(u32 file, u32 line) {
	printf("panic %08x:%u\n", file, line);
	exit(1);
}

/* ---- The frame ---------------------------------------------------------- */

static const char *label;

static void drawn(void) {
	u32 z = gxr_hw[GXR_ZMODE], a = gxr_hw[GXR_ACMP];

	printf("draw %s zmode=%u,%u,%u zcomploc=%u acmp=%u,%u,%u,%u,%u\n", label, z & 1, z >> 1 & 7, z >> 4 & 1,
	       gxr_hw[GXR_ZCOMPLOC], a & 7, a >> 3 & 255, a >> 11 & 3, a >> 13 & 7, a >> 16 & 255);
}

/* A GFXE_DRAW entity that leaves GX as miifx.c's effects do. */
static void own_draw(void *ctx, const gfx_rect *r) {
	const char *was = label;

	(void) ctx;
	(void) r;
	GX_SetZMode(GX_TRUE, GX_LEQUAL, GX_TRUE);
	GX_SetZCompLoc(GX_TRUE);
	GX_SetAlphaCompare(GX_ALWAYS, 0, GX_AOP_AND, GX_ALWAYS, 0);
	label = "own";
	GX_Begin(GX_QUADS, GX_VTXFMT0, 4);
	GX_End();
	label = was;
}

static void push(const char *name, gfx_entity *e, s16 z) {
	gfx_queue_entry q;

	gfx_qe_entity(&q, e, 100, 100, z, COL_DEFAULT);
	label = name;
	gfx_frame_push(&q, 1);
}

int main(void) {
	static u8 rgba[16 * 16 * 4] ATTRIBUTE_ALIGN(32), i8[16 * 16] ATTRIBUTE_ALIGN(32);
	gfx_entity button, light, pill, glyph, own, grad;

	gxr_reset();
	gxr_draw_hook = drawn;
	gfx_init_video();
	gfx_init();
	gfx_gen_tex(&button, 16, 16, rgba, GFXT_RGBA8);
	gfx_gen_tex(&light, 16, 16, i8, GFXT_I8);
	gfx_gen_tex(&pill, 16, 16, rgba, GFXT_RGBA8);
	gfx_gen_tex(&glyph, 16, 16, i8, GFXT_A8);
	gfx_gen_gradient(&grad, 16, 16, 0xffffff00, 0xffffff00, 0xffffffff, 0xffffffff);
	memset(&own, 0, sizeof(own));
	own.type = GFXE_DRAW;
	own.w = own.h = 16;
	own.draw.fn = own_draw;

	gfx_frame_start();
	push("button", &button, 0);
	push("light", &light, 0);
	push("pill", &pill, 2);
	push("glyph", &glyph, 3);
	push("gradient", &grad, 0);
	push("mii", &own, 1);
	push("after", &pill, 2);
	gfx_frame_end();
	return 0;
}
