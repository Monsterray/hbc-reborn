// sdk/mboard's smallest app: A posts a message to this Wii's Message Board
// and prints the result; HOME or START leaves. The Wii Menu files the
// message the next time it starts. make -C sdk/mboard/examples/minimal, then
// send mboard_minimal.dol with Wiiload. Public domain, as mboard.

#include <stdio.h>
#include <gccore.h>
#include <wiiuse/wpad.h>

#include "mboard.h"

int main(void) {
	GXRModeObj *mode;
	void *xfb;
	int r, i;

	VIDEO_Init();
	WPAD_Init();
	PAD_Init();
	mode = VIDEO_GetPreferredMode(NULL);
	xfb = MEM_K0_TO_K1(SYS_AllocateFramebuffer(mode));
	console_init(xfb, 20, 20, mode->fbWidth, mode->xfbHeight, mode->fbWidth * VI_DISPLAY_PIX_SZ);
	VIDEO_Configure(mode);
	VIDEO_SetNextFramebuffer(xfb);
	VIDEO_SetBlack(false);
	VIDEO_Flush();
	VIDEO_WaitVSync();

	printf("mboard %s\n\n", MBOARD_VERSION);
	printf("A: post a message to this Wii's board.\nHOME or START: leave.\n\n");

	for (;;) {
		u32 down = 0, pad = 0;

		WPAD_ScanPads();
		PAD_ScanPads();
		for (i = 0; i < 4; ++i) {
			down |= WPAD_ButtonsDown(i);
			pad |= PAD_ButtonsDown(i);
		}
		if (down & (WPAD_BUTTON_HOME | WPAD_CLASSIC_BUTTON_HOME) || pad & PAD_BUTTON_START)
			break;
		if (down & (WPAD_BUTTON_A | WPAD_CLASSIC_BUTTON_A) || pad & PAD_BUTTON_A) {
			// mboard opens ISFS itself; no internet and no AHBPROT needed.
			r = mboard_post("mboard_minimal", "Hello from homebrew.\nPosted with sdk/mboard.");
			printf("mboard_post: %d (%s)\n", r, mboard_strerror(r));
		}
		VIDEO_WaitVSync();
	}

	printf("\nBye.\n");
	VIDEO_WaitVSync();
	return 0;
}
