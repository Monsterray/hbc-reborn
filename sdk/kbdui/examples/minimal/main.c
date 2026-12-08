// sdk/kbdui's smallest app (kbdui_app.h): asks for one line of text with the
// Wii Menu's keyboard and shows it. make -C sdk/kbdui/examples/minimal, then
// send kbdui_minimal.dol with Wiiload. The art is the user's own: HBC's HOME >
// HBC > Save Wii Menu art puts it in sd:/wiimenu. Public domain.

#include <stdio.h>
#include <fat.h>
#include <gccore.h>
#include <wiiuse/wpad.h>

#include "kbdui_app.h"
#ifdef HBC_AGENT
#include "hbc_agent.h"   // make AGENT=1: hbc.py exit brings it back to HBC (the test bench's build)
#endif

#define FIFO_SIZE (256 * 1024)

static u8 fifo[FIFO_SIZE] ATTRIBUTE_ALIGN(32);   // in .bss, so in MEM1, where the GP's FIFO must be
static kbdui_app app;                            // large: not on the stack
static GXRModeObj *mode;
static void *xfb[2];

// A text console on xfb[0], on the TV.
static void console(void) {
	VIDEO_ClearFrameBuffer(mode, xfb[0], COLOR_BLACK);
	console_init(xfb[0], 20, 20, mode->fbWidth, mode->xfbHeight, mode->fbWidth * VI_DISPLAY_PIX_SZ);
	VIDEO_SetNextFramebuffer(xfb[0]);
	VIDEO_Flush();
	VIDEO_WaitVSync();
}

static void gx_init(void) {
	GX_Init(fifo, FIFO_SIZE);
	GX_SetCopyClear((GXColor) { 0, 0, 0, 255 }, GX_MAX_Z24);
	GX_SetDispCopyYScale(GX_GetYScaleFactor(mode->efbHeight, mode->xfbHeight));
	GX_SetDispCopySrc(0, 0, mode->fbWidth, mode->efbHeight);
	GX_SetDispCopyDst(mode->fbWidth, mode->xfbHeight);
	GX_SetCopyFilter(mode->aa, mode->sample_pattern, GX_TRUE, mode->vfilter);
	GX_SetFieldMode(mode->field_rendering, mode->viHeight == 2 * mode->xfbHeight ? GX_ENABLE : GX_DISABLE);
	GX_SetPixelFmt(GX_PF_RGB8_Z24, GX_ZC_LINEAR);
}

static void wait_button(void) {
	int i;

	for (;;) {
		WPAD_ScanPads();
		PAD_ScanPads();
		for (i = 0; i < 4; ++i)
			if (WPAD_ButtonsDown(i) || PAD_ButtonsDown(i))
				return;
		VIDEO_WaitVSync();
	}
}

int main(void) {
	kbdui_setting s;
	int fb = 0, r;

	VIDEO_Init();
	WPAD_Init();
	PAD_Init();
	WPAD_SetDataFormat(WPAD_CHAN_ALL, WPAD_FMT_BTNS_ACC_IR);   // the pointer
	mode = VIDEO_GetPreferredMode(NULL);
	VIDEO_Configure(mode);
	xfb[0] = MEM_K0_TO_K1(SYS_AllocateFramebuffer(mode));
	xfb[1] = MEM_K0_TO_K1(SYS_AllocateFramebuffer(mode));
	VIDEO_SetBlack(false);
	console();
#ifdef HBC_AGENT
	hbc_agent_init(NULL);
#endif
	printf("kbdui %s: loading the keyboard from sd:/wiimenu\n", KBDUI_VERSION);
	if (!fatInitDefault() || kbdui_app_open(&app, "sd:/wiimenu", NULL, NULL, NULL) != KBDUI_OK) {
		printf("\nThe Wii Menu's keyboard is not in sd:/wiimenu.\n"
			   "HBC puts it there: HOME > HBC > Save Wii Menu art.\n\nPress a button to leave.\n");
		wait_button();
		return 0;
	}

	gx_init();
	s = kbdui_app_setting(&app, KBDUI_PRESET_NORMAL);   // both boards, no line feed: one line
	s.hint = "Type your name";
	r = kbdui_app_start(&app, &s);
	while (r == KBDUI_OK && kbdui_app_frame(&app, mode->fbWidth, mode->efbHeight)) {   // the pads, then the keyboard drawn
		fb ^= 1;
		GX_CopyDisp(xfb[fb], GX_TRUE);
		GX_DrawDone();
		VIDEO_SetNextFramebuffer(xfb[fb]);
		VIDEO_Flush();
		VIDEO_WaitVSync();
	}

	console();
	if (r != KBDUI_OK)
		printf("The keyboard did not start: error %d.\n", r);
	else if (kbdui_pressed_ok(app.ui))
		printf("You typed: %s\n", kbdui_text(app.ui));
	else
		printf("Cancelled.\n");
	kbdui_app_close(&app);
	printf("\nPress a button to leave.\n");
	wait_button();
	return 0;
}
