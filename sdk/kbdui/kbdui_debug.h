/*
 * kbdui_debug.h - what kbdui shows a test or a status report, beyond the app
 * API of kbdui.h: the queries, the names for logs, the options' rules, kbd's
 * state, the animations, the strip's line, the text box's window and the
 * draw as a list. HBC's keyboard test and playground and the PC tests
 * (tests/host/test_kbdui.py) read them; an app need not. Public domain.
 */

#ifndef KBDUI_DEBUG_H_INCLUDED
#define KBDUI_DEBUG_H_INCLUDED

#include "kbdui.h"

#ifdef __cplusplus
extern "C" {
#endif

/* What an update did (kbdui_update's result, bits). Apart from kbd's
 * KBD_EV_* values, so the two cannot be mixed up. */
enum {
	KBDUI_EV_CHANGED = 1 << 4,   /* the text, the board or the candidates */
	KBDUI_EV_FOCUS = 1 << 5,     /* the focus moved */
	KBDUI_EV_PRESSED = 1 << 6,   /* a button was pressed */
	KBDUI_EV_STATE = 1 << 7      /* the state changed */
};

/* 0 (taking input), KBDUI_SUSPENDED (drawn) or KBDUI_SUSPENDED_HIDDEN. */
enum { KBDUI_SUSPENDED = 1, KBDUI_SUSPENDED_HIDDEN = 2 };
int kbdui_suspended(const kbdui *ui);

/* The dictionary in use (KBDUI_DICT_*), -1 without dicts. */
int kbdui_dictionary(const kbdui *ui);
/* The hint the box shows now: the setting's while the text is empty, else "". */
const char *kbdui_hint(const kbdui *ui);
/* The options in use since the last start (kbdui_options_effective of the setting's). */
void kbdui_options_get(const kbdui *ui, kbdui_options *out);

/* What kbdui uses of o: each option with no meaning for its base or box
 * cleared, the rules between them applied (dictionary and learn need
 * predict; secret turns predict off; rows 1 turns wrap off; first is a board
 * the field has), cancel never NULL. KBDUI_OK, or KBDUI_E_UNSUPPORTED for a
 * base or a box out of range. */
int kbdui_options_effective(const kbdui_options *o, kbdui_options *out);
/* The preset's options: KBDUI_OK, or KBDUI_E_UNSUPPORTED (out unchanged). */
int kbdui_preset_options(kbdui_preset p, kbdui_options *out);

/* Names for status reports and logs, "" for an unknown value: the preset's
 * ("mii_name"), the Wii Menu KeyboardType it mirrors ("NUMERIC_WITH_SEPERATOR",
 * "" for kbdui's own), a feedback kind's ("type"), a dictionary's eZiText
 * name ("ENAM"). */
const char *kbdui_preset_name(kbdui_preset p);
const char *kbdui_preset_menu(kbdui_preset p);
const char *kbdui_feedback_name(kbdui_fb_kind k);
const char *kbdui_dict_name(int d);

/* A pane's name with its NUL, with room for kbdui's own (NW4R stores 16 bytes). */
#define KBDUI_NAME 28

typedef struct {
	char name[KBDUI_NAME];   /* the button's pane: "P_key_11", "W_ChngTag_02" */
	float x, y;              /* its centre in plane units */
	char ch[8];              /* the character a key types (UTF-8), "" for others */
} kbdui_focus_info;

/* The focused button: 0, or -1 if there is none. */
int kbdui_focus(kbdui *ui, kbdui_focus_info *out);
/* The modal part shown (KBDUI_PART_SYMBOLS, KBDUI_PART_DICT), -1 for none. */
int kbdui_modal(const kbdui *ui);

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
