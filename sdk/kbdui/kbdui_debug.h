/*
 * kbdui_debug.h - what kbdui shows a test or a status report, beyond the app
 * API of kbdui.h: kbd's state, the animations, the strip's line, the text
 * box's window and the draw as a list. HBC's keyboard test and playground
 * and the PC tests (tests/host/test_kbdui.py) read them; an app need not.
 * Public domain.
 */

#ifndef KBDUI_DEBUG_H_INCLUDED
#define KBDUI_DEBUG_H_INCLUDED

#include "kbdui.h"

#ifdef __cplusplus
extern "C" {
#endif

/* The keyboard's state: board, shift, phone mode, symbols page, prediction,
 * text, candidates. */
const kbd *kbdui_kbd(const kbdui *ui);

/* Animations running now, and finished since kbdui_new. */
void kbdui_anims(const kbdui *ui, int *running, int *done);

/* The candidate strip's line (candidate numbers, kbd.cand's). */
typedef struct {
	int count;         /* the candidates */
	int first;         /* the first on the line at rest; a scroll moves it when it ends */
	int last;          /* the last on the line, in part; -1 for none */
	int whole;         /* the last whole one; -1 for none */
	int left, right;   /* the arrows shown: there is more that way */
	int scrolling;     /* a scroll between pages runs (15 frames) */
	float offset;      /* the scroll's offset in the text area's units, 0 at rest */
} kbdui_strip_info;

/* 0, or -1 when the type shows no strip or the keyboard is hidden. */
int kbdui_strip(const kbdui *ui, kbdui_strip_info *out);

/* The text box's window on its rows (README.md's The text box). */
typedef struct {
	int rows;          /* the rows the text lays out in; 0 when the box cannot measure them (no advance) */
	int held;          /* the rows the box shows at once (2), 0 without rows */
	int first;         /* the first row drawn into the box (the one at its top, or partly above it) */
	int caret_row;     /* the caret's row */
	float scroll;      /* the window's top below the first row's, in the text pane's units (37 a row) */
	int scrolling;     /* a scroll runs (15 frames): toward the caret, or a row by an arrow */
	int up, down;      /* rows lie above / below the window, at rest: the up and down arrows shown */
} kbdui_textbox_info;

/* 0, or -1 when the type shows no normal text box or the keyboard is hidden. */
int kbdui_textbox(const kbdui *ui, kbdui_textbox_info *out);

/* One step of what kbdui_draw does, as a PC can see it. */
typedef struct {
	const char *part;      /* "toolbar", "qwerty", ... */
	const char *pane;      /* the pane; "(caret)" for the caret */
	int kind;              /* WF_PIC, WF_WND, WF_TXT; -1 for a flat fill */
	int fill;              /* drawn over the whole window (the background) */
	lg_rect r;             /* where it is drawn, in layout units (the plane, as the pointer) */
	lg_rect clip;          /* where it can show (lg_clip within the picture), in the plane */
	float alpha;           /* 0..1, with every parent's */
	uint32_t vtx;          /* the top-left vertex colour (RGBA), with the animation's */
	uint32_t tint;         /* lg_tint, 0 for none; the fill's colour */
	int16_t white[4];      /* the material's white (c1) with the animation's, -1 if none */
	char text[96];         /* a text pane's text as drawn (UTF-8, cut short) */
} kbdui_scene_item;

/* Calls fn for each step of the frame in drawing order (the panes of each
 * layout as lg_draw visits them). Returns the count. */
int kbdui_scene(kbdui *ui, void (*fn)(void *ctx, const kbdui_scene_item *it), void *ctx);

#ifdef __cplusplus
}
#endif

#endif
