// sdk/mii's drawing example: one Mii on the TV, drawn with GX, built in CI
// (make -C sdk/mii/examples/draw).
//
// It needs the user's own Wii files on the SD card: HOME > HBC > Save Wii
// Menu art puts RFL_Res.dat (the face models) and the Mii Channel's bodies
// in sd:/wiimenu/mii. It draws the first Mii in the plaza (or a random one),
// on the Mii Channel's body if it is there, turning slowly. A: the next
// expression. HOME: leave. A text console says what it loads, and stays when
// something is missing. Public domain, like the library.
//
// Wiiload arguments: SECONDS leaves by itself after that long, for a run
// nobody watches (wiiload mii_draw.dol 20); a crash then goes back to the
// loader too.

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <fat.h>
#include <gccore.h>
#include <ogc/lwp_watchdog.h>   // gettime()
#include <wiiuse/wpad.h>

#include "mii.h"
#include "miidraw.h"

extern void __exception_setreload(int seconds);   // libogc's, not in its headers

static GXRModeObj *mode;
static float leave_after;   // seconds, from Wiiload's arguments; 0: only HOME
static u64 started;

static u32 buttons(void) {
	WPAD_ScanPads();
	return WPAD_ButtonsDown(0);
}

static int leave(u32 down) {
	return (down & WPAD_BUTTON_HOME) || (leave_after > 0 && diff_usec(started, gettime()) / 1e6f > leave_after);
}

// The console stays on the TV until HOME.
static int stop(const char *what, int r) {
	printf("%s: %s\n\nHOME: leave.\n", what, mii_strerror(r));
	while (!leave(buttons()))
		VIDEO_WaitVSync();
	return 0;
}

// The first Mii in the plaza, or a random one.
static void pick(mii *m) {
	static mii_db db;   // about 780 KB of file, on the heap; the struct is small
	uint32_t seed = (uint32_t) gettime();
	int i;

	if (mii_db_load(&db) == MII_OK) {
		for (i = 0; i < MII_DB_SLOTS; ++i)
			if (mii_db_get(&db, i, m) == MII_OK) {
				mii_db_free(&db);
				return;
			}
		mii_db_free(&db);
	}
	mii_random(m, MII_ANY, MII_ANY, &seed);
}

static void gx_init(void) {
	// The GX FIFO in MEM1: a static array, never the heap (README, "Add it
	// to your app").
	static u8 fifo[256 * 1024] ATTRIBUTE_ALIGN(32);

	DCFlushRange(fifo, sizeof(fifo));   // .bss's zeros, cached: not over the commands later
	GX_Init(fifo, sizeof(fifo));
	GX_SetCopyClear((GXColor) { 40, 60, 90, 255 }, 0x00ffffff);
	GX_SetViewport(0, 0, mode->fbWidth, mode->efbHeight, 0, 1);
	GX_SetScissor(0, 0, mode->fbWidth, mode->efbHeight);
	GX_SetDispCopySrc(0, 0, mode->fbWidth, mode->efbHeight);
	GX_SetDispCopyDst(mode->fbWidth, mode->xfbHeight);
	GX_SetDispCopyYScale((f32) mode->xfbHeight / (f32) mode->efbHeight);
	GX_SetCopyFilter(mode->aa, mode->sample_pattern, GX_TRUE, mode->vfilter);
	GX_SetFieldMode(mode->field_rendering, mode->viHeight == 2 * mode->xfbHeight ? GX_ENABLE : GX_DISABLE);
	GX_SetPixelFmt(GX_PF_RGB8_Z24, GX_ZC_LINEAR);
	GX_SetColorUpdate(GX_TRUE);
	GX_SetZMode(GX_TRUE, GX_LEQUAL, GX_TRUE);   // Z writes on at the copy, so it clears Z
}

int main(int argc, char **argv) {
	static mii_res res;
	static mii_model model;
	static mii_body body;
	void *xfb[2];
	mii m;
	char name[MII_NAME_UTF8_MAX];
	int r, back = 0, expression = MII_EXPR_NORMAL, anim;
	float aspect;
	u64 start;

	started = gettime();
	if (argc > 1 && (leave_after = strtof(argv[1], NULL)) > 0)
		__exception_setreload(8);
	VIDEO_Init();
	WPAD_Init();
	mode = VIDEO_GetPreferredMode(NULL);
	xfb[0] = MEM_K0_TO_K1(SYS_AllocateFramebuffer(mode));
	xfb[1] = MEM_K0_TO_K1(SYS_AllocateFramebuffer(mode));
	console_init(xfb[0], 20, 20, mode->fbWidth, mode->xfbHeight, mode->fbWidth * VI_DISPLAY_PIX_SZ);
	VIDEO_Configure(mode);
	VIDEO_SetNextFramebuffer(xfb[0]);
	VIDEO_SetBlack(false);
	VIDEO_Flush();
	VIDEO_WaitVSync();

	printf("\n sdk/mii %s, drawing %s\n\n", MII_VERSION, MIIDRAW_VERSION);
	if (!fatInitDefault())
		return stop("SD card", MII_E_NO_FILE);
	if ((r = mii_res_load(&res, NULL)) < 0)   // MII_E_NO_FILE: Save Wii Menu art first
		return stop(MII_RES_PATH, r);
	pick(&m);
	mii_get_name(m.name, name, sizeof(name));
	printf("Building %s...\n", name);
	r = mii_model_make(&res, &m, 128, &model);   // about 0.1 s: outside the frame loop
	mii_res_free(&res);                          // the model keeps what it needs
	if (r < 0)
		return stop("mii_model_make", r);
	if (mii_body_load(&body, m.sex == MII_FEMALE ? MII_BODY_FEMALE_PATH : MII_BODY_MALE_PATH) == MII_OK)
		mii_model_set_body(&model, &body);       // the Wii's own; else the library's
	anim = 1 + mii_body_anim(&body, "bodyWait"); // 0 (stand still) without a Wii body
	printf("A: the next expression. HOME: leave.\n");
	VIDEO_WaitVSync();

	gx_init();
	// mii_view's aspect is the shape on the TV, not in pixels: the Wii
	// spreads the whole framebuffer over the screen, 16:9 or 4:3 as the Wii
	// is set, so a 16:9 Wii draws each pixel a third wider than a 4:3 one.
	aspect = CONF_GetAspectRatio() == CONF_ASPECT_16_9 ? 16.0f / 9 : 4.0f / 3;
	start = gettime();
	for (;;) {
		u32 down = buttons();
		float secs = diff_usec(start, gettime()) / 1e6f;
		mii_pose pose;
		Mtx44 proj;
		Mtx view;

		if (leave(down))
			break;
		if (down & WPAD_BUTTON_A)
			expression = (expression + 1) % MII_EXPR_COUNT;
		memset(&pose, 0, sizeof(pose));
		pose.yaw = 0.6f * sinf(secs * 0.5f);
		pose.expression = expression;
		pose.anim = anim;
		pose.frame = mii_anim_frame(&body, anim, secs, NULL);
		pose.shadow = model.body != NULL;
		// The camera that frames the Mii in this viewport (the whole
		// screen), then the Mii.
		GX_SetViewport(0, 0, mode->fbWidth, mode->efbHeight, 0, 1);
		mii_view(&model, &pose, aspect, 0.05f, MII_VIEW_FOVY, proj, view);
		GX_LoadProjectionMtx(proj, GX_PERSPECTIVE);
		mii_draw(&model, &pose, view, NULL);
		GX_CopyDisp(xfb[back], GX_TRUE);
		GX_DrawDone();
		VIDEO_SetNextFramebuffer(xfb[back]);
		VIDEO_Flush();
		VIDEO_WaitVSync();
		back ^= 1;
	}
	mii_model_free(&model);
	mii_body_free(&body);
	WPAD_Shutdown();
	return 0;
}
