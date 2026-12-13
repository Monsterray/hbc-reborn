/*
 * kbdui.h - the Wii Menu's software keyboard for homebrew. Public domain.
 *
 * Start with kbdui_app.h: the keyboard in an app in five calls (open,
 * setting, start, frame, close), with examples/minimal as a whole app.
 * This header is everything underneath, for an app with its own input,
 * files or drawing. README.md has a quick start and the reference.
 *
 * Read it top-down: the keyboard's life (new, start, update, draw, state,
 * the result, close), its settings and presets, the feedback for sounds and
 * rumble, loading the art, dictionaries and the user's files, and last the
 * advanced parts. kbdui_debug.h has what tests and status reports read.
 *
 * Threads: nothing locks. Call every function for a keyboard, and draw it,
 * from one thread (lytgx's rule too).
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

#define KBDUI_VERSION "0.29.3"

typedef struct kbdui kbdui;
typedef struct kbdui_setting kbdui_setting;   /* what to open (Settings and presets) */
typedef struct kbdui_art kbdui_art;     /* the art and fonts (kbdui_art_load; defined at the end) */
typedef struct kbdui_input kbdui_input;  /* a frame's buttons and pointer (defined at the end) */
typedef struct kbdui_dicts kbdui_dicts;  /* the dictionaries (kbdui_lexicon.set) */

enum {
	KBDUI_OK = 0,
	KBDUI_E_FILE = -1,         /* the art or the font is missing or damaged; a user's file not written */
	KBDUI_E_UNSUPPORTED = -2,  /* a base, box or preset out of range, or a layout the options need is missing */
	KBDUI_E_STATE = -3         /* start while the keyboard is in use */
};

/* The layouts' plane: 608 x 456 units, origin in the middle, y down,
 * stretched over the whole picture at 4:3 and 16:9 alike. The pointer, the
 * draw's window and every position the API gives are in these units. */
#define KBDUI_W 608.0f
#define KBDUI_H 456.0f

/* ---- The keyboard's life ---------------------------------------------------- */

/* The layouts opened on the art (which stays loaded while ui lives). NULL if
 * a layout is missing or there is no memory. */
kbdui *kbdui_new(const kbdui_art *art);
/* Stops its animations, closes the layouts and frees ui (not the art, which
 * the app frees after: kbdui_art_free). NULL is fine. */
void kbdui_free(kbdui *ui);

/* Opens a keyboard (APPEARING): KBDUI_OK, KBDUI_E_STATE while one is up,
 * or KBDUI_E_UNSUPPORTED. now_ms is the app's clock in milliseconds. */
int kbdui_start(kbdui *ui, const kbdui_setting *s, uint32_t now_ms);
/* One frame: the state machine, then (VISIBLE only) the input. Returns what
 * changed as bits (kbdui_debug.h's KBDUI_EV_*); an app reads the feedback. */
int kbdui_update(kbdui *ui, const kbdui_input *in, uint32_t now_ms);
/* Draws it inside the app's GX frame (libogc): lg_begin(v), then the
 * layouts. v's window is in plane units (KBDUI_W x KBDUI_H for the whole
 * picture). The caller puts its own GX state back. */
void kbdui_draw(kbdui *ui, const lg_view *v);

/* APPEARING and DISAPPEARING take 500 ms each and take no input. The result
 * is ready at HIDDEN_AFTER_DISAPPEAR; the next start may follow at once. */
typedef enum {
	KBDUI_HIDDEN,
	KBDUI_APPEARING,
	KBDUI_VISIBLE,
	KBDUI_DISAPPEARING,
	KBDUI_HIDDEN_AFTER_DISAPPEAR
} kbdui_state_t;

/* Where the keyboard is in that cycle; KBDUI_HIDDEN after kbdui_new and
 * kbdui_stop. */
kbdui_state_t kbdui_state(const kbdui *ui);
/* The result: 1 when the user pressed OK, and the text (UTF-8, NUL-ended).
 * The text points into ui: it is the live text while the user types, and
 * stays until the next kbdui_start or kbdui_free; copy it to keep it. */
int kbdui_pressed_ok(const kbdui *ui);
const char *kbdui_text(const kbdui *ui);

/* Closes it as Cancel (or OK when ok), as the toolbar does: DISAPPEARING. */
void kbdui_close(kbdui *ui, int ok);
/* Hides it at once, no animation: HIDDEN. */
void kbdui_stop(kbdui *ui);

/* While the app shows something over the keyboard (a dialog, the HOME
 * menu): no input, what was pointed or pressed goes back to rest, and with
 * hidden it is not drawn. The text and the animations go on. Only while
 * APPEARING or VISIBLE; a start, a close and a stop end it. */
void kbdui_suspend(kbdui *ui, int hidden);
void kbdui_resume(kbdui *ui);

/* ---- Settings and presets --------------------------------------------------- */

/* Ready-made options: one for each of the Wii Menu's 14 keyboard configs
 * (named after its KeyboardType), and a few of kbdui's own. A Menu preset
 * carries only the limits its config sets: set the field's own limit and
 * rows. */
typedef enum {
	KBDUI_PRESET_DEFAULT,           /* every board, line feed, prediction, the symbols */
	KBDUI_PRESET_LETTER,            /* a Message Board letter: DEFAULT on its paper, 256 / 16, "Back" */
	KBDUI_PRESET_PHOTO_LETTER,      /* the same on the photo letter */
	KBDUI_PRESET_NUMERIC,           /* the number pad in the big box (a port, a PIN) */
	KBDUI_PRESET_NORMAL,            /* both boards; no line feed, strip or symbols */
	KBDUI_PRESET_NORMAL_SIGN,       /* NORMAL with the symbols */
	KBDUI_PRESET_BIG,               /* NORMAL in the big box (the console's nickname) */
	KBDUI_PRESET_ONLY_QWERTY,       /* QWERTY alone (an e-mail address, a key) */
	KBDUI_PRESET_ONLY_QWERTY_BIG,   /* the same in the big box */
	KBDUI_PRESET_NUMERIC_DOT,       /* the number pad with '.' (an IP address) */
	KBDUI_PRESET_NUMERIC_DOT_BIG,   /* the same */
	KBDUI_PRESET_BIG_SIGN,          /* BIG with the symbols */
	KBDUI_PRESET_WII_NUMBER,        /* the number pad, the big box split in four (a Wii Number: give 16 / 2) */
	KBDUI_PRESET_PREDICT,           /* DEFAULT without line feed */
	/* kbdui's own */
	KBDUI_PRESET_MII_NAME,          /* NORMAL_SIGN, 10 characters, 1 row */
	KBDUI_PRESET_PIN,               /* NUMERIC, 4 digits, 1 row, secret */
	KBDUI_PRESETS
} kbdui_preset;

typedef enum {
	KBDUI_BASE_TEXT,     /* QWERTY and the phone pad, the symbols, the prediction strip, the dictionaries */
	KBDUI_BASE_NUMBER,   /* the number pad: digits, backspace, and '.' with dot */
	KBDUI_BASES
} kbdui_base;

/* The box the text is typed in. */
typedef enum {
	KBDUI_BOX_NORMAL,        /* two lines */
	KBDUI_BOX_BIG,           /* one big line (every number field) */
	KBDUI_BOX_LETTER,        /* the Message Board's memo paper, in the letter font */
	KBDUI_BOX_PHOTO_LETTER,  /* its photo letter; art without these layouts draws the normal box */
	KBDUI_BOXES
} kbdui_box;

/* kbdui_options.first: the board the user left last (the memo's). */
#define KBDUI_FIRST_SAVED (-1)

/* What a keyboard shows and does. Each option is independent; one with no
 * meaning for the base or the box is ignored. Start from a preset and change
 * any (README.md's Options). */
typedef struct {
	kbdui_base base;
	kbdui_box box;
	int first;                /* TEXT: KBD_QWERTY, KBD_PHONE or KBDUI_FIRST_SAVED */
	uint8_t board_switch;     /* TEXT: the toolbar's QWERTY / phone pad switch */
	uint8_t linefeed;         /* TEXT: the Enter keys; 0 hides them */
	uint8_t predict;          /* TEXT: the prediction strip */
	uint8_t dictionary;       /* TEXT, with predict: the Eng buttons (the dictionary dialog) */
	uint8_t symbols;          /* TEXT: the More buttons (the symbols window) */
	uint8_t learn;            /* TEXT, with predict: the words typed are learned (0: an address, a name) */
	uint8_t dot;              /* NUMBER: a '.' key */
	uint8_t separators;       /* BIG box: three bars that split it in four */
	uint8_t wrap;             /* word wrap in the normal box (rows 1 turns it off) */
	uint8_t space_by_right;   /* the Menu's controls: Right at the end of the text types a space */
	uint8_t repeat_typing;    /* kbdui's own: A held repeats every key that types, not just Backspace and Space */
	/* kbdui's own: a key typed into a full field (limit or rows) is refused.
	 * 0, the Menu's rule: it goes in and the text's end is cut back. */
	uint8_t refuse_past_limit;
	uint8_t secret;           /* a '*' for each character; nothing predicted or learned */
	const char *cancel;       /* the toolbar's cancel caption, NULL: "Quit"; copied at start (63 bytes) */
	unsigned limit;           /* characters, 0 for only the buffer's (512 bytes) */
	unsigned rows;            /* rows as the text box lays them out, 0 for none */
} kbdui_options;

/* What the Wii Remote's buttons do (README.md's Controls). The pointer and A
 * are the same under both. */
typedef enum {
	KBDUI_CONTROLS_KBDUI,   /* the D-pad moves the focus, B backspace, + Shift, - the next T9 word, 2 prediction */
	KBDUI_CONTROLS_MENU     /* the Menu's: the D-pad moves the caret, - backspace, B held Shift */
} kbdui_controls;

/* The user's keyboard settings, kept from one keyboard to the next (the
 * Menu's MemoSetting). A field changes only what it lets the user change. */
typedef struct {
	int dictionary;    /* KBDUI_DICT_*, or KBDUI_DICT_DEFAULT: the console's language's */
	int predict;       /* prediction on (it shows only where there is a dictionary) */
	int page;          /* the symbols window's page, 0 .. KBD_SYMBOL_PAGES - 1 */
	kbd_board board;   /* the board a letter field opens on: KBD_QWERTY or KBD_PHONE */
	int mode;          /* the phone pad's tab, KBD_MODE_* */
} kbdui_memo;

#define KBDUI_MEMO_BYTES 8   /* the memo packed (kbdui_memo_pack) */

/* The memo to save after a keyboard: what the user left at OK or Cancel. */
void kbdui_memo_get(const kbdui *ui, kbdui_memo *out);

/* A keyboard to start. kbdui_app_setting fills it with the app's words and
 * memo; zeroed, it predicts and learns nothing. */
struct kbdui_setting {
	kbdui_options opt;             /* a preset's (kbdui_preset_set), then any changed */
	kbdui_controls controls;       /* 0: kbdui's own */
	const char *initial;           /* UTF-8, NULL for none */
	const char *hint;              /* greyed in the box while the text is empty; copied at start (127 bytes) */
	const kbdui_dicts *dicts;      /* NULL: no prediction */
	const kbdui_memo *memo;        /* the one kbdui_memo_get gave last, NULL for the defaults */
	kbd_learned *learned;          /* NULL: nothing learned (a password); must live while the keyboard does */
};

/* s->opt = the preset's options; the rest of s is left. KBDUI_OK, or
 * KBDUI_E_UNSUPPORTED for an unknown preset (s unchanged). */
int kbdui_preset_set(kbdui_setting *s, kbdui_preset p);

/* ---- Feedback: what happened, for the app's sounds and rumble --------------- */

/* kbdui plays nothing: it queues an event for each thing the user does, as
 * the Wii Menu's keyboard reports them to its sound player. Drain the queue
 * after each kbdui_start, kbdui_update and kbdui_close. README.md's Feedback
 * has the Menu's sound for each. */
typedef enum {
	KBDUI_FB_OPEN,           /* kbdui_start */
	KBDUI_FB_FOCUS,          /* the focus moved to a button; arg 1 by the pointer, 0 by the D-pad */
	KBDUI_FB_TYPE,           /* the text took a character, a line feed or a phone key's next letter */
	KBDUI_FB_DELETE,         /* a backspace deleted */
	KBDUI_FB_REFUSED,        /* nothing happened; arg KBDUI_REFUSED_* (an input's comes after its key's TYPE) */
	KBDUI_FB_CARET,          /* the caret moved */
	KBDUI_FB_CARET_EDGE,     /* the caret was asked to move and could not */
	KBDUI_FB_SHIFT,          /* Shift or Caps on or off; arg the QWERTY layer now (KBD_LAYER_*, 0 off) */
	KBDUI_FB_MODE,           /* a phone pad tab pressed (the lit one too), or + there; arg KBD_MODE_* now */
	KBDUI_FB_BOARD,          /* QWERTY and the phone pad switched; arg the kbd_board now */
	KBDUI_FB_WINDOW_OPEN,    /* the symbols window or the dictionary dialog opens; arg its KBDUI_PART_* */
	KBDUI_FB_WINDOW_CLOSE,   /* it closes with nothing picked; arg its KBDUI_PART_* */
	KBDUI_FB_PAGE,           /* the symbols window's page; arg the page now */
	KBDUI_FB_SCROLL,         /* the strip scrolls a page (arg -1 left, 1 right), or the text box a row (-1 up, 1 down) */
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

/* The parts, one per layout: WINDOW_OPEN's and WINDOW_CLOSE's arg. */
enum {
	KBDUI_PART_BG,
	KBDUI_PART_TEXTBOX,      /* the normal box */
	KBDUI_PART_QWERTY,
	KBDUI_PART_PHONE,
	KBDUI_PART_SYMBOLS,      /* the symbols window */
	KBDUI_PART_STRIP,        /* the prediction strip */
	KBDUI_PART_TOOLBAR,
	KBDUI_PART_DICT,         /* the dictionary dialog */
	KBDUI_PART_BIGBOX,
	KBDUI_PART_LETTER,
	KBDUI_PART_PHOTO_LETTER,
	KBDUI_PARTS
};

typedef struct {
	kbdui_fb_kind kind;
	int arg;                 /* per kind, above; 0 where it says nothing */
} kbdui_feedback;

/* The queue holds this many; when it is full the oldest go. One update
 * makes a few at most. */
#define KBDUI_FEEDBACK_MAX 16

/* The oldest event waiting, taken out: 1, or 0 when none waits. */
int kbdui_feedback_next(kbdui *ui, kbdui_feedback *out);
/* 1 when the app should rumble for this event (FOCUS, by the pointer or the
 * D-pad): pulse the controller that moved the focus. */
int kbdui_feedback_rumbles(const kbdui_feedback *fb);

/* ---- The art, the dictionaries and the user's files ------------------------- */

/* The art and the system font (ku_files.c, libogc), from the user's SD card:
 * KBDUI_OK or KBDUI_E_FILE. */
int kbdui_art_load(kbdui_art *a, const char *ash_path, const char *font_path);
/* The letter font (wbf2.brfna), after kbdui_art_load; without it the letters
 * use the system font. Before kbdui_new or between keyboards. */
int kbdui_art_load_font2(kbdui_art *a, const char *font_path);
/* Frees the art, fonts and files and zeroes a; after kbdui_free of every
 * keyboard on it. Safe on art whose load failed, or freed already. */
void kbdui_art_free(kbdui_art *a);

/* The dictionaries, in the dictionary dialog's order (US group, then EU),
 * with their eZiText names. The number is kbdui's own; the memo keeps it. */
typedef enum {
	KBDUI_DICT_US_ENGLISH,     /* ENAM */
	KBDUI_DICT_US_FRENCH,      /* FRCA */
	KBDUI_DICT_US_SPANISH,     /* ESSA */
	KBDUI_DICT_EU_ENGLISH,     /* ENUK */
	KBDUI_DICT_EU_GERMAN,      /* DE */
	KBDUI_DICT_EU_FRENCH,      /* FREU */
	KBDUI_DICT_EU_SPANISH,     /* ESEU */
	KBDUI_DICT_EU_ITALIAN,     /* IT */
	KBDUI_DICT_EU_DUTCH,       /* NL */
	KBDUI_DICTS
} kbdui_dict;

/* kbdui_memo.dictionary with no saved choice: the console's language's. */
#define KBDUI_DICT_DEFAULT (-1)

/* The group the dialog offers: the console's region's. */
typedef enum {
	KBDUI_GROUP_US,
	KBDUI_GROUP_EU
} kbdui_group;

/* What the keyboard predicts from (kbdui_setting.dicts). */
struct kbdui_dicts {
	kbdui_group group;
	int first;                            /* KBDUI_DICT_* of the group with no saved choice */
	/* Each dictionary's word sources, NULL for none. One with no word list
	 * (lex->dict NULL) predicts only the learned words and cannot be picked. */
	const kbd_lexicon *lex[KBDUI_DICTS];
};

/* The console's region's dictionaries from dir (the eZiText archives "Save
 * Wii Menu art" copies; up to KBD_PATH_MAX bytes), each predicting the
 * learned words too. A missing word list leaves a lexicon of the learned
 * words only. */
typedef struct {
	uint8_t *words_arc, *extra_arc;   /* the group's two archives, read whole; the lists point into them */
	kbd_dict dict[KBDUI_DICTS];
	kbd_words extra[KBDUI_DICTS];
	kbd_lexicon lex[KBDUI_DICTS];
	kbdui_dicts set;                  /* what kbdui_setting.dicts takes */
} kbdui_lexicon;

void kbdui_lexicon_load(kbdui_lexicon *x, const char *dir, const kbd_learned *learned);
/* Frees the archives and zeroes x; after the last keyboard that predicts from
 * it is closed or freed. Safe on a zeroed x, or one freed already. */
void kbdui_lexicon_free(kbdui_lexicon *x);

/* What one user keeps from one keyboard to the next, in two files the app
 * names (ku_user.c, stdio; optional): the learned words and the memo. Give
 * &learned to kbdui_lexicon_load and the setting, &memo to the setting, take
 * kbdui_memo_get into memo after each keyboard, then save. A file is written
 * only when what it holds changed, whole beside it and then put in place. */
typedef struct {
	kbd_learned learned;
	kbdui_memo memo;
	char learned_path[KBD_PATH_MAX], memo_path[KBD_PATH_MAX];
	uint32_t learned_clock;                 /* learned.clock as loaded (or last saved) */
	uint8_t memo_loaded[KBDUI_MEMO_BYTES];  /* the memo as loaded (or last saved), packed */
	int8_t learned_save, memo_save;         /* 1: saved even unchanged; -1: never (the file is kept) */
} kbdui_user;

/* Both files; the defaults for what is not there. Without a learned file of
 * the user's own, the words come from learned_from (NULL for none), and the
 * save gives them to the user's file once. A NULL path is never written. */
void kbdui_user_load(kbdui_user *u, const char *learned_path, const char *memo_path, const char *learned_from);
/* What changed, to the files: KBDUI_OK, or KBDUI_E_FILE when a write failed
 * (it is tried again at the next save). */
int kbdui_user_save(kbdui_user *u);

/* ---- Advanced: the art's text metrics, the raw input, the memo's bytes ------ */

/* sofkeybd.ash unpacked into aligned, flushed memory, and the fonts.
 * kbdui_art_load fills it all; a PC test or an app with its own art sets
 * the metrics and the aspect itself. */
struct kbdui_art {
	uint8_t *arc_data, *font_data;
	wf_u8 arc;
	lg_font *font;
	/* Where a caret before code point pos of text pane `pane` stands, as
	 * lg_text_caret gives it: 0, or -1. */
	int (*caret)(void *ctx, lg_layout *l, const char *pane, int pos, lg_rect *out);
	void *caret_ctx;   /* the context of caret and advance (the font) */
	/* How far the pen moves over code point `code` in text pane p, in the
	 * pane's units, as lg_text_advance gives it: what word wrap measures.
	 * NULL: the text box breaks its lines at line feeds only. */
	float (*advance)(void *ctx, const lg_pane *p, uint32_t code);
	/* The TV's shape (lg_console_aspect), for the widescreen rule. */
	lg_aspect aspect;
	/* The letter font (kbdui_art_load_font2), which the letter boxes draw and
	 * measure in; NULL: the system font. */
	lg_font *font2;
	uint8_t *font2_data;
};

/* Buttons pressed this frame (kbdui_input.down) or held down (.held), as
 * kbdui's controls / the Wii Menu's use them. */
enum {
	KBDUI_IN_A = 1 << 0,       /* press the focused button / the same */
	KBDUI_IN_B = 1 << 1,       /* backspace / held: Shift on QWERTY; on a phone key, its letters backward */
	KBDUI_IN_PLUS = 1 << 2,    /* Shift; on the phone pad, Abc -> abc -> ABC / nothing */
	KBDUI_IN_MINUS = 1 << 3,   /* T9: the next candidate / backspace */
	KBDUI_IN_TWO = 1 << 4,     /* prediction on or off / nothing */
	KBDUI_IN_UP = 1 << 5,      /* the D-pad: the focus / the caret (Up, Down: a row) */
	KBDUI_IN_DOWN = 1 << 6,
	KBDUI_IN_LEFT = 1 << 7,
	KBDUI_IN_RIGHT = 1 << 8
};

/* One frame's input (kbdui_app_frame builds it from the pads). */
struct kbdui_input {
	uint32_t down;     /* KBDUI_IN_* that went down this frame */
	int pointer;       /* x, y hold the pointer */
	float x, y;        /* in plane units; off the plane counts as no pointer */
	/* KBDUI_IN_* held down this frame, those that went down too: what
	 * repeats (Backspace, Space, the arrows, the Menu's D-pad) and B held as
	 * Shift. 0 when the caller does not track them. */
	uint32_t held;
};

/* A new user's memo: the console's dictionary, prediction on, the first
 * symbols page, QWERTY, Abc. */
void kbdui_memo_default(kbdui_memo *m);

/* The memo as bytes, for an app that keeps it in its own save (kbdui_user
 * does it for you). Unpack gives the defaults for what it cannot read: 0
 * when every byte was good, -1 when anything was not. */
void kbdui_memo_pack(const kbdui_memo *m, uint8_t out[KBDUI_MEMO_BYTES]);
int kbdui_memo_unpack(kbdui_memo *m, const uint8_t *in, size_t n);

#ifdef __cplusplus
}
#endif

#endif
