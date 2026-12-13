// sdk/lytgx's smallest app: the Wii Menu's QWERTY board (the layout
// fs_VK_ascii_keytop_a) drawn with GX from the user's own copy of its art,
// with the keys' labels set in code and the D-pad moving a tinted key. HBC's
// HOME > HBC > Save Wii Menu art puts the art in sd:/wiimenu; without it the
// app says so on a text console. HOME or Start leaves. Public domain.

#include <malloc.h>
#include <stdio.h>
#include <stdlib.h>
#include <fat.h>
#include <gccore.h>
#include <wiiuse/wpad.h>

#include "lytgx.h"

#define FIFO_SIZE (256 * 1024)

static u8 fifo[FIFO_SIZE] ATTRIBUTE_ALIGN(32);   // in .bss, so in MEM1, where the GP's FIFO must be
static GXRModeObj *mode;
static void *xfb[2];
static wf_u8 arc;
static lg_layout board;

// The US board's labels, T_key_00 to T_key_49 (41-43 are empty: hidden).
static const char labels[] = "1234567890-qwertyuiopasdfghjkl:zxcvbnm,.=   []'`/@";
// What the layout carries for other languages and never shows on a US Wii.
static const char *const others[] = {
	"N_KeyChange_JP", "N_VK_grid", "N_Gkey_kanaBtn", "N_modeSelect_all", "N_modeSelect_kr", "P_key_HENKAN",
	"N_Bound_ALL", "P_SHIFTMark", "P_CAPSMark",
};

// Animation `anim` held at its last frame: on the whole board (pane NULL), or
// on key pane `pane`, which plays the file's P_key_00 entries (the file keeps
// one set for every letter key).
static void pose(const char *anim, const char *pane) {
	lg_anim *a = pane ? lg_anim_bind_as(&board, &arc, anim, "P_key_00", pane) : lg_anim_bind(&board, &arc, anim, NULL);

	lg_anim_frame(a, lg_anim_frames(a));   // the panes keep the values after the free
	lg_anim_free(a);
}

// A file read whole into memalign(32)'d memory (GX reads textures in place), or NULL.
static uint8_t *read_file(const char *path, size_t *n) {
	FILE *f = fopen(path, "rb");
	uint8_t *d = NULL;
	long len;

	if (!f)
		return NULL;
	if (!fseek(f, 0, SEEK_END) && (len = ftell(f)) > 0 && !fseek(f, 0, SEEK_SET) &&
			(d = memalign(32, (len + 31) & ~31)) && fread(d, 1, len, f) == (size_t) len) {
		*n = len;
	} else {
		free(d);
		d = NULL;
	}
	fclose(f);
	return d;
}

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

// The buttons that went down on any Wii Remote (a Classic Controller's as
// the remote's) or GameCube controller: 'H' leave, '<' '>' '^' 'v' the D-pad.
static int button(void) {
	u32 w = 0, g = 0;
	int i;

	WPAD_ScanPads();
	PAD_ScanPads();
	for (i = 0; i < 4; ++i) {
		w |= WPAD_ButtonsDown(i);
		g |= PAD_ButtonsDown(i);
	}
	if ((w & (WPAD_BUTTON_HOME | WPAD_CLASSIC_BUTTON_HOME)) || (g & PAD_BUTTON_START))
		return 'H';
	if ((w & (WPAD_BUTTON_LEFT | WPAD_CLASSIC_BUTTON_LEFT)) || (g & PAD_BUTTON_LEFT))
		return '<';
	if ((w & (WPAD_BUTTON_RIGHT | WPAD_CLASSIC_BUTTON_RIGHT)) || (g & PAD_BUTTON_RIGHT))
		return '>';
	if ((w & (WPAD_BUTTON_UP | WPAD_CLASSIC_BUTTON_UP)) || (g & PAD_BUTTON_UP))
		return '^';
	if ((w & (WPAD_BUTTON_DOWN | WPAD_CLASSIC_BUTTON_DOWN)) || (g & PAD_BUTTON_DOWN))
		return 'v';
	return 0;
}

static void leave_on_a_button(const char *why) {
	printf("\n%s\n\nPress HOME or Start to leave.\n", why);
	while (button() != 'H')
		VIDEO_WaitVSync();
}

int main(void) {
	uint8_t *raw, *wbf1 = NULL, *arc_data = NULL;
	size_t n = 0, font_size = 0;
	uint32_t size = 0;
	lg_font *font = NULL;
	char name[16], label[2] = { 0 };
	int fb = 0, fb_shown = 0, key = 11, b, i;

	VIDEO_Init();
	WPAD_Init();
	PAD_Init();
	mode = VIDEO_GetPreferredMode(NULL);
	VIDEO_Configure(mode);
	xfb[0] = MEM_K0_TO_K1(SYS_AllocateFramebuffer(mode));
	xfb[1] = MEM_K0_TO_K1(SYS_AllocateFramebuffer(mode));
	VIDEO_SetBlack(false);
	console();
	printf("lytgx %s: the Wii Menu's QWERTY board from sd:/wiimenu\n", LYTGX_VERSION);

	if (!fatInitDefault() || !(raw = read_file("sd:/wiimenu/keyboard/sofkeybd.ash", &n)) ||
			!(wbf1 = read_file("sd:/wiimenu/font/wbf1.brfna", &font_size))) {
		leave_on_a_button("The Wii Menu's keyboard art is not in sd:/wiimenu.\n"
		                  "HBC puts it there: HOME > HBC > Save Wii Menu art.");
		return 0;
	}
	// sofkeybd.ash is ASH0-packed: unpack it into aligned memory, flushed for GX.
	if (wf_packed(raw, n, &size) == WF_RAW) {
		arc_data = raw;
		size = n;
	} else if ((arc_data = memalign(32, (size + 31) & ~31u)) && wf_unpack(raw, n, arc_data, size) > 0) {
		free(raw);
	} else {
		leave_on_a_button("sofkeybd.ash does not unpack.");
		return 0;
	}
	DCFlushRange(arc_data, (size + 31) & ~31u);
	if (wf_u8_open(&arc, arc_data, size) != WF_OK || lg_open(&board, &arc, "fs_VK_ascii_keytop_a", 0) != WF_OK ||
			!(font = lg_font_load(wbf1, font_size))) {
		leave_on_a_button("The art in sd:/wiimenu does not read.");
		return 0;
	}
	lg_set_aspect(&board, lg_console_aspect());   // the TV's shape: 4:3 or 16:9
	for (i = 0; i < (int) (sizeof(others) / sizeof(others[0])); ++i)
		lg_hide(&board, others[i], 1);
	pose("fs_VK_ascii_keytop_a_normal", NULL);   // the plates' rest colours are in the animation, not the layout
	lg_text(&board, "T_USEU_prdc_lang", "Eng");   // the layout's own text is a placeholder ("iiii...")
	for (i = 0; i < 50; ++i) {
		snprintf(name, sizeof(name), "T_key_%02d", i);
		label[0] = labels[i];
		lg_text(&board, name, label);
		snprintf(name, sizeof(name), "P_key_%02d", i);
		if (labels[i] == ' ')
			lg_hide(&board, name, 1);
		else
			pose("fs_VK_ascii_keytop_a_normal", name);
	}

	gx_init();
	while ((b = button()) != 'H') {
		lg_view v = { 0, 0, mode->fbWidth, mode->efbHeight, 1, lg_screen_width(board.aspect), LG_SCREEN_H };
		int was = key;

		// The D-pad moves the focus: across by one, up and down by ten, over the shown keys. The focused
		// key takes its Focus-IN pose, drawn last so it covers its neighbours as it grows.
		do
			key = (key + (b == '<' ? -1 : b == '>' ? 1 : b == '^' ? -10 : b == 'v' ? 10 : 0) + 50) % 50;
		while (labels[key] == ' ');
		if (key != was || !fb_shown) {
			snprintf(name, sizeof(name), "P_key_%02d", was);
			pose("fs_VK_ascii_keytop_a_normal", name);
			snprintf(name, sizeof(name), "P_key_%02d", key);
			pose("fs_VK_ascii_keytop_a_Focus-IN", name);
			lg_draw_last(&board, name);
			fb_shown = 1;
		}

		lg_begin(&v);
		lg_draw(&board, font);
		fb ^= 1;
		GX_CopyDisp(xfb[fb], GX_TRUE);
		GX_DrawDone();
		VIDEO_SetNextFramebuffer(xfb[fb]);
		VIDEO_Flush();
		VIDEO_WaitVSync();
	}
	lg_close(&board);
	lg_font_free(font);
	free(arc_data);
	free(wbf1);
	return 0;
}
