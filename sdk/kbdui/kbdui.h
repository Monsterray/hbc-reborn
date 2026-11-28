/*
 * kbdui.h - the Wii Menu's software keyboard: its own layouts (sofkeybd.ash,
 * drawn by sdk/lytgx) on the keyboard logic of sdk/kbd. Public domain.
 *
 * The caller contract is the Wii Menu's (ipl::keyboard, see README.md): a
 * setting, a five-state poll and a result.
 *
 *   kbdui_art_load, kbdui_lexicon_load    the files from the SD card (ku_files.c)
 *   kbdui_new                             the layouts opened on the art
 *   kbdui_preset_set                      a field's rules the Wii Menu's callers use (a Mii's name, a PIN)
 *   kbdui_start                           a setting: the type, the controls, the text, the hint, the rules, the memo
 *   kbdui_update                          each frame: the buttons and the pointer
 *   kbdui_draw                            each frame, in the caller's GX frame
 *   kbdui_suspend, kbdui_resume           no input (and not drawn) while the app shows a dialog
 *   kbdui_state                           HIDDEN .. HIDDEN_AFTER_DISAPPEAR
 *   kbdui_pressed_ok, kbdui_text          the result
 *   kbdui_memo_get                        the user's keyboard settings, for the app to save
 *   kbdui_feedback_next                   what happened (a key typed, the focus moved), for the app's sounds and rumble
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

#define KBDUI_VERSION "0.7.0"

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
	KBDUI_E_FILE = -1,         /* the art or the font is missing or damaged; a user's file not written */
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
 * group (N_PRDCkey_US) and the EU group (N_PRDCkey_EU). The value is the
 * memo's (kbdui_memo.dictionary) that an app saves for the next keyboard. The
 * Menu keeps a one-byte choice in iplsave.bin's MemoSetting (default 0xFA,
 * system_menu_keyboard.md), but its encoding is not known, so this numbering
 * is kbdui's own. */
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

/* kbdui_memo.dictionary with no saved choice: the console's language's. */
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
	/* The Wii Menu's controls: Right at the end of the text types a space
	 * (the Menu's mbRightWithSpace, set for its letter configs only). */
	uint8_t space_by_right;
	const char *cancel;    /* the toolbar's cancel button's label ("Back", "Quit") */
	/* What APPEARING and DISAPPEARING play; each state ends when its
	 * animations have. NULL: none, the state lasts one update. */
	const kbdui_part_anim *appear, *disappear;
} kbdui_config;

/* The config of a type, NULL for an unknown one. */
const kbdui_config *kbdui_config_of(kbdui_type t);

/* The user's keyboard settings, kept from one keyboard to the next: the Wii
 * Menu's MemoSetting (8 bytes in iplsave.bin: the dictionary, prediction on
 * or off, the symbols page, the board and the phone pad's input mode). The
 * Menu saves it at OK and at Cancel; kbdui does the same (kbdui_memo_get),
 * and the app keeps it where it likes (kbdui_memo_pack) and gives it to the
 * next start. A field changes only what it lets the user change: the number
 * entry changes nothing, a field without prediction leaves the dictionary
 * and prediction as they were, and the dictionary changes only when the user
 * picks another in the dialog (KBDUI_DICT_DEFAULT goes on following the
 * console's language until then). */
typedef struct {
	int dictionary;    /* KBDUI_DICT_*, or KBDUI_DICT_DEFAULT: the console's language's */
	int predict;       /* prediction on (it shows only where there is a dictionary) */
	int page;          /* the symbols window's page, 0 .. KBD_SYMBOL_PAGES - 1 */
	kbd_board board;   /* the board a letter field opens on: KBD_QWERTY or KBD_PHONE */
	int mode;          /* the phone pad's tab, KBD_MODE_* */
} kbdui_memo;

/* A new user's: the console's dictionary, prediction on, the first symbols
 * page ("1/10"), QWERTY, Abc. */
void kbdui_memo_default(kbdui_memo *m);

/* The memo as bytes to store, and back: byte 0 the format's revision, then
 * the dictionary (0xFF for the default), prediction, the page, the board and
 * the mode, and two zeros. Unpack gives the defaults for what it cannot read:
 * 0 when every byte was good, -1 when anything was not (a short or newer
 * blob, a value out of range). Neither touches a file: that is the app's. */
#define KBDUI_MEMO_BYTES 8
void kbdui_memo_pack(const kbdui_memo *m, uint8_t out[KBDUI_MEMO_BYTES]);
int kbdui_memo_unpack(kbdui_memo *m, const uint8_t *in, size_t n);

/* ---- The user's files (ku_user.c, stdio; optional) ------------------------- */

/* What one user keeps from one keyboard to the next, in two files the app
 * names: the learned words (kbd_learned's text form) and the memo's bytes.
 * Give &learned to kbdui_lexicon_load and the setting, &memo to the setting,
 * take kbdui_memo_get into memo after each keyboard, and save when the app
 * is done with the keyboard (or after each one). A file is written only when
 * what it holds changed (a word learned: learned.clock moved; a memo that
 * packs to other bytes than the one loaded), or when it was read from the
 * .part a cut-off save left (kbd_file_read), which the save puts in place.
 * The rest is the load's, for the save. */
typedef struct {
	kbd_learned learned;
	kbdui_memo memo;
	char learned_path[KBD_PATH_MAX], memo_path[KBD_PATH_MAX];
	uint32_t learned_clock;                 /* learned.clock as loaded (or last saved) */
	uint8_t memo_loaded[KBDUI_MEMO_BYTES];  /* the memo as loaded (or last saved), packed */
	int8_t learned_save, memo_save;         /* 1: saved even unchanged; -1: never (the file is kept) */
} kbdui_user;

/* Both files; the defaults (no words, kbdui_memo_default) for what is not
 * there. Without a learned file of the user's own, the words come from
 * learned_from (NULL for none: say, the file an older version shared between
 * users), and the save gives them to the user's file once, learned_from left
 * as it is. A file that is there but cannot be read, and a NULL or too long
 * path, is never written. */
void kbdui_user_load(kbdui_user *u, const char *learned_path, const char *memo_path, const char *learned_from);
/* What changed, to the files: KBDUI_OK, or KBDUI_E_FILE when a write failed
 * (it is tried again at the next save). */
int kbdui_user_save(kbdui_user *u);

/* A field's own rules, narrowing its type's config (kbdui_setting.rules). */
enum {
	KBDUI_RULE_NO_PREDICT = 1 << 0,  /* no prediction: no strip, no dictionary button, nothing learned */
	KBDUI_RULE_NO_LEARN = 1 << 1,    /* predicts, but learns no words (an address, a name) */
	KBDUI_RULE_SECRET = 1 << 2       /* the text shown masked, and NO_PREDICT's rule (a password) */
};

/* What the Wii Remote's buttons do (kbdui_setting.controls; README.md's
 * Controls has the whole table). A dialog (the dictionary dialog) takes the
 * D-pad, A and B (its cancel) the same way under both. */
typedef enum {
	/* kbdui's own: the D-pad moves the focus, B is backspace, + shift (on the
	 * phone pad Abc -> abc -> ABC), - the next T9 word, 2 prediction. */
	KBDUI_CONTROLS_KBDUI,
	/* The Wii Menu's: the D-pad moves the caret (Right at a letter's end types
	 * a space), - is backspace, both repeating while held; B held is Shift on
	 * QWERTY, and B on a phone key goes back through its letters. The pointer
	 * alone moves the focus; + and 2 do nothing. While the symbols window is
	 * open the text takes no button (the Menu feeds it only with no window
	 * open): the D-pad moves the focus in the window, as in a dialog. */
	KBDUI_CONTROLS_MENU
} kbdui_controls;

typedef struct {
	kbdui_type type;
	kbdui_controls controls;       /* 0: kbdui's own */
	const char *initial;           /* UTF-8, NULL for none */
	/* Shown greyed in the box while the text is empty (the Wii Menu's title
	 * text: the parental PIN's "no PIN" line), UTF-8, NULL for none; copied
	 * at start, cut to 127 bytes. */
	const char *hint;
	unsigned limit;                /* characters, 0 for only the buffer's */
	unsigned rows;                 /* lines, 0 for the config's */
	/* The boards the field allows (bit 1 << kbd_board), within its type's; 0
	 * for all the type has. A field of one letter board (an address: QWERTY
	 * and its symbols) has no board switch; a board not allowed has no button. */
	uint32_t boards;
	uint32_t rules;                /* KBDUI_RULE_* */
	const kbdui_dicts *dicts;      /* NULL: no prediction, and the Eng button does nothing */
	const kbdui_memo *memo;        /* the one the app saved (kbdui_memo_get), NULL for the defaults */
	kbd_learned *learned;          /* NULL: nothing learned; it must live while the keyboard does */
} kbdui_setting;

/* Ready rules for the fields the Wii Menu's own callers have. kbdui_preset
 * sets a setting's type, limit, rows, boards and rules and leaves the rest
 * (the text, the hint, the dictionaries, the memo, the learned words). */
typedef enum {
	KBDUI_PRESET_TEXT,         /* one paragraph, every board, prediction: NORMAL_WITHOUT_LINEFEED */
	KBDUI_PRESET_MII_NAME,     /* a Mii's name or its creator's: 10 characters, one line, no prediction */
	KBDUI_PRESET_WII_NUMBER,   /* the Address Book's Wii number: NUMERIC, 16 digits */
	KBDUI_PRESET_PIN,          /* the parental PIN: PIN (secret), 4 digits, one row */
	KBDUI_PRESETS
} kbdui_preset;

/* 0, or -1 for an unknown preset (s unchanged). */
int kbdui_preset_set(kbdui_setting *s, kbdui_preset p);
/* The preset's name for status reports and logs ("mii_name"), "" for an unknown one. */
const char *kbdui_preset_name(kbdui_preset p);

/* ---- The keyboard ----------------------------------------------------------- */

typedef enum {
	KBDUI_HIDDEN,
	KBDUI_APPEARING,
	KBDUI_VISIBLE,
	KBDUI_DISAPPEARING,
	KBDUI_HIDDEN_AFTER_DISAPPEAR
} kbdui_state_t;

/* Buttons pressed this frame (kbdui_input.down) or held down
 * (kbdui_input.held). The caller maps its pads. What each does, under
 * kbdui's controls / the Wii Menu's (kbdui_setting.controls): */
enum {
	KBDUI_IN_A = 1 << 0,       /* press the focused button / the same */
	KBDUI_IN_B = 1 << 1,       /* backspace / held: Shift on QWERTY; on a phone key, its letters backward */
	KBDUI_IN_PLUS = 1 << 2,    /* shift; on the phone pad, Abc -> abc -> ABC / nothing */
	KBDUI_IN_MINUS = 1 << 3,   /* T9: the next candidate / backspace */
	KBDUI_IN_TWO = 1 << 4,     /* prediction on or off / nothing */
	KBDUI_IN_UP = 1 << 5,      /* the D-pad: the focus / the caret (Up, Down: a line) */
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
	 * the Wii Menu. Under the Menu's controls the D-pad and - repeat (after
	 * 29 frames, then every 9) and B held is Shift. A button counts as held
	 * only after it went down while the keyboard took input, and not across
	 * a dialog's opening or closing. */
	uint32_t held;
} kbdui_input;

/* What an update did (kbdui_update's result, bits). For sounds and rumble,
 * the feedback below says what happened, one event at a time. */
enum {
	KBDUI_EV_CHANGED = 1 << 0,   /* the text, the board or the candidates */
	KBDUI_EV_FOCUS = 1 << 1,     /* the focus moved */
	KBDUI_EV_PRESSED = 1 << 2,   /* a button was pressed */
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
/* Closes it as Cancel (or OK when ok): DISAPPEARING. The memo is taken now,
 * as the user leaves it (kbdui_memo_get). */
void kbdui_close(kbdui *ui, int ok);
void kbdui_stop(kbdui *ui);

/* While the app shows something of its own over the keyboard (a dialog, the
 * HOME menu): the Wii Menu's deactivate and sendRelease. The keyboard takes
 * no input, what was pointed or pressed goes back to rest, and with hidden
 * it is not drawn either; the text, the caret, the board, the page, the
 * dictionary and the strip stay as they are, and the state machine and the
 * animations go on. Resume takes input again and points the focus again;
 * the first update with the pointer on the picture gives the focus to what
 * it points at, moved or not (the Menu's sendRelease sends no point, so its
 * next frame's point is a new one). Only while APPEARING or
 * VISIBLE; a start, a close and a stop end it. */
void kbdui_suspend(kbdui *ui, int hidden);
void kbdui_resume(kbdui *ui);
/* 0 (taking input), KBDUI_SUSPENDED (drawn) or KBDUI_SUSPENDED_HIDDEN. */
enum { KBDUI_SUSPENDED = 1, KBDUI_SUSPENDED_HIDDEN = 2 };
int kbdui_suspended(const kbdui *ui);

kbdui_state_t kbdui_state(const kbdui *ui);
int kbdui_pressed_ok(const kbdui *ui);
const char *kbdui_text(const kbdui *ui);
/* The dictionary in use (KBDUI_DICT_*), -1 without dicts. */
int kbdui_dictionary(const kbdui *ui);
/* The memo to save: the start's, and from the last OK or Cancel what the
 * field let the user change. The app gives it to the next start. */
void kbdui_memo_get(const kbdui *ui, kbdui_memo *out);
/* The hint the box shows now: the setting's while the text is empty, else "". */
const char *kbdui_hint(const kbdui *ui);

/* ---- Feedback: what happened, for the app's sounds and rumble ---------------- */

/* The Wii Menu's keyboard reports each thing the user does to one observer
 * (textinput::EventObserver::onSE), and the Menu's own observer picks the
 * sound and rumbles the Wii Remote (ipl::keyboard::EventObserver::onSE).
 * kbdui plays nothing: it queues the same events, and the app drains them
 * after each kbdui_start, kbdui_update and kbdui_close and plays what it
 * likes. README.md's Feedback has the Menu's sound for each. */
typedef enum {
	KBDUI_FB_OPEN,           /* kbdui_start */
	KBDUI_FB_FOCUS,          /* the focus moved to a button; arg 1 by the pointer, 0 by the D-pad */
	KBDUI_FB_TYPE,           /* the text took a character, a line feed or a phone key's next letter */
	KBDUI_FB_DELETE,         /* a backspace deleted */
	KBDUI_FB_REFUSED,        /* nothing happened; arg KBDUI_REFUSED_* */
	KBDUI_FB_CARET,          /* the caret moved */
	KBDUI_FB_CARET_EDGE,     /* the caret was asked to move and could not */
	KBDUI_FB_SHIFT,          /* Shift or Caps on or off; arg the QWERTY layer now (KBD_LAYER_*, 0 off) */
	KBDUI_FB_MODE,           /* the phone pad's tab; arg KBD_MODE_* */
	KBDUI_FB_BOARD,          /* QWERTY and the phone pad switched; arg the kbd_board now */
	KBDUI_FB_WINDOW_OPEN,    /* the symbols window or the dictionary dialog opens; arg its KBDUI_PART_* */
	KBDUI_FB_WINDOW_CLOSE,   /* it closes with nothing picked; arg its KBDUI_PART_* */
	KBDUI_FB_PAGE,           /* the symbols window's page; arg the page now */
	KBDUI_FB_SCROLL,         /* the candidate strip scrolls a page; arg -1 left, 1 right */
	KBDUI_FB_WORD,           /* a candidate taken (picked, or T9's next) */
	KBDUI_FB_PREDICT,        /* prediction on or off; arg 1 on */
	KBDUI_FB_DICT,           /* a dictionary picked in its dialog, which closes; arg KBDUI_DICT_* in use */
	KBDUI_FB_OK,             /* closing as OK (kbdui_close too) */
	KBDUI_FB_CANCEL,         /* closing as Cancel (kbdui_close too) */
	KBDUI_FB_KINDS
} kbdui_fb_kind;

/* KBDUI_FB_REFUSED's arg: what was refused. */
enum {
	KBDUI_REFUSED_DELETE,    /* a backspace with nothing before the caret */
	KBDUI_REFUSED_INPUT      /* a key the text did not take: the limit, the row limit, a non-digit in a number */
};

typedef struct {
	kbdui_fb_kind kind;
	int arg;                 /* per kind, above; 0 where it says nothing */
} kbdui_feedback;

/* The events wait in a queue this long; when it is full the oldest go. One
 * update makes a few at most, so an app that drains it each frame loses none. */
#define KBDUI_FEEDBACK_MAX 16

/* The oldest event waiting, taken out: 1, or 0 when none waits. A start
 * empties the queue before its OPEN. */
int kbdui_feedback_next(kbdui *ui, kbdui_feedback *out);
/* The kind's name for status reports and logs ("type"), "" for an unknown one. */
const char *kbdui_feedback_name(kbdui_fb_kind k);
/* 1 when the Wii Menu rumbles the Wii Remote for this event: the focus
 * coming to a button (Manager::doRumble, on SE_SELECT), and nothing else. */
int kbdui_feedback_rumbles(const kbdui_feedback *fb);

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
