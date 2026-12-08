// sdk/usbguard's smallest app: mounts the SD card and a USB drive through
// usbguard, with usbguard_default_ui on a text console, and lists what each
// holds. A stuck USB drive holds SD access too, so both go through the guard.
// make -C sdk/usbguard/examples/minimal, then send usbguard_minimal.dol with
// Wiiload. Public domain.

#include <stdio.h>
#include <dirent.h>
#include <fat.h>
#include <gccore.h>              // __io_usbstorage
#include <sdcard/wiisd_io.h>     // __io_wiisd
#include <wiiuse/wpad.h>

#include "usbguard.h"

static GXRModeObj *mode;
static void *xfb;

static const char *result(int32_t r) {
	switch (r) {
	case 0: return "mounted";
	case USBGUARD_NO_DRIVE: return "no drive";
	case USBGUARD_NOT_MOUNTED: return "no FAT partition";
	case USBGUARD_STUCK: return "stuck: gave up";
	case USBGUARD_FREED: return "was stuck, now cut off: going on without it";
	case USBGUARD_NO_WORKER: return "out of memory";
	}
	return "error";
}

static void mount(const char *name, const DISC_INTERFACE *iface, const usbguard_opts *o) {
	char root[8];
	struct dirent *e;
	DIR *d;
	int n = 0;
	int32_t r = usbguard_mount(name, iface, o);

	printf("%s: %s (%d)\n", name, result(r), (int) r);
	if (r != 0)
		return;
	snprintf(root, sizeof(root), "%s:/", name);
	if (!(d = opendir(root)))
		return;
	while ((e = readdir(d)) && n++ < 5)
		printf("  %s\n", e->d_name);
	closedir(d);
}

int main(void) {
	usbguard_opts o = USBGUARD_OPTS_INIT;
	bool remotes;

	VIDEO_Init();
	PAD_Init();
	mode = VIDEO_GetPreferredMode(NULL);
	VIDEO_Configure(mode);
	xfb = MEM_K0_TO_K1(SYS_AllocateFramebuffer(mode));
	console_init(xfb, 20, 20, mode->fbWidth, mode->xfbHeight, mode->fbWidth * VI_DISPLAY_PIX_SZ);
	VIDEO_ClearFrameBuffer(mode, xfb, COLOR_BLACK);
	VIDEO_SetNextFramebuffer(xfb);
	VIDEO_SetBlack(false);
	VIDEO_Flush();
	VIDEO_WaitVSync();

	printf("\n\nusbguard %s: AHBPROT %s\n\n", USBGUARD_VERSION,
	       usbguard_ahbprot_open() ? "open, so a stuck drive can be cut off" : "closed");
	o.on_wait = usbguard_default_ui;   // the warning and the GameCube controller's A and B
	mount("sd", &__io_wiisd, &o);
	mount("usb", &__io_usbstorage, &o);

	// Wii Remotes go through IOS: only once nothing is stuck.
	remotes = !usbguard_blocked();
	if (remotes)
		WPAD_Init();
	else
		printf("\nA request is still stuck in IOS: unplug the USB drive.\n");
	printf("\nPress a button to leave.\n");
	for (;;) {
		u32 down = 0;
		int i;

		PAD_ScanPads();
		if (remotes)
			WPAD_ScanPads();
		for (i = 0; i < 4; i++)
			down |= PAD_ButtonsDown(i) | (remotes ? WPAD_ButtonsDown(i) : 0);
		if (down)
			break;
		VIDEO_WaitVSync();
	}
	return 0;
}
