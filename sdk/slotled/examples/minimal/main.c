// sdk/slotled's smallest app: the slot light breathes, A flashes it over the
// breathing, HOME or START leaves with the light as it was found.
// make -C sdk/slotled/examples/minimal, then send slotled_minimal.dol with
// Wiiload. Dolphin runs it but shows no slot light. zlib licence, as slotled.

#include <stdio.h>
#include <gccore.h>
#include <wiiuse/wpad.h>

#include "slotled.h"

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

	printf("slotled %s\n\n", SLOTLED_VERSION);
	r = slotled_init();
	if (r == SLOTLED_OK)
		r = slotled_pulse(0, 255, 2000, 0);   // breathe every 2 s, until replaced
	if (r < 0)
		printf("The slot light did not start: error %d.\n", r);
	else
		printf("The slot light breathes. A: a flash over it.\n");
	printf("HOME or START: leave.\n");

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
		if (down & (WPAD_BUTTON_A | WPAD_CLASSIC_BUTTON_A) || pad & PAD_BUTTON_A)
			slotled_flash(255, 60);           // full for 60 ms; the breathing goes on beneath
		VIDEO_WaitVSync();
	}

	slotled_shutdown();                       // the light as slotled_init() found it
	printf("\nBye.\n");
	VIDEO_WaitVSync();
	return 0;
}
