/*
 * kbdui.h - the Wii Menu's software keyboard: its own layouts (sofkeybd.ash,
 * drawn by sdk/lytgx) on the keyboard logic of sdk/kbd. Public domain.
 *
 * The caller contract is the Wii Menu's (ipl::keyboard, see README.md): a
 * setting, a five-state poll and a result.
 *
 *   kbdui_art_load, kbdui_lexicon_load    the files from the SD card (ku_files.c)
 *   kbdui_new                             the layouts opened on the art
 *   kbdui_preset_set                      a base and its options, as one of the Wii Menu's configs or callers has them
 *   kbdui_start                           a setting: the options, the controls, the text, the hint, the memo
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

#define KBDUI_VERSION "0.26.1"

/* The layouts' plane (fs_VK_*.brlyt's lyt1 size): 608 x 456 units, origin in
 * the middle, y down. The Wii Menu stretches it over the whole picture, 4:3
 * or 16:9 (the recording of 2026-11-27: the key block is 57% of the width in
 * both), so a caller maps its screen onto this plane. Everything the API
 * gives or takes is in these units, whatever the aspect: the pointer, the
 * focus's centre, the scene. On a 16:9 console the panes the files flag keep
 * their width on the TV (lytgx's lg_set_aspect: labels, captions, titles,
 * the big box, the toolbar's plates), so in the plane they are 608 / 832
 * as wide as the file has them. */
#define KBDUI_W 608.0f
#define KBDUI_H 456.0f

enum {
	KBDUI_OK = 0,
	KBDUI_E_FILE = -1,         /* the art or the font is missing or damaged; a user's file not written */
	KBDUI_E_UNSUPPORTED = -2,  /* a base, box or preset out of range, or a layout the options need is missing */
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
	/* The context of both text metrics, caret and advance (the font). */
	void *caret_ctx;
	/* How far the pen moves over code point `code` in text pane p, in the
	 * pane's own units, as lytgx's lg_text_advance gives it: what the text
	 * box's word wrap measures. kbdui_art_load sets it to the font's; a PC
	 * test sets its own. NULL: the text box breaks its lines at the text's
	 * line feeds only. */
	float (*advance)(void *ctx, const lg_pane *p, uint32_t code);
	/* The console's aspect, which decides the Wii Menu's widescreen rule for
	 * every layout (lg_set_aspect) when kbdui_new opens them. kbdui_art_load
	 * reads it from the console's settings (lg_console_aspect); a PC test
	 * sets its own. */
	lg_aspect aspect;
	/* The letter font (wbf2.brfna, WiiBitmapFontType2: the Message Board's
	 * Utrillo), which the letter boxes draw and measure their text in
	 * (the caret and advance get it as their ctx). NULL: the system font
	 * (kbdui_art_load_font2 sets them; a PC test sets its own). */
	lg_font *font2;
	uint8_t *font2_data;
} kbdui_art;

int kbdui_art_load(kbdui_art *a, const char *ash_path, const char *font_path);
/* The letter font from font_path, after kbdui_art_load: KBDUI_OK, or
 * KBDUI_E_FILE (the art keeps the system font for the letters). Before
 * kbdui_new or between keyboards, not while one is drawn. */
int kbdui_art_load_font2(kbdui_art *a, const char *font_path);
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

/* ---- Bases, options and presets --------------------------------------------- */

/* A keyboard is one of two bases, styled by options (kbdui_options). Every
 * one of the Wii Menu's 14 keyboard configs is a base with a set of options;
 * a preset (kbdui_preset) is such a set, ready made. */
typedef enum {
	/* The text keyboard: the QWERTY board and the phone pad (switchable), the
	 * symbols window, the prediction strip, the dictionary dialog. */
	KBDUI_BASE_TEXT,
	/* The number pad: the phone pad's plates held to digits (the Menu's
	 * doNumericMode), backspace, and a '.' key if asked for. */
	KBDUI_BASE_NUMBER,
	KBDUI_BASES
} kbdui_base;

/* The box the text is typed in. */
typedef enum {
	KBDUI_BOX_NORMAL,        /* fs_VK_textBox_a: two lines (the Menu's default form) */
	KBDUI_BOX_BIG,           /* fs_VK_textBox_b: one line, big and blue (BigText, and every number field) */
	/* The Message Board's paper (my_Memo_a, my_LetterL, layouts in
	 * sofkeybd.ash, ku_letter.c): the memo and the photo letter as the Wii
	 * Menu shows them while the keyboard is up, the text in the letter font
	 * (kbdui_art.font2) on ruled paper that grows with it, scrolling under a
	 * two-row band. Art without these layouts draws the normal box. */
	KBDUI_BOX_LETTER,
	KBDUI_BOX_PHOTO_LETTER,
	KBDUI_BOXES
} kbdui_box;

/* kbdui_options.first: the board the user left last (the memo's), as the
 * Menu's letters open (reflectSaveData); the base's first board where the
 * field has no board switch. */
#define KBDUI_FIRST_SAVED (-1)

/* What a keyboard shows and does. Each option is independent; what has no
 * meaning for the base or the box is ignored (kbdui_options_effective says
 * what is used). Start from a preset (kbdui_preset_options) and change any. */
typedef struct {
	kbdui_base base;
	kbdui_box box;
	int first;                /* TEXT: KBD_QWERTY, KBD_PHONE or KBDUI_FIRST_SAVED */
	uint8_t board_switch;     /* TEXT: the toolbar's QWERTY / phone pad switch */
	uint8_t linefeed;         /* TEXT: the Enter keys, which type a line feed; 0 hides them */
	uint8_t predict;          /* TEXT: the prediction strip; words predicted (and learned, see learn) */
	uint8_t dictionary;       /* TEXT, with predict: the Eng buttons (the dictionary dialog) */
	uint8_t symbols;          /* TEXT: the More buttons (the symbols window) */
	uint8_t learn;            /* TEXT, with predict: the words typed are learned (0: an address, a name) */
	uint8_t dot;              /* NUMBER: a '.' key (an IP address; the Menu's doNumericWithDotMode) */
	uint8_t separators;       /* BIG box: the three bars that split it in four (a Wii Number's groups) */
	/* Word wrap (the Menu's doWordWrap): the normal text box breaks a line
	 * that does not fit before the word that crosses its edge, as the Menu
	 * lays it out (README.md, The text box). A row limit of 1 turns it off,
	 * as in the Menu. Without it a line still breaks, at the character that
	 * reaches the edge (the Menu's isOverLine runs either way). The big box
	 * never breaks its line (its fields' limits make it fit). */
	uint8_t wrap;
	uint8_t space_by_right;   /* the Menu's controls: Right at the end of the text types a space */
	/* kbdui's own, not the Wii Menu's (0, as in every preset: the Menu's
	 * rule). A held on any key that types repeats it as A held on Backspace
	 * or Space does (36 frames on the key, then every 9): letters, digits,
	 * symbols, Enter where it types a line feed. The phone pad's letter keys
	 * and the keys that change a state (Shift, Caps, a board, the toolbar)
	 * do not (README.md's Controls). */
	uint8_t repeat_typing;
	/* kbdui's own, not the Wii Menu's (0, as in every preset: the Menu's
	 * rule). What a character typed into a full field does (limit, or the
	 * text buffer). The Menu's rule (0): it goes in, then the text is cut
	 * back to the limit at its end, so typed mid-text the new character
	 * stays and the last one falls off ("dolphinabc", limit 10, caret after
	 * "dolph", z: "dolphzinab"); at the end the new one is cut, the text
	 * unchanged. With 1 its character is refused, mid-text too (the text
	 * and the caret as they were), and the text is never cut; the key still
	 * does the rest: it uses up Shift and settles a multi-tap letter or T9
	 * word being formed, and a candidate whose space does not fit goes in
	 * without the space. Either way the key gives TYPE then REFUSED
	 * KBDUI_REFUSED_INPUT (README.md's Limits). Every base, every board.
	 * The row limit (rows) goes the same way: by the Menu's rule a change
	 * that lays the text out into more rows than the limit goes in and the
	 * text is cut where the next row would start (isOverRowLimit: a line
	 * feed and all after it, the character over the edge, or what of a
	 * moved word no longer fits); with 1 the change is refused, as above. */
	uint8_t refuse_past_limit;
	uint8_t secret;         /* the text masked, a '*' a character; nothing predicted or learned */
	/* The toolbar's cancel caption; NULL: "Quit" (the Menu's, but for letters'
	 * "Back"). kbdui_start copies it (63 bytes at most, cut at a character),
	 * as it does the hint: the string need not outlive the start. */
	const char *cancel;
	unsigned limit;           /* characters, 0 for only the buffer's */
	unsigned rows;            /* rows as the text box lays them out (its lines without an advance), 0 for none */
} kbdui_options;

/* What kbdui uses of o: each option that has no meaning for its base or box
 * cleared (a number pad's boards, a normal box's bars), the rules between
 * them applied (dictionary and learn need predict; secret turns off predict, so learn too;
 * rows 1 turns off wrap; first is a board the field has), cancel never NULL.
 * KBDUI_OK, or KBDUI_E_UNSUPPORTED for a base or a box out of range. */
int kbdui_options_effective(const kbdui_options *o, kbdui_options *out);

/* Ready-made options: one for each of the Wii Menu's keyboard configs
 * (memo::Manager::config*, the 4.3U Menu; README.md has the table), named
 * after its ipl KeyboardType, and a few of kbdui's own for fields the Menu's
 * callers have. A config's preset carries only the limits the config sets
 * (the letters' 256 / 16): set the field's own in limit and rows. kbdui's
 * own presets carry their field's. */
typedef enum {
	KBDUI_PRESET_DEFAULT,           /* 0 DEFAULT: every board, line feed, prediction, the symbols */
	KBDUI_PRESET_LETTER,            /* 1 LETTER: a Message Board letter: DEFAULT, 256 / 16, "Back", Right types a space */
	KBDUI_PRESET_PHOTO_LETTER,      /* 2 PHOTO_LETTER: the same on the photo letter */
	KBDUI_PRESET_NUMERIC,           /* 3 NUMERIC: the number pad in the big box (a port, the Settings' PINs) */
	KBDUI_PRESET_NORMAL,            /* 4 NORMAL_WITHOUT_LINEFEED: both boards; no line feed, strip or symbols */
	KBDUI_PRESET_NORMAL_SIGN,       /* 5 NORMAL_WITHOUT_LINEFEED_WITH_SIGN: NORMAL with the symbols */
	KBDUI_PRESET_BIG,               /* 6 NORMAL_BIGTEXT_WITHOUT_LINEFEED: NORMAL in the big box (the console's nickname) */
	KBDUI_PRESET_ONLY_QWERTY,       /* 7 ONLY_QWERTY_WITHOUT_LINEFEED_AND_SIGN: QWERTY alone (an e-mail address, a key) */
	KBDUI_PRESET_ONLY_QWERTY_BIG,   /* 8 ONLY_QWERTY_BIGTEXT_WITHOUT_LINEFEED_AND_SIGN */
	KBDUI_PRESET_NUMERIC_DOT,       /* 9 NUMERIC_WITH_DOT: the number pad with '.' */
	KBDUI_PRESET_NUMERIC_DOT_BIG,   /* 10 NUMERIC_BIGTEXT_WITH_DOT: the same (an IP address) */
	KBDUI_PRESET_BIG_SIGN,          /* 11 NORMAL_BIGTEXT_WITHOUT_LINEFEED_WITH_SIGN (the Address Book's nickname) */
	KBDUI_PRESET_WII_NUMBER,        /* 12 NUMERIC_WITH_SEPERATOR: the bars (the Address Book's Wii Number; the field gives 16 / 2) */
	KBDUI_PRESET_PREDICT,           /* 13 PREDICT_WITHOUT_LINEFEED: DEFAULT without line feed (kbdui 0.7's TEXT) */
	/* kbdui's own */
	KBDUI_PRESET_MII_NAME,          /* a Mii's name or its creator's: NORMAL_SIGN, 10 characters, 1 row */
	KBDUI_PRESET_PIN,               /* the parental PIN: NUMERIC, 4 digits, 1 row, secret (iplParentalDialog) */
	KBDUI_PRESETS
} kbdui_preset;

/* The preset's options: KBDUI_OK, or KBDUI_E_UNSUPPORTED for an unknown preset (out unchanged). */
int kbdui_preset_options(kbdui_preset p, kbdui_options *out);
/* The preset's name for status reports and logs ("mii_name"), "" for an unknown one. */
const char *kbdui_preset_name(kbdui_preset p);
/* The Wii Menu's KeyboardType the preset mirrors ("NUMERIC_WITH_SEPERATOR",
 * the Menu's spelling), "" for kbdui's own and an unknown one. */
const char *kbdui_preset_menu(kbdui_preset p);

/* The parts, one per layout (README.md). */
enum {
	KBDUI_PART_BG,         /* fs_VK_bg_a */
	KBDUI_PART_TEXTBOX,    /* fs_VK_textBox_a: the normal box */
	KBDUI_PART_QWERTY,     /* fs_VK_ascii_keytop_a */
	KBDUI_PART_PHONE,      /* fs_VK_cellPhone_a */
	KBDUI_PART_SYMBOLS,    /* fs_signWindow_a */
	KBDUI_PART_STRIP,      /* fs_VK_predictInput_a */
	KBDUI_PART_TOOLBAR,    /* fs_VK_toolbar_a */
	KBDUI_PART_DICT,       /* fs_prdicSelWidw_a: the dictionary dialog */
	KBDUI_PART_BIGBOX,     /* fs_VK_textBox_b: the big box */
	KBDUI_PART_LETTER,     /* my_Memo_a: the Message Board's memo paper (KBDUI_BOX_LETTER) */
	KBDUI_PART_PHOTO_LETTER,   /* my_LetterL: its photo letter (KBDUI_BOX_PHOTO_LETTER) */
	KBDUI_PARTS
};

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

/* A keyboard to start: its options, and the field's text and helpers. */
typedef struct {
	kbdui_options opt;             /* what it shows and does: a preset's (kbdui_preset_set), then any changed */
	kbdui_controls controls;       /* 0: kbdui's own */
	const char *initial;           /* UTF-8, NULL for none */
	/* Shown greyed in the box while the text is empty (the Wii Menu's title
	 * text: the parental PIN's "no PIN" line), UTF-8, NULL for none; copied
	 * at start, cut to 127 bytes. */
	const char *hint;
	const kbdui_dicts *dicts;      /* NULL: no prediction, and the Eng button does nothing */
	const kbdui_memo *memo;        /* the one the app saved (kbdui_memo_get), NULL for the defaults */
	kbd_learned *learned;          /* NULL: nothing learned; it must live while the keyboard does */
} kbdui_setting;

/* s->opt = the preset's options; the rest of s is left. KBDUI_OK, or
 * KBDUI_E_UNSUPPORTED for an unknown preset (s unchanged). */
int kbdui_preset_set(kbdui_setting *s, kbdui_preset p);

/* ---- The keyboard ----------------------------------------------------------- */

/* APPEARING and DISAPPEARING last 500 ms each (the Menu's 30 frames): the
 * parts slide 200 units up into place and fade in, or back down and out.
 * Neither takes input or points a focus, and neither draws the symbols window
 * or the dictionary dialog; the pane animations go on while it appears and
 * stop where they are while it disappears. Both hidden states draw nothing,
 * and the queries (hint, modal, focus, strip, text box) answer as for none. */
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
	 * caller does not track them. As in the Wii Menu, A held on a strip
	 * arrow scrolls on, so does A held on a text box arrow (after 60 frames
	 * pointed, then every 20), and A held on Backspace or Space repeats it (after 36
	 * frames on the key, then every 9; with kbdui's repeat_typing option, any
	 * key that types). Under the Menu's controls the D-pad
	 * and - repeat (after 29 frames, then every 9) and B held is Shift. A button counts as held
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
 * as the user leaves it (kbdui_memo_get). Closed while APPEARING, the
 * disappear starts from the pose the appear had reached. */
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
/* The options in use since the last start (kbdui_options_effective of the setting's). */
void kbdui_options_get(const kbdui *ui, kbdui_options *out);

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
	KBDUI_FB_REFUSED,        /* nothing happened; arg KBDUI_REFUSED_* (an input's comes after its key's TYPE) */
	KBDUI_FB_CARET,          /* the caret moved */
	KBDUI_FB_CARET_EDGE,     /* the caret was asked to move and could not */
	KBDUI_FB_SHIFT,          /* Shift or Caps on or off; arg the QWERTY layer now (KBD_LAYER_*, 0 off) */
	KBDUI_FB_MODE,           /* a phone pad tab pressed (the lit one too), or + there; arg KBD_MODE_* now */
	KBDUI_FB_BOARD,          /* QWERTY and the phone pad switched; arg the kbd_board now */
	KBDUI_FB_WINDOW_OPEN,    /* the symbols window or the dictionary dialog opens; arg its KBDUI_PART_* */
	KBDUI_FB_WINDOW_CLOSE,   /* it closes with nothing picked; arg its KBDUI_PART_* */
	KBDUI_FB_PAGE,           /* the symbols window's page; arg the page now */
	KBDUI_FB_SCROLL,         /* the candidate strip scrolls a page (arg -1 left, 1 right), or the text box its rows
	                          * to the caret (arg -1 up, 1 down): the Menu's SE 11 either way */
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
/* 1 when the app should rumble for this event: the focus coming to a button
 * (FOCUS), and nothing else. The Wii Menu rumbles for the pointer's (arg 1;
 * Manager::doRumble, on SE_SELECT); it has no D-pad focus, so the D-pad's
 * (arg 0) rumbling too is our rule, not the Menu's. Pulse the controller that
 * moved the focus: the pointing remote, or the one whose D-pad did it. */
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
