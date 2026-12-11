/* sdk/mii's drawing (miidraw.c, miibody.c, miifx.c) on a PC against a GX
 * that records what it sends (gxrec.c), for tests/host/test_miidraw.py:
 *
 *   miigx_host RES [BODY [BREFF BREFT]]
 *
 * For each case, a default Mii's model built fresh (its head's display
 * lists recorded at its first draw), drawn twice as an app would: the app
 * sets TEV stage 1's order through libogc before each draw (another one the
 * second time). After each draw it prints the lists recorded and called and
 * every register whose GPU value differs from libogc's copy, then each TEV
 * set-up a primitive was drawn with (below):
 *
 *   CASE draw N: level L, recorded R, called C, primitives P, mismatches: none
 *   CASE draw N: level L, recorded R, called C, primitives P, mismatches: REG hw H shadow S ...
 *   CASE draw N setups: SETUP | SETUP ...
 *   CASE draw N tev: STAGES | STAGES ...
 *
 * (the last: each two-stage set-up in full, stage_text). "dressed" is the
 * head alone of a Mii with a cap, glasses and a beard.
 * Cases: the whole Mii and the head alone at head levels 0, 1 and 2; with
 * BODY (a body file, as test_miidraw.body() writes), the whole Mii on it;
 * "faces", a model whose faces the GPU draws (mii_model_make_faces) first:
 *
 *   faces made setups: SETUP | ...
 *   faces left: swaps R/T R/T R/T R/T, tables T0 T1 T2 T3
 *
 * (stages 0 to 3's swap tables, and the four tables as channel letters);
 * with BREFF and BREFT (effect files, as test_miifx.py writes), emitter "a"
 * played two frames and drawn by mii_fx_draw:
 *
 *   fx: N particles, mismatches: ...
 *   fx setups: SETUP | ...
 *
 * and "light ...: ambient A" and "gpu ticks: N" (run_light), "gpu sync: ..."
 * (run_gpu_sync), "icon: ..."
 * (run_icon), "smooth ..." (run_smooth, with BODY), "fx left: STATE" and
 * "icon fx: ..." (run_icon_fx, with BREFF and BREFT);
 * "faces dither:", "icon dither:" and "smooth dither:" give the dither the
 * offscreen pass drew with and left ("drawn off, after on").
 *
 * A set-up is the TEV stages' count, then per stage the swap tables its
 * raster colour and texture read through (R/T) and, when the stage reads a
 * konstant, its select ("kSEL"): "4: 0/1 k12, 0/3 k13, 0/2, 0/0". */

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "gxrec.h"
#include "mii.h"
#include "miidraw.h"

static mii_res res;
static mii_body body;
static int have_body;

/* ---- The TEV set-ups primitives are drawn with ---------------------------------- */

#define SETUPS 16

static char setups[SETUPS][256];   /* 16 stages: "16:" and 16 ", 3/3 k31" fit */
static int nsetups;
static char tevs[SETUPS][256];     /* the head's: two stages in full */
static int ntevs;

/* A stage in full: its colour and alpha inputs (a, b, c, d: d + (1 - c) a
 * + c b), the colour's scale, the konstant selects (colour/alpha) when it
 * reads one, the swap tables (raster/texture; a texture table other than 0
 * as its channel letters), and what its order enables:
 * "tex" a texture, "ras" a colour channel. */
static int stage_text(char *s, size_t n, int st) {
	static const char *const cin[16] = { "CPREV", "APREV", "C0", "A0", "C1", "A1", "C2", "A2",
										  "TEXC", "TEXA", "RASC", "RASA", "ONE", "HALF", "KONST", "ZERO" };
	static const char *const ain[8] = { "APREV", "A0", "A1", "A2", "TEXA", "RASA", "KONST", "ZERO" };
	static const char *const scale[4] = { "", "*2", "*4", "/2" };
	u32 c = gxr_hw[GXR_TEVC0 + st], a = gxr_hw[GXR_TEVA0 + st], k = gxr_hw[GXR_KSEL0 + st / 2];
	u32 o = gxr_hw[GXR_TREF0 + st / 2] >> (st & 1 ? 12 : 0);
	int konst = 0, i, len;

	for (i = 0; i < 4; ++i)
		konst |= (c >> 4 * i & 15) == GX_CC_KONST || (a >> (4 + 3 * i) & 7) == GX_CA_KONST;
	len = snprintf(s, n, "C=%s,%s,%s,%s%s A=%s,%s,%s,%s", cin[c >> 12 & 15], cin[c >> 8 & 15], cin[c >> 4 & 15],
				   cin[c & 15], scale[c >> 20 & 3], ain[a >> 13 & 7], ain[a >> 10 & 7], ain[a >> 7 & 7],
				   ain[a >> 4 & 7]);
	if (konst)
		len += snprintf(s + len, n - (size_t) len, " k%u/%u", (unsigned) (k >> (st & 1 ? 14 : 4) & 31),
						(unsigned) (k >> (st & 1 ? 19 : 9) & 31));
	len += snprintf(s + len, n - (size_t) len, " sw%u/%u", (unsigned) (a & 3), (unsigned) (a >> 2 & 3));
	if (a >> 2 & 3) {   /* the texture's swap table, as channel letters */
		u32 lo = gxr_hw[GXR_KSEL0 + 2 * (a >> 2 & 3)], hi = gxr_hw[GXR_KSEL0 + 2 * (a >> 2 & 3) + 1];

		len += snprintf(s + len, n - (size_t) len, "=%c%c%c%c", "RGBA"[lo & 3], "RGBA"[lo >> 2 & 3],
						"RGBA"[hi & 3], "RGBA"[hi >> 2 & 3]);
	}
	len += snprintf(s + len, n - (size_t) len, " %s%s%s",
					o >> 6 & 1 ? "tex" : "", (o >> 6 & 1) && (o >> 7 & 7) != 7 ? "+" : "",
					(o >> 7 & 7) != 7 ? "ras" : (o >> 6 & 1) ? "" : "-");
	return len;
}

static void tev_seen(void) {
	char s[sizeof(tevs[0])];
	int n = (int) gxr_hw[GXR_NUMTEV], i, len;

	if (n != 2)
		return;
	len = snprintf(s, sizeof(s), "2: ");
	len += stage_text(s + len, sizeof(s) - (size_t) len, 0);
	len += snprintf(s + len, sizeof(s) - (size_t) len, "; ");
	len += stage_text(s + len, sizeof(s) - (size_t) len, 1);
	snprintf(s + len, sizeof(s) - (size_t) len, "; mat %08x", (unsigned) gxr_hw[GXR_MAT0]);
	for (i = 0; i < ntevs; ++i)
		if (!strcmp(tevs[i], s))
			return;
	if (ntevs < SETUPS)
		strcpy(tevs[ntevs++], s);
}

/* The dither each primitive was drawn with: bit 0 off, bit 1 on. */
static unsigned dither_drawn;

static const char *dither_text(unsigned bits) {
	static const char *const text[4] = { "none", "off", "on", "both" };

	return text[bits & 3];
}

static void setup_seen(void) {
	char s[sizeof(setups[0])];
	int n = (int) gxr_hw[GXR_NUMTEV], st, i, len;

	dither_drawn |= gxr_hw[GXR_DITHER] ? 2 : 1;
	tev_seen();
	len = snprintf(s, sizeof(s), "%d:", n);
	for (st = 0; st < n && st < 16; ++st) {
		u32 c = gxr_hw[GXR_TEVC0 + st], a = gxr_hw[GXR_TEVA0 + st];
		u32 k = gxr_hw[GXR_KSEL0 + st / 2] >> (st & 1 ? 14 : 4) & 31;
		int konst = 0;

		for (i = 0; i < 4; ++i)
			konst |= (c >> 4 * i & 15) == GX_CC_KONST || (a >> (4 + 3 * i) & 7) == 6;   /* GX_CA_KONST */
		len += snprintf(s + len, sizeof(s) - (size_t) len, "%s %u/%u", st ? "," : "", (unsigned) (a & 3),
						(unsigned) (a >> 2 & 3));
		if (konst)
			len += snprintf(s + len, sizeof(s) - (size_t) len, " k%u", (unsigned) k);
	}
	for (i = 0; i < nsetups; ++i)
		if (!strcmp(setups[i], s))
			return;
	if (nsetups < SETUPS)
		strcpy(setups[nsetups++], s);
}

static void print_setups(const char *name, const char *what) {
	int i;

	printf("%s%s setups:", name, what);
	for (i = 0; i < nsetups; ++i)
		printf("%s %s", i ? " |" : "", setups[i]);
	printf("\n");
	nsetups = 0;
}

static void print_tevs(const char *name, const char *what) {
	int i;

	printf("%s%s tev:", name, what);
	for (i = 0; i < ntevs; ++i)
		printf("%s %s", i ? " |" : "", tevs[i]);
	printf("\n");
	ntevs = 0;
}

/* The app's GX as GX_Init leaves the swap tables (RGBA, RRRA, GGGA, BBBA),
 * the dither (on) and the pixel format (RGB8_Z24). */
static void app_init(void) {
	gxr_reset();
	GX_SetTevSwapModeTable(GX_TEV_SWAP0, GX_CH_RED, GX_CH_GREEN, GX_CH_BLUE, GX_CH_ALPHA);
	GX_SetTevSwapModeTable(GX_TEV_SWAP1, GX_CH_RED, GX_CH_RED, GX_CH_RED, GX_CH_ALPHA);
	GX_SetTevSwapModeTable(GX_TEV_SWAP2, GX_CH_GREEN, GX_CH_GREEN, GX_CH_GREEN, GX_CH_ALPHA);
	GX_SetTevSwapModeTable(GX_TEV_SWAP3, GX_CH_BLUE, GX_CH_BLUE, GX_CH_BLUE, GX_CH_ALPHA);
	GX_SetDither(GX_TRUE);
	GX_SetPixelFmt(GX_PF_RGB8_Z24, GX_ZC_LINEAR);
	nsetups = ntevs = 0;
	dither_drawn = 0;
	gxr_draw_hook = setup_seen;
}

/* The pixel state a call leaves, gxrec.c's packing in hex:
 * "dither D pixfmt P cupdate C aupdate A blend B dstalpha D zmode Z
 * zcomploc L acmp A cull C tev T chans N texgens N". */
static void print_state(const char *what) {
	static const int regs[] = { GXR_DITHER, GXR_PIXFMT, GXR_CUPDATE, GXR_AUPDATE, GXR_BLEND, GXR_DSTALPHA,
								GXR_ZMODE, GXR_ZCOMPLOC, GXR_ACMP, GXR_CULL, GXR_NUMTEV, GXR_NUMCHANS,
								GXR_NUMTEXGEN };
	static const char *const names[] = { "dither", "pixfmt", "cupdate", "aupdate", "blend", "dstalpha", "zmode",
										 "zcomploc", "acmp", "cull", "tev", "chans", "texgens" };
	unsigned i;

	printf("%s:", what);
	for (i = 0; i < sizeof(regs) / sizeof(regs[0]); ++i)
		printf(" %s %x", names[i], (unsigned) gxr_hw[regs[i]]);
	printf("\n");
}

static void mismatches(void) {
	int r, any = 0;

	for (r = 0; r < GXR_COUNT; ++r)
		if (gxr_hw[r] != gxr_shadow[r]) {
			printf(" %s hw %#x shadow %#x", gxr_name(r), (unsigned) gxr_hw[r], (unsigned) gxr_shadow[r]);
			any = 1;
		}
	printf("%s\n", any ? "" : " none");
}

static void report(const char *name, int n, const mii_model *md) {
	char what[16];
	int r, level = -1;

	for (r = 0; r <= MII_HEAD_LODS; ++r)   /* the level whose lists were made */
		if (md->head_dl[r][0])
			level = r;
	printf("%s draw %d: level %d, recorded %d, called %d, primitives %d, mismatches:", name, n, level,
		   gxr_lists_recorded, gxr_lists_called, gxr_prims_called);
	mismatches();
	snprintf(what, sizeof(what), " draw %d", n);
	print_setups(name, what);
	print_tevs(name, what);
}

/* What mii_model_make_faces leaves: stages 0 to 3's swap tables and the
 * tables themselves. */
static void faces_left(const char *name) {
	int st, t, c;

	printf("%s left: swaps", name);
	for (st = 0; st < 4; ++st)
		printf(" %u/%u", (unsigned) (gxr_hw[GXR_TEVA0 + st] & 3), (unsigned) (gxr_hw[GXR_TEVA0 + st] >> 2 & 3));
	printf(", tables");
	for (t = 0; t < 4; ++t) {
		u32 lo = gxr_hw[GXR_KSEL0 + 2 * t], hi = gxr_hw[GXR_KSEL0 + 2 * t + 1];
		u32 ch[4] = { lo & 3, lo >> 2 & 3, hi & 3, hi >> 2 & 3 };

		printf(" ");
		for (c = 0; c < 4; ++c)
			printf("%c", "RGBA"[ch[c]]);
	}
	printf("\n");
}

static int dressed;   /* the next run's Mii wears a cap and glasses, and a beard */

static int run(const char *name, int head_only, int lod, int on_body, int faces) {
	mii m;
	mii_model md;
	mii_model_opts o = { 64, 0, NULL, MII_HEAD_LODS, faces };
	mii_pose pose;
	Mtx44 proj;
	Mtx view;
	int r;

	mii_default(&m, MII_MALE);
	if (dressed) {
		m.hair_type = 1;   /* the synthetic resource's cap 0 is empty */
		m.glass_type = 1;
		m.beard_type = 1;
		dressed = 0;
	}
	memset(&md, 0, sizeof(md));
	if ((r = mii_model_build(&res, &m, &o, &md)) < 0) {
		printf("%s: model: %s\n", name, mii_strerror(r));
		return 1;
	}
	if (on_body && (r = mii_model_set_body(&md, &body)) < 0) {
		printf("%s: set_body: %s\n", name, mii_strerror(r));
		mii_model_free(&md);
		return 1;
	}
	memset(&pose, 0, sizeof(pose));
	pose.head_only = head_only;
	pose.lod = lod;
	app_init();
	if (faces) {
		if ((r = mii_model_make_faces(&md, &res, (GXColor) { 0, 0, 0, 255 })) < 0) {
			printf("%s: make_faces: %s\n", name, mii_strerror(r));
			mii_model_free(&md);
			return 1;
		}
		print_setups(name, " made");
		faces_left(name);
		printf("%s dither: drawn %s, after %s\n", name, dither_text(dither_drawn), gxr_hw[GXR_DITHER] ? "on" : "off");
	}
	GX_SetTevOrder(GX_TEVSTAGE1, GX_TEXCOORD1, GX_TEXMAP2, GX_COLOR0A0);   /* the app's stage 1 */
	mii_view(&md, &pose, 4.0f / 3, 0.05f, MII_VIEW_FOVY, proj, view);
	mii_draw(&md, &pose, view, NULL);
	report(name, 1, &md);
	GX_SetTevOrder(GX_TEVSTAGE1, GX_TEXCOORD3, GX_TEXMAP5, GX_COLOR0A0);   /* changed between draws */
	mii_draw(&md, &pose, view, NULL);
	report(name, 2, &md);
	mii_model_free(&md);
	gxr_draw_hook = NULL;
	return 0;
}

/* pose.light: the ambient colour each light leaves (NULL is the icon's),
 * and the GPU's time for a draw between mii_gpu_begin and mii_gpu_end:
 *
 *   light icon|soft|mid|null: ambient A
 *   gpu ticks: N */
static int run_light(void) {
	static const struct { const char *name; const mii_light *l; } lights[] = {
		{ "icon", MII_LIGHT_ICON }, { "soft", MII_LIGHT_SOFT }, { "mid", MII_LIGHT_MID }, { "null", NULL } };
	mii m;
	mii_model md;
	mii_pose pose;
	Mtx44 proj;
	Mtx view;
	unsigned i;
	int r;

	mii_default(&m, MII_MALE);
	memset(&md, 0, sizeof(md));
	if ((r = mii_model_make(&res, &m, 64, &md)) < 0) {
		printf("light: model: %s\n", mii_strerror(r));
		return 1;
	}
	memset(&pose, 0, sizeof(pose));
	pose.head_only = 1;
	mii_view(&md, &pose, 1, 0.05f, MII_VIEW_FOVY, proj, view);
	for (i = 0; i < sizeof(lights) / sizeof(lights[0]); ++i) {
		app_init();
		pose.light = lights[i].l;
		mii_gpu_begin();
		mii_draw(&md, &pose, view, NULL);
		mii_gpu_end();
		printf("light %s: ambient %#x\n", lights[i].name, (unsigned) gxr_hw[GXR_AMB0]);
	}
	printf("gpu ticks: %u\n", (unsigned) mii_gpu_ticks());
	gxr_draw_hook = NULL;
	mii_model_free(&md);
	return 0;
}

/* mii_gpu_begin beside an app's own draw-sync callback: the tokens each of
 * two callbacks the app sets saw, the first set before a mii_gpu_begin, the
 * second after one (taking the place of sdk/mii's), each followed by a
 * begin/end pair and a token of the app's:
 *
 *   gpu sync: first T ..., second T ...; ticks N */
static char sync_seen[2][64];

static void sync_note(int which, u16 token) {
	size_t len = strlen(sync_seen[which]);

	snprintf(sync_seen[which] + len, sizeof(sync_seen[which]) - len, " %x", (unsigned) token);
}

static void sync_first(u16 token) {
	sync_note(0, token);
}

static void sync_second(u16 token) {
	sync_note(1, token);
}

static int run_gpu_sync(void) {
	GX_SetDrawSyncCallback(sync_first);
	mii_gpu_begin();
	mii_gpu_end();
	GX_SetDrawSync(0x1234);
	GX_SetDrawSyncCallback(sync_second);
	GX_SetDrawSync(0x5678);
	mii_gpu_begin();
	mii_gpu_end();
	GX_SetDrawSync(0x9abc);
	GX_SetDrawSyncCallback(NULL);
	printf("gpu sync: first%s, second%s; ticks %u\n", sync_seen[0], sync_seen[1], (unsigned) mii_gpu_ticks());
	return 0;
}

/* mii_icon of a Mii with glasses: each run of primitives drawn alike, in
 * order, as "KIND cC aA bB dD xN": KIND o for an opaque part (stage 0's
 * alpha its konstant) or t for a translucent layer (its texture's alpha),
 * then the colour and alpha updates, the blend and the destination alpha
 * registers (gxrec.c's packing, hex), and how many primitives:
 *
 *   icon: RUN | RUN ...; after: cC aA bB dD */
static char icon_runs[1024];
static u32 icon_last[5];
static int icon_n;

static void icon_flush(void) {
	size_t len = strlen(icon_runs);

	if (icon_n)
		snprintf(icon_runs + len, sizeof(icon_runs) - len, "%s%c c%u a%u b%x d%x x%d", len ? " | " : "",
				 icon_last[0] ? 't' : 'o', (unsigned) icon_last[1], (unsigned) icon_last[2], (unsigned) icon_last[3],
				 (unsigned) icon_last[4], icon_n);
	icon_n = 0;
}

static void icon_seen(void) {
	u32 now[5] = { (gxr_hw[GXR_TEVA0] >> 4 & 7) == GX_CA_TEXA, gxr_hw[GXR_CUPDATE], gxr_hw[GXR_AUPDATE],
				   gxr_hw[GXR_BLEND], gxr_hw[GXR_DSTALPHA] };

	dither_drawn |= gxr_hw[GXR_DITHER] ? 2 : 1;
	if (icon_n && !memcmp(now, icon_last, sizeof(now))) {
		++icon_n;
		return;
	}
	icon_flush();
	memcpy(icon_last, now, sizeof(now));
	icon_n = 1;
}

static int run_icon(void) {
	mii m;
	mii_model md;
	uint8_t *buf = malloc(64 * 64 * 4 + 32), *dst = (uint8_t *) (((uintptr_t) buf + 31) & ~(uintptr_t) 31);
	int r;

	mii_default(&m, MII_MALE);
	m.glass_type = 1;
	if (!buf || (r = mii_model_make(&res, &m, 64, &md)) < 0) {
		printf("icon: model failed\n");
		free(buf);
		return 1;
	}
	app_init();
	icon_runs[0] = 0;
	icon_n = 0;
	gxr_draw_hook = icon_seen;
	r = mii_icon(&md, MII_EXPR_NORMAL, 64, (GXColor) { 0, 0, 0, 0 }, dst);
	icon_flush();
	printf("icon: %s; after: c%u a%u b%x d%x\n", r < 0 ? mii_strerror(r) : icon_runs, (unsigned) gxr_hw[GXR_CUPDATE],
		   (unsigned) gxr_hw[GXR_AUPDATE], (unsigned) gxr_hw[GXR_BLEND], (unsigned) gxr_hw[GXR_DSTALPHA]);
	printf("icon dither: drawn %s, after %s\n", dither_text(dither_drawn), gxr_hw[GXR_DITHER] ? "on" : "off");
	gxr_draw_hook = NULL;
	mii_model_free(&md);
	free(buf);
	return r < 0;
}

/* mii_smooth on the body, its shadow on (the synthetic body gets one: its
 * bone, an 8 x 8 texture): the shadow's primitives in the capture as icon
 * runs ("o" for its stage 0, C0 and the texture's alpha), the dither the
 * capture drew with, and the state mii_smooth_capture and mii_smooth_draw
 * leave (print_state), with libogc's copy's mismatches:
 *
 *   smooth shadow: RUN | ...
 *   smooth dither: drawn D, after A
 *   smooth capture: STATE
 *   smooth capture mismatches: ...
 *   smooth drawn: STATE
 *   smooth drawn mismatches: ... */
static void smooth_seen(void) {
	dither_drawn |= gxr_hw[GXR_DITHER] ? 2 : 1;
	if (gxr_hw[GXR_NUMTEV] == 1 && (gxr_hw[GXR_TEVC0] & 15) == GX_CC_C0 &&
		(gxr_hw[GXR_TEVA0] >> 4 & 7) == GX_CA_TEXA) {
		u32 now[5] = { 0, gxr_hw[GXR_CUPDATE], gxr_hw[GXR_AUPDATE], gxr_hw[GXR_BLEND], gxr_hw[GXR_DSTALPHA] };

		if (icon_n && !memcmp(now, icon_last, sizeof(now))) {
			++icon_n;
			return;
		}
		icon_flush();
		memcpy(icon_last, now, sizeof(now));
		icon_n = 1;
	}
}

static int run_smooth(void) {
	static uint8_t smooth_tex[64 * 128 * 4] __attribute__((aligned(32)));
	mii m;
	mii_model md;
	mii_pose pose;
	mii_smooth sm;
	Mtx44 proj;
	Mtx view;
	int r;

	body.shadow = 0;
	body.shadow_half = 10;
	body.shadow_tex.w = body.shadow_tex.h = 8;
	if (!body.shadow_tex.gx && !(body.shadow_tex.gx = calloc(1, 64)))
		return 1;
	mii_default(&m, MII_MALE);
	memset(&md, 0, sizeof(md));
	if ((r = mii_model_make(&res, &m, 64, &md)) < 0 || (r = mii_model_set_body(&md, &body)) < 0 ||
		(r = mii_smooth_init(&sm, 64, 128)) < 0) {
		printf("smooth: %s\n", mii_strerror(r));
		mii_model_free(&md);
		return 1;
	}
	/* A texture capture takes 32-byte aligned (gxrec.c's memalign is calloc
	 * on Windows). */
	free(sm.tex);
	sm.tex = smooth_tex;
	memset(&pose, 0, sizeof(pose));
	pose.shadow = 1;
	mii_view(&md, &pose, 0.5f, 0.05f, MII_VIEW_FOVY, proj, view);
	app_init();
	icon_runs[0] = 0;
	icon_n = 0;
	gxr_draw_hook = smooth_seen;
	r = mii_smooth_capture(&sm, &md, &pose, proj, view);
	icon_flush();
	printf("smooth shadow: %s\n", r < 0 ? mii_strerror(r) : icon_runs);
	printf("smooth dither: drawn %s, after %s\n", dither_text(dither_drawn), gxr_hw[GXR_DITHER] ? "on" : "off");
	print_state("smooth capture");
	printf("smooth capture mismatches:");
	mismatches();
	gxr_draw_hook = NULL;
	mii_smooth_draw(&sm);
	print_state("smooth drawn");
	printf("smooth drawn mismatches:");
	mismatches();
	sm.tex = NULL;
	mii_smooth_free(&sm);
	mii_model_free(&md);
	return r < 0;
}

/* mii_icon_fx with the effect's particles (issue #62): the particles'
 * primitives as icon runs ("o": the fx stage, K1 and C0 by the texture),
 * and the writes and destination alpha it leaves:
 *
 *   icon fx: RUN | ...; after: cC aA dD */
static void fx_icon_seen(void) {
	u32 c = gxr_hw[GXR_TEVC0];

	if (gxr_hw[GXR_NUMTEV] == 1 && (c >> 12 & 15) == GX_CC_KONST && (c >> 8 & 15) == GX_CC_C0) {
		u32 now[5] = { 0, gxr_hw[GXR_CUPDATE], gxr_hw[GXR_AUPDATE], gxr_hw[GXR_BLEND], gxr_hw[GXR_DSTALPHA] };

		if (icon_n && !memcmp(now, icon_last, sizeof(now))) {
			++icon_n;
			return;
		}
		icon_flush();
		memcpy(icon_last, now, sizeof(now));
		icon_n = 1;
	}
}

static int run_icon_fx(const mii_fx_state *s) {
	mii m;
	mii_model md;
	uint8_t *buf = malloc(64 * 64 * 4 + 32), *dst = (uint8_t *) (((uintptr_t) buf + 31) & ~(uintptr_t) 31);
	int r;

	mii_default(&m, MII_MALE);
	if (!buf || (r = mii_model_make(&res, &m, 64, &md)) < 0) {
		printf("icon fx: model failed\n");
		free(buf);
		return 1;
	}
	app_init();
	icon_runs[0] = 0;
	icon_n = 0;
	gxr_draw_hook = fx_icon_seen;
	r = mii_icon_fx(&md, MII_EXPR_NORMAL, s, 64, (GXColor) { 0, 0, 0, 0 }, dst);
	icon_flush();
	printf("icon fx: %s; after: c%u a%u d%x\n", r < 0 ? mii_strerror(r) : icon_runs, (unsigned) gxr_hw[GXR_CUPDATE],
		   (unsigned) gxr_hw[GXR_AUPDATE], (unsigned) gxr_hw[GXR_DSTALPHA]);
	gxr_draw_hook = NULL;
	mii_model_free(&md);
	free(buf);
	return r < 0;
}

/* Emitter "a" of the files, played two frames at the origin, drawn from
 * 100 in front, after the app has set stage 0's konstant select its own way;
 * then in an icon (run_icon_fx). */
static int run_fx(const char *breff, const char *breft) {
	static mii_fx fx;
	static mii_fx_state s;
	static const float at[3][4] = { { 1, 0, 0, 0 }, { 0, 1, 0, 0 }, { 0, 0, 1, 0 } };
	Mtx view;
	int r, e;

	if ((r = mii_fx_load(&fx, breff, breft)) < 0) {
		printf("fx: %s\n", mii_strerror(r));
		return 1;
	}
	mii_fx_init(&s, &fx, 1);
	if ((e = mii_fx_find(&fx, "a")) < 0 || mii_fx_play(&s, e, at) <= 0) {
		printf("fx: no emitter a\n");
		mii_fx_free(&fx);
		return 1;
	}
	mii_fx_step(&s, 2);
	app_init();
	GX_SetTevKColorSel(GX_TEVSTAGE0, GX_TEV_KCSEL_K0);   /* the app's */
	guMtxIdentity(view);
	view[2][3] = -100;
	GX_SetZCompLoc(GX_TRUE);   /* GX_Init's: the app's */
	mii_fx_draw(&s, view);
	printf("fx: %d particles, mismatches:", mii_fx_particles(&s, NULL, 0));
	mismatches();
	print_setups("fx", "");
	print_state("fx left");
	gxr_draw_hook = NULL;
	r = run_icon_fx(&s);
	mii_fx_free(&fx);
	return r;
}

int main(int argc, char **argv) {
	int r, bad = 0;

	if (argc != 2 && argc != 3 && argc != 5) {
		fprintf(stderr, "usage: miigx_host RES [BODY [BREFF BREFT]]\n");
		return 2;
	}
	if ((r = mii_res_load(&res, argv[1])) < 0) {
		printf("res: %s\n", mii_strerror(r));
		return 1;
	}
	if (argc >= 3) {
		if ((r = mii_body_load(&body, argv[2])) < 0) {
			printf("body: %s\n", mii_strerror(r));
			return 1;
		}
		have_body = 1;
	}
	bad |= run("whole lod 0", 0, 0, 0, 0);
	bad |= run("head lod 0", 1, 0, 0, 0);
	bad |= run("whole lod 1", 0, 1, 0, 0);
	bad |= run("head lod 2", 1, 2, 0, 0);
	bad |= run("faces", 0, 0, 0, 1);
	dressed = 1;
	bad |= run("dressed", 1, 0, 0, 0);
	bad |= run_light();
	bad |= run_gpu_sync();
	bad |= run_icon();
	if (have_body) {
		bad |= run("body lod 0", 0, 0, 1, 0);
		bad |= run("body lod 1", 0, 1, 1, 0);
		bad |= run_smooth();
		mii_body_free(&body);
	}
	if (argc == 5)
		bad |= run_fx(argv[3], argv[4]);
	mii_res_free(&res);
	return bad;
}
