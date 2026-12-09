// sdk/wiifmt's smallest app: reads two of the Wii Menu's files from the SD
// card, where HBC's "Save Wii Menu art" (HOME > HBC) puts them, and prints
// what is in them: the system font's A-button glyph, and the keyboard
// archive's files (ASH0-packed U8) with its first texture.
// make -C sdk/wiifmt/examples/minimal, then send wiifmt_minimal.dol with
// Wiiload. Public domain.

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <malloc.h>
#include <fat.h>
#include <gccore.h>
#include <wiiuse/wpad.h>

#include "wiifmt.h"

// A whole file, 32-byte aligned (GX could read its textures in place), or NULL.
static uint8_t *load(const char *path, size_t *n) {
	FILE *f = fopen(path, "rb");
	uint8_t *d = NULL;
	long len;

	if (!f)
		return NULL;
	fseek(f, 0, SEEK_END);
	len = ftell(f);
	fseek(f, 0, SEEK_SET);
	if (len > 0 && (d = memalign(32, (size_t) len)) && fread(d, 1, (size_t) len, f) != (size_t) len) {
		free(d);
		d = NULL;
	}
	fclose(f);
	*n = (size_t) len;
	return d;
}

static void font(void) {
	size_t n;
	uint8_t *d = load("sd:/wiimenu/font/wbf1.brfna", &n);
	wf_font f;
	int found, glyph, sheet, x, y;

	if (!d || wf_font_open(&f, d, n) != WF_OK) {
		printf("sd:/wiimenu/font/wbf1.brfna: missing or not a font\n");
		free(d);
		return;
	}
	glyph = wf_font_glyph(&f, 0xE042, &found);   // the Wii Remote's A button
	wf_font_cell(&f, glyph, &sheet, &x, &y);
	printf("wbf1.brfna: %u sheets of %ux%u, cells %ux%u\n", f.sheets, f.sheet_w, f.sheet_h, f.cell_w, f.cell_h);
	printf("  U+E042 (A): glyph %d%s, sheet %d at (%d, %d)\n\n", glyph, found ? "" : " (default)", sheet, x, y);
	free(d);
}

static void keyboard(void) {
	size_t n;
	uint8_t *d = load("sd:/wiimenu/keyboard/sofkeybd.ash", &n), *arc = NULL;
	uint32_t size, node = 1;
	long got = WF_E_SHORT;
	int files = 0, shown = 0;
	wf_u8 a;
	wf_u8_entry e;
	wf_tex t;

	if (d && wf_packed(d, n, &size) != WF_RAW && (arc = memalign(32, size)))
		got = wf_unpack(d, n, arc, size);
	if (got < 0 || wf_u8_open(&a, arc, (size_t) got) != WF_OK) {
		printf("sd:/wiimenu/keyboard/sofkeybd.ash: missing or damaged (%ld)\n", got);
	} else {
		while (wf_u8_next(&a, &node, &e) == WF_OK) {
			if (e.is_dir)
				continue;
			++files;
			if (!shown && strstr(e.path, ".tpl") && wf_tpl_get(e.data, e.size, 0, &t) == WF_OK) {
				printf("  %s: %ux%u, format %u\n", e.path, t.w, t.h, t.fmt);
				shown = 1;
			}
		}
		printf("sofkeybd.ash: %ld bytes unpacked, %d files\n", got, files);
	}
	free(arc);
	free(d);
}

int main(void) {
	GXRModeObj *mode;
	void *xfb;
	int i;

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

	printf("wiifmt %s\n\n", WIIFMT_VERSION);
	if (!fatInitDefault()) {
		printf("No SD card.\n");
	} else {
		font();
		keyboard();
	}
	printf("\nHOME or START: leave.\n");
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
		VIDEO_WaitVSync();
	}
	return 0;
}
