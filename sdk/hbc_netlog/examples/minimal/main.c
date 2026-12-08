// sdk/hbc_netlog's smallest app: prints to the TV and to the PC, shows what
// the log did, and goes back to HBC after 10 s. Run `python3 tools/hbc.py run
// netlog_minimal.dol` on the PC (make -C sdk/hbc_netlog/examples/minimal
// first). Public domain.

#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
#include <gccore.h>

#include "hbc_netlog.h"

// A text console on the TV: stdout goes there before and after
// hbc_netlog_init, and to the PC as well once it is connected.
static void console(void) {
	GXRModeObj *mode;
	void *xfb;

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
}

int main(int argc, char **argv) {
	u32 sent, dropped;
	s32 res, last;

	console();
	printf("hbc_netlog %s: connecting to the PC...\n", HBC_NETLOG_LIB_VERSION);
	res = hbc_netlog_init();
	if (res < 0)
		printf("No log: %d (%s)\n", (int) res,
			   res == -ENOENT ? "HBC named no PC: start this with hbc.py run" : "network or PC");

	printf("Hello from the Wii, argc=%d%s%s\n", argc, argc > 1 ? ", argv[1]=" : "",
		   argc > 1 ? argv[1] : "");
	fprintf(stderr, "stderr reaches the PC too\n");

	hbc_netlog_stats(&sent, &dropped, &last);
	printf("sent=%u dropped=%u last_error=%d\n", (unsigned) sent, (unsigned) dropped, (int) last);
	printf("Back to HBC in 10 s.\n");
	sleep(10);
	return 0;   // exit() closes the log: the PC sees its end
}
