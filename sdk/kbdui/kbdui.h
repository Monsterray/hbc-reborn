/*
 * kbdui.h - the Wii Menu's software keyboard: its own layouts (sofkeybd.ash,
 * drawn by sdk/lytgx) on the keyboard logic of sdk/kbd. Public domain.
 *
 * The caller contract is the Wii Menu's (ipl::keyboard, see README.md): a
 * setting, a five-state poll and a result.
 *
 *   kbdui_art_load, kbdui_lexicon_load    the files from the SD card (ku_files.c)
 *   kbdui_new                             the layouts opened on the art
 *   kbdui_start                           a setting: the type, the text, the limits
 *   kbdui_update                          each frame: the buttons and the pointer
 *   kbdui_draw                            each frame, in the caller's GX frame
 *   kbdui_state                           HIDDEN .. HIDDEN_AFTER_DISAPPEAR
 *   kbdui_pressed_ok, kbdui_text          the result
 *   kbdui_stop                            back to HIDDEN, for the next start
 *
 * Everything except kbdui_draw and the file loaders is plain C on lytgx's
 * tree (lg_tree.c, lg_anim.c) and sdk/kbd, so it runs on a PC
 * (tests/host/test_kbdui.py).
 */

#ifndef KBDUI_H_INCLUDED
#define KBDUI_H_INCLUDED

#include <stddef.h>
#include <stdint.h>

#include "../kbd/kbd.h"
#include "../lytgx/lytgx.h"

#ifdef __cplusplus
extern "C" {
#endif

#define KBDUI_VERSION "0.1.0"

/* The layouts' plane (fs_VK_*.brlyt's lyt1 size): 608 x 456 units, origin in
 * the middle, y down. The Wii Menu stretches it over the whole picture, 4:3
 * or 16:9 (the recording of 2026-11-27: the key block is 57% of the width in
 * both), so a caller maps its screen onto this plane. */
#define KBDUI_W 608.0f
#define KBDUI_H 456.0f

enum {
	KBDUI_OK = 0,
	KBDUI_E_FILE = -1,         /* the art or the font is missing or damaged */
	KBDUI_E_UNSUPPORTED = -2,  /* the type needs a part that is not built yet */
	KBDUI_E_STATE = -3         /* start while the keyboard is in use */
};

/* ---- The files (ku_files.c, libogc) --------------------------------------- */

/* sofkeybd.ash unpacked into aligned, flushed memory, and the system font. */
typedef struct {
	uint8_t *arc_data, *font_data;
	wf_u8 arc;
	lg_font *font;
	/* Where a caret before code point pos of text pane `pane` stands, as
	 * lg_text_caret gives it: 0, or -1. kbdui_art_load sets it to the
	 * font's; a PC test sets its own. */
	int (*caret)(void *ctx, lg_layout *l, const char *pane, int pos, lg_rect *out);
	void *caret_ctx;
} kbdui_art;

int kbdui_art_load(kbdui_art *a, const char *ash_path, const char *font_path);
void kbdui_art_free(kbdui_art *a);

/* The dictionary of the console's language from dir (the Wii's eZiText
 * archives as "Save Wii Menu art" copies them): the console's region's set
 * first, then the other's. name is the dictionary's ("ENAM"), "" if none
 * was found; lex then predicts from nothing but the learned words. */
typedef struct {
	uint8_t *words_arc, *extra_arc;
	kbd_dict dict;
	kbd_words extra;
	kbd_lexicon lex;
	char name[24];
} kbdui_lexicon;

void kbdui_lexicon_load(kbdui_lexicon *x, const char *dir);
void kbdui_lexicon_free(kbdui_lexicon *x);

/* ---- Types, configs and the setting --------------------------------------- */

/* The Wii Menu's KeyboardType values this library knows. */
typedef enum {
	KBDUI_LETTER,                    /* a letter: Enter types a line feed */
	KBDUI_NORMAL_WITHOUT_LINEFEED,   /* one paragraph: Enter is OK */
	KBDUI_NUMERIC,                   /* digits (the Address Book's Wii number) */
	KBDUI_PIN,                       /* digits, secret (the parental PIN) */
	KBDUI_TYPES
} kbdui_type;

/* The parts, one per layout (README.md). */
enum {
	KBDUI_PART_BG,         /* fs_VK_bg_a */
	KBDUI_PART_TEXTBOX,    /* fs_VK_textBox_a */
	KBDUI_PART_QWERTY,     /* fs_VK_ascii_keytop_a */
	KBDUI_PART_PHONE,      /* fs_VK_cellPhone_a */
	KBDUI_PART_SYMBOLS,    /* fs_signWindow_a */
	KBDUI_PART_STRIP,      /* fs_VK_predictInput_a */
	KBDUI_PART_TOOLBAR,    /* fs_VK_toolbar_a */
	KBDUI_PART_DICT,       /* fs_prdicSelWidw_a: the dictionary dialog (to come) */
	KBDUI_PART_NUMBOX,     /* fs_VK_textBox_b: the number box */
	KBDUI_PARTS
};

/* An animation of a whole part's layout (the appear and disappear lists). */
typedef struct {
	int part;              /* KBDUI_PART_*, -1 ends a list */
	const char *file;      /* the BRLAN: "fs_VK_textBox_a_Fade_IN" */
} kbdui_part_anim;

typedef struct {
	uint32_t parts;        /* bit (1 << KBDUI_PART_*) for each part shown */
	uint32_t boards;       /* bit (1 << kbd_board) for each board that may be used */
	kbd_board first;       /* the board it opens on */
	uint8_t linefeed;      /* Enter types a line feed (kbd.multiline) */
	uint8_t digits;        /* digits only (the initial text too) */
	uint8_t secret;        /* nothing learned; the text shown masked, a '*' a character */
	uint8_t rows;          /* the default row limit, 0 for none */
	uint8_t board_switch;  /* the toolbar's QWERTY / phone pad buttons */
	const char *cancel;    /* the toolbar's cancel button's label ("Back", "Quit") */
	/* What APPEARING and DISAPPEARING play; each state ends when its
	 * animations have. NULL: none, the state lasts one update. */
	const kbdui_part_anim *appear, *disappear;
} kbdui_config;

/* The config of a type, NULL for an unknown one. */
const kbdui_config *kbdui_config_of(kbdui_type t);

typedef struct {
	kbdui_type type;
	const char *initial;           /* UTF-8, NULL for none */
	unsigned limit;                /* characters, 0 for only the buffer's */
	unsigned rows;                 /* lines, 0 for the config's */
	const kbd_lexicon *lexicon;    /* NULL: no prediction */
	kbd_learned *learned;          /* NULL: nothing learned */
	const char *language;          /* the dictionary's name ("ENAM"): the Eng button's label */
} kbdui_setting;

/* ---- The keyboard ----------------------------------------------------------- */

typedef enum {
	KBDUI_HIDDEN,
	KBDUI_APPEARING,
	KBDUI_VISIBLE,
	KBDUI_DISAPPEARING,
	KBDUI_HIDDEN_AFTER_DISAPPEAR
} kbdui_state_t;

/* Buttons pressed this frame (kbdui_input.down). The caller maps its pads. */
enum {
	KBDUI_IN_A = 1 << 0,       /* press the focused button */
	KBDUI_IN_B = 1 << 1,       /* backspace */
	KBDUI_IN_PLUS = 1 << 2,    /* shift; on the phone pad, Abc -> abc -> ABC */
	KBDUI_IN_MINUS = 1 << 3,   /* T9: the next candidate */
	KBDUI_IN_TWO = 1 << 4,     /* prediction on or off */
	KBDUI_IN_UP = 1 << 5,
	KBDUI_IN_DOWN = 1 << 6,
	KBDUI_IN_LEFT = 1 << 7,
	KBDUI_IN_RIGHT = 1 << 8
};

typedef struct {
	uint32_t down;     /* KBDUI_IN_* */
	int pointer;       /* x, y hold the pointer */
	float x, y;        /* in layout units (KBDUI_W x KBDUI_H, origin in the middle, y down) */
} kbdui_input;

/* What an update did (kbdui_update's result, bits). */
enum {
	KBDUI_EV_CHANGED = 1 << 0,   /* the text, the board or the candidates */
	KBDUI_EV_FOCUS = 1 << 1,     /* the focus moved */
	KBDUI_EV_PRESSED = 1 << 2,   /* a button was pressed (a click sound) */
	KBDUI_EV_STATE = 1 << 3      /* the state changed */
};

typedef struct kbdui kbdui;

/* The layouts opened on the art (which stays loaded while ui lives). NULL if
 * a layout is missing or there is no memory. */
kbdui *kbdui_new(const kbdui_art *art);
void kbdui_free(kbdui *ui);

int kbdui_start(kbdui *ui, const kbdui_setting *s, uint32_t now_ms);
/* One frame: the state machine, then (VISIBLE only) the input. */
int kbdui_update(kbdui *ui, const kbdui_input *in, uint32_t now_ms);
/* Closes it as Cancel (or OK when ok): DISAPPEARING. */
void kbdui_close(kbdui *ui, int ok);
void kbdui_stop(kbdui *ui);

kbdui_state_t kbdui_state(const kbdui *ui);
int kbdui_pressed_ok(const kbdui *ui);
const char *kbdui_text(const kbdui *ui);

/* Draws the keyboard (ku_gx.c, libogc): lg_begin(v), then its layouts. The
 * caller puts its own GX state back. Nothing is drawn while HIDDEN. */
void kbdui_draw(kbdui *ui, const lg_view *v);

/* ---- Queries (status reports and tests) ------------------------------------ */

/* The keyboard's state: board, shift, phone mode, symbols page, prediction,
 * text, candidates. */
const kbd *kbdui_kbd(const kbdui *ui);

typedef struct {
	char name[28];     /* the button's pane: "P_key_11", "W_ChngTag_02" */
	float x, y;        /* its centre in layout units */
	char ch[8];        /* the character a key types (UTF-8), "" for others */
} kbdui_focus_info;

/* The focused button: 0, or -1 if there is none. */
int kbdui_focus(kbdui *ui, kbdui_focus_info *out);

/* Animations running now, and finished since kbdui_new. */
void kbdui_anims(const kbdui *ui, int *running, int *done);

/* One step of what kbdui_draw does, as a PC can see it. */
typedef struct {
	const char *part;      /* "toolbar", "qwerty", ... */
	const char *pane;      /* the pane; "(caret)" for the caret */
	int kind;              /* WF_PIC, WF_WND, WF_TXT; -1 for a flat fill */
	int fill;              /* drawn over the whole window (the background) */
	lg_rect r;             /* world rectangle, layout units */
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
