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
 *   kbdui_dictionary                      the dictionary picked (Eng), for the app to save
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

#define KBDUI_VERSION "0.4.0"

/* The layouts' plane (fs_VK_*.brlyt's lyt1 size): 608 x 456 units, origin in
 * the middle, y down. The Wii Menu stretches it over the whole picture, 4:3
 * or 16:9 (the recording of 2026-11-27: the key block is 57% of the width in
 * both), so a caller maps its screen onto this plane. Everything the API
 * gives or takes is in these units, whatever the aspect: the pointer, the
 * focus's centre, the scene. On a 16:9 console the panes the files flag keep
 * their width on the TV (lytgx's lg_set_aspect: labels, captions, titles,
 * the number box, the toolbar's plates), so in the plane they are 608 / 832
 * as wide as the file has them. */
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
	/* The console's aspect, which decides the Wii Menu's widescreen rule for
	 * every layout (lg_set_aspect) when kbdui_new opens them. kbdui_art_load
	 * reads it from the console's settings (lg_console_aspect); a PC test
	 * sets its own. */
	lg_aspect aspect;
} kbdui_art;

int kbdui_art_load(kbdui_art *a, const char *ash_path, const char *font_path);
void kbdui_art_free(kbdui_art *a);

/* ---- Dictionaries ------------------------------------------------------------ */

/* The dictionaries of the Wii Menu's dictionary dialog (fs_prdicSelWidw_a's
 * P_PRDC_* toggles, the Eng button's window), in the file's order: the US
 * group (N_PRDCkey_US) and the EU group (N_PRDCkey_EU). The value is the byte
 * an app saves for the next keyboard. The Menu keeps a one-byte choice in
 * iplsave.bin's MemoSetting (default 0xFA, system_menu_keyboard.md), but its
 * encoding is not known, so this numbering is kbdui's own. */
typedef enum {
	KBDUI_DICT_US_ENGLISH,     /* P_PRDC_US_US, eZTSystemENAM */
	KBDUI_DICT_US_FRENCH,      /* P_PRDC_US_Fre, FRCA */
	KBDUI_DICT_US_SPANISH,     /* P_PRDC_US_Spa, ESSA */
	KBDUI_DICT_EU_ENGLISH,     /* P_PRDC_EU_UK, ENUK */
	KBDUI_DICT_EU_GERMAN,      /* P_PRDC_EU_Ger, DE */
	KBDUI_DICT_EU_FRENCH,      /* P_PRDC_EU_Fre, FREU */
	KBDUI_DICT_EU_SPANISH,     /* P_PRDC_EU_Spa, ESEU */
	KBDUI_DICT_EU_ITALIAN,     /* P_PRDC_EU_Ita, IT */
	KBDUI_DICT_EU_DUTCH,       /* P_PRDC_EU_Dut, NL */
	KBDUI_DICTS
} kbdui_dict;

/* kbdui_setting.dictionary with no saved choice: the console's language's. */
#define KBDUI_DICT_DEFAULT (-1)

/* The group the dialog offers: the console's region's (the Menu's
 * N_PRDCkey_US or N_PRDCkey_EU). */
typedef enum {
	KBDUI_GROUP_US,
	KBDUI_GROUP_EU
} kbdui_group;

/* What the keyboard predicts from and its dialog offers. */
typedef struct {
	kbdui_group group;
	int first;                            /* KBDUI_DICT_* of the group with no saved choice */
	/* The word sources of each dictionary, NULL for none (no prediction). One
	 * with no word list (lex->dict NULL) predicts only the learned words; its
	 * toggle shows greyed and cannot be picked. */
	const kbd_lexicon *lex[KBDUI_DICTS];
} kbdui_dicts;

/* The dictionary's eZiText name ("ENAM": eZTSystemENAM.zsd), "" for none. */
const char *kbdui_dict_name(int d);

/* The console's region's group of dictionaries from dir (the Wii's eZiText
 * archives as "Save Wii Menu art" copies them, eZTSystem{NA,EU}.arc and
 * eZTNintendo{NA,EU}.arc), each predicting the learned words too. set.first
 * is the console's language's (English where the group has not got it). A
 * dictionary whose word list is missing still has a lexicon, of the learned
 * words only. */
typedef struct {
	uint8_t *words_arc, *extra_arc;   /* the group's two archives, read whole; the lists point into them */
	kbd_dict dict[KBDUI_DICTS];
	kbd_words extra[KBDUI_DICTS];
	kbd_lexicon lex[KBDUI_DICTS];
	kbdui_dicts set;                  /* what kbdui_setting.dicts takes */
} kbdui_lexicon;

void kbdui_lexicon_load(kbdui_lexicon *x, const char *dir, const kbd_learned *learned);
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
	KBDUI_PART_DICT,       /* fs_prdicSelWidw_a: the dictionary dialog */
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
	const kbdui_dicts *dicts;      /* NULL: no prediction, and the Eng button does nothing */
	int dictionary;                /* KBDUI_DICT_* the app saved (kbdui_dictionary), or KBDUI_DICT_DEFAULT */
	kbd_learned *learned;          /* NULL: nothing learned */
} kbdui_setting;

/* ---- The keyboard ----------------------------------------------------------- */

typedef enum {
	KBDUI_HIDDEN,
	KBDUI_APPEARING,
	KBDUI_VISIBLE,
	KBDUI_DISAPPEARING,
	KBDUI_HIDDEN_AFTER_DISAPPEAR
} kbdui_state_t;

/* Buttons pressed this frame (kbdui_input.down) or held down
 * (kbdui_input.held). The caller maps its pads. */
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
	uint32_t down;     /* KBDUI_IN_* that went down this frame */
	int pointer;       /* x, y hold the pointer */
	/* In layout units (KBDUI_W x KBDUI_H, origin in the middle, y down). A
	 * point off the plane counts as no pointer (the focus stays), as the Wii
	 * Menu drops a pointer outside its projection. */
	float x, y;
	/* KBDUI_IN_* held down this frame, those that went down too; 0 when the
	 * caller does not track them. A held on a strip arrow scrolls on, as in
	 * the Wii Menu; nothing else repeats. */
	uint32_t held;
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
/* The dictionary in use (KBDUI_DICT_*), -1 without dicts: the one the user
 * picked in the dialog, OK or Cancel alike, for the app to save and give the
 * next start. */
int kbdui_dictionary(const kbdui *ui);

/* Draws the keyboard (ku_gx.c, libogc): lg_begin(v), then its layouts. v's
 * window is in layout units (KBDUI_W x KBDUI_H for the whole picture); kbdui
 * widens win_w by the aspect's stretch, so a caller's view does not change
 * with it. The caller puts its own GX state back. Nothing is drawn while
 * HIDDEN. */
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

/* The modal part shown (KBDUI_PART_SYMBOLS, KBDUI_PART_DICT), -1 for none. */
int kbdui_modal(const kbdui *ui);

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
