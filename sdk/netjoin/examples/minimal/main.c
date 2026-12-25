// sdk/netjoin's smallest app: starts the network, shows each step on the TV,
// and goes back to HBC after 10 s. make -C sdk/netjoin/examples/minimal, then
// `python3 tools/hbc.py run` its DOL. Public domain.

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
#include <gccore.h>
#include <network.h>

#include "netjoin.h"

// A text console on the TV.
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

int main(void) {
	netjoin_report r;
	int step = -1;
	s32 res;

	console();
	printf("netjoin %s: joining the network...\n", NETJOIN_VERSION);
	netjoin_start();
	while ((res = netjoin_status()) == -EBUSY) {
		netjoin_info(&r);
		if (r.step != step)
			printf("%6u ms: step %d, link %d\n", (unsigned) r.ms, r.step, (int) r.link);
		step = r.step;
		usleep(50 * 1000);
	}
	netjoin_info(&r);
	if (res < 0)
		printf("No network: %d after %u ms\n", (int) res, (unsigned) r.ms);
	else
		printf("Up after %u ms, at %u.%u.%u.%u\n", (unsigned) r.ms, (unsigned) (r.ip >> 24),
			   (unsigned) (r.ip >> 16 & 255), (unsigned) (r.ip >> 8 & 255), (unsigned) (r.ip & 255));
	printf("Back to HBC in 10 s.\n");
	sleep(10);
	netjoin_stop();
	return 0;
}
