// sdk/hbc_agent's smallest app: a text console that counts frames while the
// agent answers tools/hbc.py (status, ls/get/put, exit, run). It leaves
// when `hbc.py exit` or `hbc.py run` asks, or on the Reset button (the
// agent's safety tools). make -C sdk/hbc_agent/examples/minimal, then
// python3 tools/hbc.py run sdk/hbc_agent/examples/minimal/agent_minimal.dol.
// GPL v2 or later, like the agent.

#include <stdio.h>
#include <fat.h>
#include <gccore.h>

#include "hbc_agent.h"

int main(void) {
	GXRModeObj *mode;
	void *xfb;
	hbc_agent_config cfg = { .name = "agent_minimal", .app_polls_exit = true };
	unsigned frame = 0;

	VIDEO_Init();
	mode = VIDEO_GetPreferredMode(NULL);
	VIDEO_Configure(mode);
	xfb = MEM_K0_TO_K1(SYS_AllocateFramebuffer(mode));
	console_init(xfb, 20, 20, mode->fbWidth, mode->xfbHeight, mode->fbWidth * VI_DISPLAY_PIX_SZ);
	VIDEO_ClearFrameBuffer(mode, xfb, COLOR_BLACK);
	VIDEO_SetNextFramebuffer(xfb);
	VIDEO_SetBlack(false);
	VIDEO_Flush();
	VIDEO_WaitVSync();

	fatInitDefault();            // mount first: the agent serves what the app mounted
	printf("\n agent_minimal (hbc_agent %d.%d.%d): hbc_agent_init %d\n", HBC_AGENT_VERSION_MAJOR,
		   HBC_AGENT_VERSION_MINOR, HBC_AGENT_VERSION_PATCH, (int) hbc_agent_init(&cfg));
	printf(" hbc.py status, ls, exit or run reach this app; Reset leaves.\n\n");
	while (!hbc_agent_exit_requested()) {
		hbc_agent_alive();       // the hang watchdog: once a frame
		if (++frame % 60 == 0)
			printf("\r frame %u", frame);
		VIDEO_WaitVSync();
	}
	return 0;                    // back to HBC
}
