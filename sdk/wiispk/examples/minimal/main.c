// sdk/wiispk's smallest app: plays sd:/wiispk.wav, or a tone when there is
// none, on remote 1's speaker. A plays it, HOME leaves. make -C
// sdk/wiispk/examples/minimal, then send wiispk_minimal.dol with Wiiload.
// Public domain.

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <fat.h>
#include <gccore.h>
#include <wiiuse/wpad.h>

#include "wiispk.h"

// One second of 440 Hz at 6 kHz, fading out.
static s16 *tone(u32 *count) {
	s16 *pcm = malloc(WIISPK_ADPCM_RATE * sizeof(s16));
	int i;

	if (!pcm)
		return NULL;
	for (i = 0; i < WIISPK_ADPCM_RATE; ++i)
		pcm[i] = (s16) (20000 * (1 - (float) i / WIISPK_ADPCM_RATE) * sinf(2 * M_PI * 440 * i / WIISPK_ADPCM_RATE));
	*count = WIISPK_ADPCM_RATE;
	return pcm;
}

int main(void) {
	GXRModeObj *mode;
	void *xfb;
	s16 *sound;
	u32 count = 0;

	// A text console on the TV.
	VIDEO_Init();
	mode = VIDEO_GetPreferredMode(NULL);
	VIDEO_Configure(mode);
	xfb = MEM_K0_TO_K1(SYS_AllocateFramebuffer(mode));
	VIDEO_ClearFrameBuffer(mode, xfb, COLOR_BLACK);
	console_init(xfb, 20, 20, mode->fbWidth, mode->xfbHeight, mode->fbWidth * VI_DISPLAY_PIX_SZ);
	VIDEO_SetNextFramebuffer(xfb);
	VIDEO_SetBlack(false);
	VIDEO_Flush();
	VIDEO_WaitVSync();

	WPAD_Init();
	printf("wiispk %s\n\n", WIISPK_VERSION);
	if (wiispk_init() != 0)
		printf("No remote handles in this libogc: nothing will play.\n");
	sound = fatInitDefault() ? wiispk_load_wav("sd:/wiispk.wav", 10, &count) : NULL;
	if (sound) {
		printf("sd:/wiispk.wav: %u samples at 6 kHz.\n", count);
	} else {
		printf("No sd:/wiispk.wav: a 440 Hz tone instead.\n");
		sound = tone(&count);
	}
	printf("Connect remote 1. A: play, HOME: leave.\n\n");

	for (;;) {
		u32 down;

		WPAD_ScanPads();
		down = WPAD_ButtonsDown(0);
		if (down & WPAD_BUTTON_HOME)
			break;
		if (down & WPAD_BUTTON_A)
			printf(wiispk_play(0, sound, count, WIISPK_ADPCM) == 0 ? "Playing.\n" : "Remote 1 is not connected.\n");
		wiispk_update();   // once a frame
		VIDEO_WaitVSync();
	}

	wiispk_shutdown();     // stops the timer, which reads the sound
	free(sound);
	return 0;
}
