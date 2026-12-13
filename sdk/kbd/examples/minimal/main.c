// sdk/kbd's smallest app: the keyboard core on a text console, with no art
// and no dictionary. The D-pad moves over the US QWERTY board, A presses the
// key, OK ends the text and starts a new one. Words typed are learned in
// memory, and their completions show as candidates. Wii Remote (a Classic
// Controller on it too) or GameCube controller. Public domain.

#include <stdio.h>
#include <gccore.h>
#include <ogc/lwp_watchdog.h>
#include <wiiuse/wpad.h>

#include "kbd.h"

// The board as rows of kbd_board_keys(KBD_QWERTY) indices (T_key_41-43 are
// empty), then a row of actions: Shift, Caps, Space, Back and Enter are not
// keys of the board but kbd_do actions.
#define ROWS 6
static const int row_first[ROWS] = { 0, 11, 21, 31, 44, -1 };
static const int row_len[ROWS] = { 11, 10, 10, 10, 6, 5 };
static const struct {
	const char *name;
	kbd_action act;
} actions[5] = {
	{ "Shift", KBD_SHIFT }, { "Caps", KBD_CAPS }, { "Space", KBD_SPACE }, { "Back", KBD_BACKSPACE },
	{ "OK", KBD_ACCEPT }
};

static kbd_learned learned;   // large (256 words): not on the stack
static kbd_lexicon lex;       // the learned words only
static char text[128], last[128];
static kbd k;
static int row = 1, col;

static uint32_t now_ms(void) {
	return (uint32_t) ticks_to_millisecs(gettime());
}

static void start(void) {
	kbd_init(&k, text, sizeof(text), &(kbd_field) { .lex = &lex, .learned = &learned });
}

static void draw(void) {
	char label[8];
	int r, c, i;

	printf("\x1b[2J\x1b[2;0H kbd %s: the keyboard core on a text console\n\n", KBD_VERSION);
	printf(" Text:  %.*s|%s\n", (int) k.text.cursor, k.text.buf, k.text.buf + k.text.cursor);
	printf(" Words:");
	for (i = 0; i < k.cands; ++i)
		printf(" %s", k.cand[i].word);
	printf("\n\n");
	for (r = 0; r < ROWS; ++r) {
		printf("  ");
		for (c = 0; c < row_len[r]; ++c) {
			const char *name = label;

			if (row_first[r] >= 0)
				kbd_key_label(&k, KBD_QWERTY, row_first[r] + c, label, sizeof(label));
			else
				name = actions[c].name;
			printf(r == row && c == col ? "[%s]" : " %s ", name);
		}
		printf("\n\n");
	}
	printf(" Shift %s, Caps %s\n\n", k.shift ? "on" : "off", k.caps ? "on" : "off");
	printf(" D-pad: move  A: press  B: back  +/R: Shift  -/L: take the first word\n");
	printf(" HOME/Start: leave\n\n");
	if (last[0])
		printf(" Last text: %s\n", last);
}

// Key (row, col) pressed.
static void press(void) {
	int ev = row_first[row] >= 0 ? kbd_press(&k, row_first[row] + col, now_ms()) : kbd_do(&k, actions[col].act);

	if (ev == KBD_EV_OK) {   // the text is done (its last word learned): keep it, start a new one
		snprintf(last, sizeof(last), "%s", text);
		start();
	}
}

// The focus a row up or down (the column held to the row), or a key across,
// round at the edges.
static void move(int dr, int dc) {
	row = (row + dr + ROWS) % ROWS;
	if (col >= row_len[row])
		col = row_len[row] - 1;
	col = (col + dc + row_len[row]) % row_len[row];
}

int main(void) {
	GXRModeObj *mode;
	void *xfb;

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

	kbd_learned_init(&learned);
	lex.learned = &learned;
	start();
	draw();
	for (;;) {
		u32 wii = 0, gc = 0;
		int i;

		WPAD_ScanPads();
		PAD_ScanPads();
		for (i = 0; i < 4; ++i) {
			wii |= WPAD_ButtonsDown(i);
			gc |= PAD_ButtonsDown(i);
		}
#define DOWN(remote, classic, pad) ((wii & ((remote) | (classic))) || (gc & (pad)))
		if (DOWN(WPAD_BUTTON_HOME, WPAD_CLASSIC_BUTTON_HOME, PAD_BUTTON_START))
			break;
		if (DOWN(WPAD_BUTTON_UP, WPAD_CLASSIC_BUTTON_UP, PAD_BUTTON_UP))
			move(-1, 0);
		if (DOWN(WPAD_BUTTON_DOWN, WPAD_CLASSIC_BUTTON_DOWN, PAD_BUTTON_DOWN))
			move(1, 0);
		if (DOWN(WPAD_BUTTON_LEFT, WPAD_CLASSIC_BUTTON_LEFT, PAD_BUTTON_LEFT))
			move(0, -1);
		if (DOWN(WPAD_BUTTON_RIGHT, WPAD_CLASSIC_BUTTON_RIGHT, PAD_BUTTON_RIGHT))
			move(0, 1);
		if (DOWN(WPAD_BUTTON_A, WPAD_CLASSIC_BUTTON_A, PAD_BUTTON_A))
			press();
		if (DOWN(WPAD_BUTTON_B, WPAD_CLASSIC_BUTTON_B, PAD_BUTTON_B))
			kbd_do(&k, KBD_BACKSPACE);
		if (DOWN(WPAD_BUTTON_PLUS, WPAD_CLASSIC_BUTTON_PLUS, PAD_TRIGGER_R))
			kbd_do(&k, KBD_SHIFT);
		if (DOWN(WPAD_BUTTON_MINUS, WPAD_CLASSIC_BUTTON_MINUS, PAD_TRIGGER_L))
			kbd_pick(&k, 0);
		if (wii || gc)   // every change follows a button
			draw();
		VIDEO_WaitVSync();
	}
	return 0;
}
