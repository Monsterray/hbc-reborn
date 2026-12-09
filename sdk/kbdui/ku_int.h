/*
 * ku_int.h - what kbdui's files share: the parts, the buttons, the animation
 * player and kinds, and the keyboard's state. Not part of the API; the PC
 * tests (tests/host/kbdui_host) read it too. Public domain.
 */

#ifndef KU_INT_H
#define KU_INT_H

#include "kbdui_debug.h"
#include "ku_place.h"

/* The entries of an array. */
#define KU_COUNT(a) ((int) (sizeof(a) / sizeof((a)[0])))

/* The most buttons one refresh adds: the QWERTY board's 47 keys and 7 own
 * buttons, 20 candidate words, 3 strip buttons and the toolbar's 4 make 81;
 * the symbols window (modal) has 23, the dictionary dialog (modal) 6. */
#define KU_BUTTONS 96

/* Animations running at once: a focus move plays Focus-OUT and Focus-IN, a
 * press Pushed, and the strip and the symbols window one each. */
#define KU_RUNNING 24

/* The Wii plays its BRLANs at 60 frames a second: frames per millisecond. */
#define KU_FRAMES_PER_MS 0.06f

/* The text buffer (bytes of UTF-8, with the NUL). */
#define KU_TEXT_BYTES 512
/* The hint (kbdui_setting.hint), with the NUL. */
#define KU_HINT_BYTES 128
/* The toolbar's cancel caption (kbdui_options.cancel), with the NUL. */
#define KU_CANCEL_BYTES 64

/* ---- Animations (ku_anim.c) ------------------------------------------------- */

/* A pane's animation state, the Wii Menu's (textinput's Animation, tiToolBar.h
 * and tiCandidateBox.h): each state plays its own file of the kind. */
typedef enum {
	KU_ST_NORMAL,        /* at rest */
	KU_ST_FOCUS_IN,      /* pointed: it grows */
	KU_ST_FOCUS_OUT,     /* left: it shrinks back */
	KU_ST_ROLL_OVER,     /* still pointed after Focus-IN: the one-frame *_Roll_over holds the pose */
	KU_ST_PUSHED,        /* pressed */
	KU_ST_TOGGLE_ON,     /* a toggle lit (and, for Shift and Caps, pointed) */
	KU_ST_TOGGLE_OFF,    /* a toggle going out */
	/* Shift and Caps only (pctype's ShiftCapsAnmPane, its animations 8 to 11). */
	KU_ST_ON_FOCUS_IN,   /* lit, pointed: it grows (toggleON_Focus-IN) */
	KU_ST_ON_FOCUS_OUT,  /* lit, left: it shrinks back (toggleON_Focus-OUT) */
	KU_ST_ON_NORMAL,     /* lit at rest (normal_toggle-ON) */
	KU_ST_ON_PUSHED,     /* pressed off while pointed (toggleON_Pushed) */
	/* Turned off while ON_FOCUS_OUT plays: that animation goes on and ends at
	 * rest (the Menu's state 9 with its lit flag cleared). */
	KU_ST_ON_FOCUS_OUT_OFF,
	/* The text box's scroll arrows only (inputform::NormalButtonAnmPane,
	 * 4.3U 0x81427B64, its animations 5 to 7). */
	KU_ST_FADE_IN,       /* shown: it fades in */
	KU_ST_FADE_OUT,      /* hidden: it fades out */
	KU_ST_OFF,           /* hidden, at rest (alpha 0) */
	KU_STATES
} ku_state;

/* What happens to a pane: the Menu's pane events (tiNw4rManager.h's
 * AnmPaneEvent) and its close. */
typedef enum {
	KU_IN_PRESS,         /* PE_0: A on it */
	KU_IN_POINT_IN,      /* PE_1: the focus comes to it */
	KU_IN_POINT_OUT,     /* PE_2: the focus leaves it */
	KU_IN_FINISHED,      /* PE_4: its state's animation has ended */
	KU_IN_CLOSE,         /* OK or Cancel: LayoutByNW4R::cancelStateFocusIn (tiToolBar.cpp:162-193) */
	/* Shift and Caps (pctype::LayoutByNW4R, 4.3U): */
	KU_IN_ON,            /* event 10: turned on (its key, B going down: onKey, updateInput) */
	KU_IN_OFF,           /* event 11: turned off by its own key (onKey) */
	KU_IN_RELEASE,       /* event 5: turned off by anything else (a letter used Shift up, B let go: refreshState) */
	/* The text box's scroll arrows (inputform::LayoutByNW4R::calc, 4.3U 0x814261A0): */
	KU_IN_SHOW,          /* event 6: rows came to lie that way (isAbleToUp/Down set) */
	KU_IN_HIDE,          /* event 7: no more rows that way */
	KU_INPUTS
} ku_input;

/* How a kind answers the inputs: the Menu's NormalButtonAnmPane and
 * ToggleButtonAnmPane (tiToolBar.cpp:275-373), pctype's ShiftCapsAnmPane
 * (4.3U 0x81415f58), and inputform's NormalButtonAnmPane (4.3U 0x81427B64,
 * the text box's scroll arrows: a button that fades in and out). */
typedef enum {
	KU_M_BUTTON,
	KU_M_TOGGLE,
	KU_M_SHIFT_CAPS,
	KU_M_ARROW,
	KU_MACHINES
} ku_machine;

/* The transition table (ku_anim.c): the state input `in` takes a pane of
 * machine m in state st to, KU_STATES for none. A state with nothing to play
 * for the pane counts as finished at once. With KU_KEEP set the state changes
 * and the animation playing goes on (the Menu changing a flag, not the
 * animation). */
#define KU_KEEP 0x80
int ku_next(ku_machine m, ku_state st, ku_input in);
/* A toggle in state st shows it lit (Pushed ends lit; ON_PUSHED and
 * ON_FOCUS_OUT_OFF are already off). */
int ku_state_lit(ku_state st);
/* The easing of every animation kbdui runs in code (the memo's appear and
 * disappear, the text box's scroll, the suggestion strip's): the Menu's
 * util::Animation::getValue (4.3U 0x8141F30C), hermiteInterporation with
 * both slopes 0, the smoothstep 3u^2 - 2u^3 of u in [0, 1]. */
float ku_ease(float u);
/* The text box's and the strip's scrolls (util::Animation): a value eased
 * from `from` to `to` over KU_TWEEN_FRAMES from t0, while on (the text box's
 * autoScroll and doScroll take 15 frames, lbl_81694D88). */
#define KU_TWEEN_FRAMES 15
typedef struct {
	int on;
	uint32_t t0;
	float from, to;
} ku_tween;
/* The value now; past the end `to`, and on goes 0. */
float ku_tween_step(ku_tween *t, uint32_t now);

/* The kinds of pane, each a row of ku_kinds. */
enum {
	KU_K_QWERTY_KEY,     /* P_key_00..49 */
	KU_K_QWERTY_FN,      /* P_key_DELETE, _LF, _SPACE, W_USEU_* */
	KU_K_QWERTY_TOGGLE,  /* P_key_SHIFT, P_key_CAPS */
	KU_K_PHONE_KEY,      /* W_CPkey_00..11, _DELETE, _LF */
	KU_K_PHONE_FN,       /* W_prdcModeBT_EU, W_othersBT_EU */
	KU_K_PHONE_TAB,      /* W_ChngTag_00..03 */
	KU_K_SIGN_KEY,       /* P_SGNkey_00..19, _close, _prev, _next */
	KU_K_STRIP_WORD,     /* T_prdc_Text_00..19 */
	KU_K_STRIP_BUTTON,   /* B_prdc_scrl_Left/_Rght, W_OnOff_Area */
	KU_K_TOOL_BUTTON,    /* P_BT_cancel, P_BT_confirm */
	KU_K_TOOL_SWITCH,    /* P_kyChng_QWERTY, P_kyChng_CP */
	KU_K_DICT_PLATE,     /* P_PRDC_US_*, P_PRDC_EU_*: a dictionary's toggle */
	KU_K_BOX_ARROW,      /* P_txtScrll_UP, P_txtScrll_DOWN: the text box's scroll arrows */
	KU_K_MEMO_ARROW,     /* the same in my_Memo_a (the letter box) */
	KU_K_LETTER_ARROW,   /* the same in my_LetterL (the photo letter box) */
	KU_KINDS
};

typedef struct {
	const char *name;                 /* for tests: "qwerty_key" */
	ku_machine machine;
	const char *file[KU_STATES];      /* the BRLAN each state plays, NULL for none */
	/* The pane whose entries animate the whole family when a pane has none
	 * of its own (the files animate P_key_00 for every letter key); NULL
	 * when each pane has its own. */
	const char *family;
} ku_kind;

extern const ku_kind ku_kinds[KU_KINDS];

typedef struct {
	lg_anim *a;
	lg_layout *l;
	uint32_t t0;            /* the clock when it started */
	int frames;
	char only[KBDUI_NAME];     /* the one pane it plays on, "" for the whole layout */
	int tag;                /* KU_TAG_*: what waits for it */
} ku_run;

/* What waits for an animation: DIALOG, the dictionary dialog's fade in or
 * out; PANE, a pane's state machine (its end is the pane's KU_IN_FINISHED).
 * APPEARING and DISAPPEARING are no file: a pose of the clock (ku_core.c). */
enum { KU_TAG_NONE, KU_TAG_DIALOG, KU_TAG_PANE };

/* A pane away from rest: its kind and state. A pane without one is NORMAL. */
typedef struct {
	lg_layout *l;
	char name[KBDUI_NAME];
	int kind;
	ku_state state;
} ku_pane_rec;

/* Panes away from rest at once: the focused one, a few shrinking back, the lit
 * toggles (a tab, a dictionary). */
#define KU_PANES 32

typedef struct {
	const wf_u8 *arc;
	ku_run run[KU_RUNNING];
	int n;
	int done;               /* finished since the player was made */
	ku_pane_rec pane[KU_PANES];
	int panes;
} ku_player;

/* The file state st plays on a kind, NULL for none. */
const char *ku_state_file(int kind, ku_state st);

/* Starts file on l for pane `only` (NULL: the whole layout), replacing what
 * runs on the same pane; frame 0 shows at once. entry: another pane's
 * entries played on it. 1 if the file had something for the pane. */
int ku_play(ku_player *pl, lg_layout *l, const char *file, const char *only, const char *entry, uint32_t now);
/* The file's end (frame `frames`) put on pane (or its family's entries), for
 * good. */
int ku_settle(ku_player *pl, lg_layout *l, const char *file, const char *pane, const char *family);
/* Every running animation to the clock's frame; finished ones drop, and a
 * pane's ends is its KU_IN_FINISHED. A pane state's animation shows frames 0
 * to frames-1 and keeps frames-1 (the Menu's AnmPane::calc, 4.3U 0x814371bc);
 * any other keeps frame `frames`. */
void ku_tick(ku_player *pl, uint32_t now);
/* Every animation stops and every pane is at rest (NORMAL). */
void ku_stop_all(ku_player *pl);
/* The same for l's animations and panes only. */
void ku_stop_layout(ku_player *pl, const lg_layout *l);
/* Tags the animation ku_play started last; how many with a tag run. */
void ku_tag_last(ku_player *pl, int tag);
int ku_running(const ku_player *pl, int tag);

/* The per-pane state machine. Input `in` on pane (of kind) in l: the state
 * ku_next gives, and its file played on the pane (its own entries, else its
 * family's). Returns -1 when the input changes nothing, else 1 if the new
 * state's file had something for the pane, 0 if not. */
int ku_pane_input(ku_player *pl, lg_layout *l, int kind, const char *pane, ku_input in, uint32_t now);
/* Puts the pane in state st whatever it was (the Menu's changeAnimation):
 * plays its file, or with settle shows its last frame (frames-1) at once (a rest pose,
 * a lit toggle as a board appears), which then counts as finished. Returns
 * as ku_pane_input. */
int ku_pane_set(ku_player *pl, lg_layout *l, int kind, const char *pane, ku_state st, int settle, uint32_t now);
ku_state ku_pane_state(const ku_player *pl, const lg_layout *l, const char *pane);
/* Input `in` on every pane away from rest (KU_IN_CLOSE at OK and Cancel). */
void ku_panes_input(ku_player *pl, ku_input in, uint32_t now);
/* l's animations were cleared: its panes are at rest (NULL: every layout's). */
void ku_panes_forget(ku_player *pl, const lg_layout *l);

/* ---- Buttons and focus (ku_focus.c) ----------------------------------------- */

/* What pressing a button does. */
typedef enum {
	KU_PRESS_KEY,          /* kbd_press(arg): key arg of the board shown */
	KU_PRESS_ACTION,       /* kbd_do(arg) */
	KU_PRESS_CANDIDATE,    /* kbd_pick(arg) */
	KU_PRESS_CAND_PAGE,    /* the strip's arrows: arg -1 or 1 */
	KU_PRESS_PHONE_MODE,   /* kbd_set_phone_mode(arg): a phone tab */
	KU_PRESS_DICT,         /* ku_dict_pick(arg): a dictionary's toggle */
	KU_PRESS_BOX_SCROLL    /* the text box's arrows: ku_box_scroll(arg), arg -1 up or 1 down */
} ku_press;

typedef struct {
	int part;              /* KBDUI_PART_* */
	lg_pane *vis;          /* the pane added: what is focused and animated */
	lg_pane *hit;          /* its B_ pane, else vis */
	char name[KBDUI_NAME];
	int kind;              /* KU_K_* */
	ku_press press;
	int arg;
	/* NULL, or the pane the button is cut to: the pointer takes it and the
	 * D-pad sees it only inside this pane's rectangle (the strip's words in
	 * the text area, N_prdcTextArea: the Wii Menu lets a word be pointed only
	 * while the pointer is in the area, UITextArea::onGUIEvent). */
	lg_pane *within;
	/* The pointer's only: the D-pad's focus never goes to it (the text box's
	 * scroll arrows: D-pad and GameCube users scroll by moving the caret). */
	int pointer_only;
} ku_button;

/* ---- Drawing steps ------------------------------------------------------------- */

typedef enum {
	KU_OP_FILL,            /* pane stretched over the whole window (lg_draw_fill) */
	KU_OP_LAYOUT,          /* the part's layout (lg_draw) */
	KU_OP_RECT             /* a flat rectangle (lg_fill) */
} ku_op_kind;

typedef struct {
	ku_op_kind op;
	int part;
	const char *pane;      /* KU_OP_FILL's pane; KU_OP_RECT's name for the scene */
	lg_rect r;             /* KU_OP_RECT */
	uint32_t rgba;         /* KU_OP_RECT */
	int relayout;          /* KU_OP_LAYOUT: lay the tree out again first */
} ku_op;

#define KU_OPS 16

/* What a frame draws, in order: the count (ku_core.c). */
int ku_draw_list(kbdui *ui, ku_op *ops, int max);

/* kbdui_art.caret and .advance for the system font (ku_gx.c): lg_text_caret, lg_text_advance. */
int ku_font_caret(void *font, lg_layout *l, const char *pane, int pos, lg_rect *out);
float ku_font_advance(void *font, const lg_pane *p, uint32_t code);

/* ---- Parts -------------------------------------------------------------------- */

typedef struct ku_part {
	const char *name;          /* "qwerty" */
	const char *layout;        /* "fs_VK_ascii_keytop_a" */
	int opaque;                /* lg_open's: drawn as if faded in */
	int modal;                 /* while shown, the other parts' buttons are left out */
	const char *focus;         /* the first focus when this part is on top */
	void (*place)(lg_layout *l);              /* fixes at open (ku_place.c), or NULL */
	int (*shown)(const kbdui *ui);            /* NULL: whenever the config has it */
	/* sync, draw and busy are given the part's KBDUI_PART_*: one hook serves
	 * the text box and both letters. */
	void (*sync)(kbdui *ui, int part, int fresh);   /* overrides, buttons; fresh: a new board (the rows box: a start) */
	int (*draw)(kbdui *ui, int part, ku_op *ops, int max);   /* NULL: the layout */
	int relayout;                             /* with no draw: the layout laid out again first (an animation scales it) */
	/* Each VISIBLE update while shown, after the animations: 1 when what it
	 * shows changed (its own fade ended), and a refresh follows. NULL: none. */
	int (*tick)(kbdui *ui);
	/* A dialog: while it is modal, B calls this (it closes it, a kbd event),
	 * and besides only the D-pad (the focus) and A do anything, under either
	 * controls (ku_controls.c's dialog table). NULL: not a dialog. */
	int (*cancel)(kbdui *ui);
	/* 1 while its buttons take no press (the strip while it scrolls: the
	 * Menu's isInScroll lets only the pointer in and out through). NULL: never. */
	int (*busy)(const kbdui *ui, int part);
	/* Art without its layout still makes a keyboard (kbdui_new leaves the part
	 * closed; kbdui_start puts the normal box in a letter box's place). */
	int optional;
} ku_part;

extern const ku_part ku_part_bg, ku_part_textbox, ku_part_qwerty, ku_part_phone, ku_part_symbols,
	ku_part_strip, ku_part_toolbar, ku_part_bigbox, ku_part_dict, ku_part_letter, ku_part_photo_letter;

/* The letter boxes (ku_letter.c): the paper's parts. */
#define ku_is_letter(part) ((part) == KBDUI_PART_LETTER || (part) == KBDUI_PART_PHOTO_LETTER)
/* A part whose box lays its text out in rows (ku_wrap.c) and keeps a window
 * on them (ku_textbox.c): the normal text box and the letters. */
#define ku_rows_part(part) ((part) == KBDUI_PART_TEXTBOX || ku_is_letter(part))
/* The rows box shown (TEXTBOX, LETTER or PHOTO_LETTER), -1 for none. */
int ku_box_part(const kbdui *ui);
/* The context of the art's caret and advance for part's text: the letter
 * font's for a letter (when the art has one), else the system font's. */
void *ku_font_ctx(const kbdui *ui, int part);
/* The letter's paper for its rows and window (ku_letter.c's): run by
 * ku_box_sync after the text is set. */
void ku_letter_pose(kbdui *ui, int part);
/* The letters' window: a band of two rows (memo::InputForm::calc, 2.0 at
 * 4.3U 0x81694E98). */
#define KU_LETTER_BAND 2
/* ku_textbox.c, for the letters: part's scroll arrows (buttons, rest pose at
 * a start), and the window's scroll running (no arrow takes A: a busy hook). */
void ku_box_arrows(kbdui *ui, int part, int fresh);
int ku_box_busy(const kbdui *ui, int part);

/* ---- Dictionaries (ku_dict.c) ------------------------------------------------- */

/* A dictionary as the dialog and the files name it. */
typedef struct {
	kbdui_group group;
	const char *file;      /* the eZiText name: eZTSystem<file>.zsd, eZTNintendo<file>.znd */
	const char *pane;      /* its toggle (P_PRDC_US_US) */
	const char *caption_pane;   /* the toggle's caption (T_PRDC_US_US) */
	const char *caption;   /* what the toggle says ("English") */
	const char *label;     /* the Eng button's label while it is in use ("Eng") */
} ku_dict_info;

extern const ku_dict_info ku_dicts[KBDUI_DICTS];

/* The dialog's phases: closed; fading in (no buttons yet); open; fading out. */
enum { KU_DICT_CLOSED, KU_DICT_OPENING, KU_DICT_OPEN, KU_DICT_CLOSING };

/* The dictionary a start uses: the saved one when ds offers it with a word
 * list, else ds->first (the group's first if that is not of the group); -1
 * without ds. */
int ku_dict_start(const kbdui_dicts *ds, int saved);
/* Dictionary d has a word list in the dicts of the setting. */
int ku_dict_available(const kbdui *ui, int d);
/* The Eng button (KBD_LANGUAGE): the dialog fades in. A kbd event. */
int ku_dict_open(kbdui *ui);
/* A toggle pressed: d is the dictionary from now on, and the dialog fades out. A kbd event. */
int ku_dict_pick(kbdui *ui, int d);

/* ---- The candidate strip's line (ku_strip.c) ------------------------------------ */

/* The Wii Menu's candidate box (textinput::candidatebox::UITextArea,
 * tiCandidateBox.cpp): the words stand on one line in the text area, each as
 * wide as its text, a margin apart, from the first at rest (the base) moved
 * by the scroll's offset. All in the area's units: a word's width is its
 * text's times the Menu's widthScale (608 / the screen's width). */

/* A word as the strip writes it: a leading space becomes U+E057, 3 bytes. */
#define KU_STRIP_WORD_BYTES (KBD_WORD_BYTES + 2)

typedef struct {
	int begin, end;          /* the first and last candidate on the line, in part (mnDispBeginIdx, mnDispEndIdx) */
	int whole;               /* the last whole one (mnDispEndCompleteIdx) */
	float x[KBD_CANDIDATES]; /* each one's left edge from the area's left, begin..end */
} ku_strip_line;

/* CalcPaneLocate_ (tiCandidateBox.cpp:983-1106): the line of n words of
 * widths w from candidate `base` at `offset`, in an area `area` wide with
 * `margin` between words. While a scroll to the left runs (offset > 0) the
 * words before the base come in from the left. */
void ku_strip_lay(const float *w, int n, int base, float offset, float area, float margin, ku_strip_line *out);
/* GetNextPageIdx_ and GetPrevPageIdx_ (:1194-1240): the base of the page
 * after `base` (the word the area cuts becomes the first; a word wider than
 * the area is a page of its own), -1 for none; and of the page before it,
 * which ends where this one starts, 0 at the start. */
int ku_strip_next_page(const float *w, int n, int base, float area, float margin);
int ku_strip_prev_page(const float *w, int base, float area, float margin);

/* ---- Controls (ku_controls.c) ------------------------------------------------------ */

/* A row of a controls table: a button, when it acts, and the command. */
typedef struct ku_control ku_control;

/* The KBDUI_IN_* bits the controls follow (a repeat's clock each). */
#define KU_BUTTON_BITS 16

/* A repeat's clock: the time its repeats count from, and how many were made
 * (a new `since` starts the count again). */
typedef struct {
	uint32_t since, done;
} ku_repeat;

/* The Wii Menu's button repeat, for the D-pad and Minus (inputform's
 * updateRepeatInput, 4.3U 0x81426b1c): a held button acts again 29 frames
 * after it went down, then every 9 (483 ms, 150 ms). */
#define KU_REPEAT_FIRST 29
#define KU_REPEAT_NEXT 9

/* The Wii Menu's key repeat, for A held on a key (pctype and cellphonetype's
 * EventHandler::onTiEvent, 4.3U 0x81415c38 and 0x8141b8e0): the key A went
 * down on is pressed again on each frame its flight (frames pointed since A
 * went down on it, or since the pointer came back to it) is at least 30 and a
 * multiple of 9. 30 is not one, so the first is 36 frames on, then every 9
 * (600 ms, 150 ms). Only Backspace and Space (ku_controls.c's repeat_keys),
 * or with kbdui's repeat_typing option every key that types (repeats_held). */
#define KU_KEY_REPEAT_MIN 30
#define KU_KEY_REPEAT_EVERY 9
#define KU_KEY_REPEAT_FIRST \
	((KU_KEY_REPEAT_MIN + KU_KEY_REPEAT_EVERY - 1) / KU_KEY_REPEAT_EVERY * KU_KEY_REPEAT_EVERY)

/* The Wii Menu's arrow repeat, for A held on the text box's scroll arrows
 * (inputform::EventHandler::onTiEvent, 4.3U 0x814274B0): the pointed arrow
 * scrolls again on each frame its flight is over 59 and a multiple of 20:
 * 60 frames on, then every 20 (1 s, 333 ms). */
#define KU_ARROW_REPEAT_FIRST 60
#define KU_ARROW_REPEAT_EVERY 20

/* ---- The config: what a start's options come to (ku_config.c) ------------------------ */

/* The options a start was given (kbdui_options_effective's), as the parts
 * read them: which parts show, which boards may be used, and the flags. */
typedef struct {
	uint32_t parts;        /* bit (1 << KBDUI_PART_*) for each part shown */
	uint32_t boards;       /* bit (1 << kbd_board) for each board that may be used */
	kbd_board first;       /* the board it opens on with no saved one to take */
	uint8_t first_saved;   /* the memo's board first, where the board switch lets it be */
	uint8_t linefeed;      /* the Enter keys show and type a line feed (kbd.multiline) */
	uint8_t digits;        /* digits only (the initial text too) */
	uint8_t dot;           /* with digits, '.' too, and its key */
	uint8_t secret;        /* nothing learned; the text shown masked, a '*' a character */
	uint8_t learn;         /* the words typed are learned (with the strip) */
	uint8_t board_switch;  /* the toolbar's QWERTY / phone pad buttons */
	uint8_t separators;    /* the big box's bars */
	uint8_t space_by_right;
	uint8_t repeat_typing; /* kbdui's own: A held repeats every key that types (ku_controls.c's repeats_held) */
	uint8_t refuse_past_limit; /* kbdui's own: a key past the limit is refused whole (kbd_text.refuse_past_limit) */
	const char *cancel;   /* the toolbar's cancel caption */
	unsigned rows;         /* the row limit, 0 for none */
	uint8_t wrap;          /* the text box breaks its lines at words (ku_wrap.c) */
} ku_config;

/* The config of options o (kbdui_options_effective's, which it calls). */
int ku_config_of(const kbdui_options *o, ku_config *out);

/* ---- The text box's rows (ku_wrap.c) ---------------------------------------------- */

/* One row the text box shows: bytes [start, end) of the text, and what ends
 * it. A line feed that ends a row is not in it (it is byte `end`); the next
 * row starts after it. */
enum {
	KU_ROW_END,    /* the text's end: the last row */
	KU_ROW_LF,     /* a line feed (the text's '\n' at byte end) */
	KU_ROW_WRAP    /* the next character did not fit: the next row starts at byte end */
};

typedef struct {
	uint16_t start, end;
	uint8_t brk;   /* KU_ROW_* */
	/* KU_ROW_WRAP: the next row starts at a word that moved (doWordWrap), not
	 * at a character over the edge (isOverLine). calcCursorPos and
	 * isOverRowLimit tell the two apart. */
	uint8_t word;
} ku_row;

/* At most this many rows: each character starts at most two (an empty one when
 * it is wider than the box), and the last one. */
#define KU_ROWS_MAX (2 * KU_TEXT_BYTES + 1)

/* ---- The keyboard --------------------------------------------------------------- */

struct kbdui {
	const kbdui_art *art;
	lg_layout lay[KBDUI_PARTS];
	uint8_t open[KBDUI_PARTS];
	/* The field's config, from the setting's options (ku_config_of); cfg
	 * points at it while the keyboard is in use. */
	ku_config conf;
	const ku_config *cfg;
	kbdui_setting set;           /* the start's, its options the effective ones */
	int words;                   /* words are predicted and learned (a strip shows them, the text is not secret) */
	char hint[KU_HINT_BYTES];    /* the setting's hint, "" for none */
	char cancel[KU_CANCEL_BYTES];   /* the options' cancel caption: conf.cancel and set.opt.cancel point here */
	kbdui_memo memo;             /* the start's, then what OK or Cancel left (kbdui_memo_get) */

	kbdui_state_t state;
	int suspended;               /* 0, KBDUI_SUSPENDED or KBDUI_SUSPENDED_HIDDEN */
	int ok;                      /* pressed OK */
	char text[KU_TEXT_BYTES];
	kbd k;
	uint32_t now;                /* the clock of this update */
	/* APPEARING and DISAPPEARING (the Menu's memo AppearMemoState and
	 * DisappearMemoState): the clock when the state's t was 0, and the alpha
	 * the parts are shown at now (1 outside them; the caret takes it). */
	uint32_t tr_t0;
	float tr_fade;

	/* The refresh pass. */
	kbd_board under;             /* the board the symbols window opens over */
	int last_board;              /* -1 until the first refresh */
	int modal;                   /* the modal part shown, -1 for none */
	ku_button b[KU_BUTTONS];
	int n;
	int focus;                   /* index in b, -1 for none */
	char focus_name[KBDUI_NAME];    /* kept across refreshes: the focus is found again by name */

	/* The pane the state machine was told is pointed (KU_IN_POINT_IN last). */
	int pt_part;                 /* -1 for none */
	int pt_kind;
	char pt_name[KBDUI_NAME];
	int pt_tint;                 /* its kind had no Focus-IN for it: it is tinted */
	/* When it was pointed, or A last went down on it: its pointed time (the
	 * Menu's flight duration, GUIComponent: counted from point-in, started
	 * again by A) runs from here. Holding A on a strip arrow repeats by it. */
	uint32_t pt_since;
	/* KU_PT_ON: the pointer, if any, is on the focused pane: its pointed time
	 * runs. KU_PT_AWAY: it left the pane or is lost (the remote turned away):
	 * for the Menu's timing it is not on it (no ON_MOVE), so A held on it does
	 * not repeat, and the pointer back on it starts its pointed time again
	 * (onPointIn); the focus is still shown and A presses it. KU_PT_OUT: it is
	 * on no button (over none, or off the picture): the focused pane was told
	 * so (Focus-OUT), nothing is pointed or lit, and A and B press nothing (the
	 * Menu's GUIManager::update sends ON_TRIG only to a pointed component). The
	 * focus is kept for the D-pad, whose next press shows it again; the
	 * pointer on a button again points that one. See kbdui_update. */
	enum { KU_PT_ON, KU_PT_AWAY, KU_PT_OUT } pt;

	int pointer_seen;            /* the caller's pointer was on the screen at the last update */
	float last_x, last_y;        /* the pointer: the focus follows it when it moves */

	/* The buttons (ku_controls.c): the table in charge, the buttons that went
	 * down under it and are still held, and each one's repeat clock (from
	 * when it went down). */
	struct {
		const ku_control *table;
		uint32_t armed;
		ku_repeat button[KU_BUTTON_BITS];
		/* The key A went down on, while A stays held (the Menu's
		 * mbDragging): only it repeats. drag_name "" for none. Its repeats
		 * count from the pointed time (pt_since; a new one, the pointer back
		 * on the key, starts again). */
		int drag_part;
		char drag_name[KBDUI_NAME];
		ku_repeat drag;
		/* A held on a text box arrow: its repeats, on the pointed time too. */
		ku_repeat arrow;
	} ctl;

	ku_player pl;

	/* The parts' own state. */
	struct {
		int caret;               /* code points into what the box shows, -1 for none (the text box or the big box) */
		/* The rows of the text (ku_textbox.c's box_layout, their one
		 * writer): rows of the text laid, laid_n of them, laid out for
		 * laid_part (-1 for none: laid out again at the next ask). nrows is
		 * laid_n for a measured box (ku_box_measured), else 0 (the big box,
		 * or no advance). */
		ku_row rows[KU_ROWS_MAX];
		int nrows, laid_n, laid_part;
		size_t laid_len;
		char laid[KU_TEXT_BYTES];
		/* The text box's window on its rows (ku_textbox.c), the Menu's
		 * inputform::Base: the text pane's line height (getLineHeight), height
		 * and the rows it holds at the last sync; the first row put into the
		 * pane; the scroll, in the pane's units from the first row's top (the
		 * Menu's -mfScrollY, form+0x188), and its 15-frame animation
		 * (util::Animation: a smoothstep from `from` to `to`, started at t0);
		 * follow, the Menu's meScrollFlag (form+0x1B0): an edit or a caret move
		 * since the last calc, the window to be brought to the caret; up and
		 * down, rows above or below the window at rest (isAbleToUp/Down). The
		 * text and caret the last calc saw (ku_snap's). */
		float lh, height;
		int held, first;
		float scroll;
		ku_tween anim;
		int follow;
		int up, down;
		/* The text changed since the start (the letters' mbEdited: their
		 * T_TouchLetter hint goes for good). */
		int edited;
		uint32_t seen_text;
		size_t seen_len, seen_cursor;
	} box;
	struct {
		int tab_last;            /* the lit tab whose pose was settled, -1 for none */
	} phone;
	struct {
		/* KU_CAUSE_* bits for Shift [0] and Caps [1] since the last QWERTY
		 * refresh (ku_qwerty_cause), cleared by it and at each frame's start. */
		uint8_t cause[2];
	} qwerty;
	struct {
		/* The Menu's UITextArea: the first candidate at rest (mnBaseIdx), the
		 * scroll's offset in the area's units (mfXOffset, 0 at rest), and the
		 * line laid out from them. */
		int base;
		float offset;
		ku_strip_line line;
		int left, right;         /* the arrows shown: set at rest only (updateDisplay) */
		/* A scroll between pages: the offset eases to the next page's; at the
		 * end the base moves by scroll_diff and the offset is 0
		 * (StartScrollToIdx, onAnmEvent). */
		ku_tween scroll;
		int scroll_diff;
		/* The list laid out: each candidate as the strip writes it and its
		 * width in the area's units. A new list starts again at its first. */
		int count;
		char shown[KBD_CANDIDATES][KU_STRIP_WORD_BYTES];
		float w[KBD_CANDIDATES];
		int last_predict;
	} strip;
	struct {
		int cur;                 /* KBDUI_DICT_* in use, -1 without dicts */
		int at_start;            /* cur as the start chose it: the memo changes only when the user picks another */
		int phase;               /* KU_DICT_* */
		char back[KBDUI_NAME];      /* the focus it gives back when it closes (the Eng button) */
	} dict;

	/* The feedback waiting for the app (kbdui_feedback_next): a ring, the
	 * oldest at head. */
	struct {
		kbdui_feedback q[KBDUI_FEEDBACK_MAX];
		int head, count;
	} fb;
};

/* ku_memo.c: the memo the start takes (the setting's, else the defaults, each
 * value checked), and what the user leaves of it at OK or Cancel (only what
 * the field lets the user change). */
void ku_memo_start(kbdui *ui, const kbdui_memo *given);
void ku_memo_take(kbdui *ui);
/* The memo's prediction counts here: the field predicts, from a dictionary
 * with a word list (without one kbd starts with prediction off, and the
 * user's choice is kept for a keyboard that has one). */
int ku_memo_predicts(const kbdui *ui);

/* ku_controls.c: one frame's buttons (in may be NULL) by the table of the
 * setting's controls, or the dialog's while one is modal (under the Menu's,
 * while any window is, the symbols window too): the KBDUI_EV_*
 * bits of what it did (the focus moved, a button pressed), and kbd's event
 * merged into *ev. */
int ku_controls_run(kbdui *ui, const kbdui_input *in, int *ev);
/* Every button counts as up again (no repeat, no held Shift): a start, a suspend. */
void ku_controls_reset(kbdui *ui);

/* ku_core.c */
lg_layout *ku_layout(kbdui *ui, int part);
/* Not open: HIDDEN, or HIDDEN_AFTER_DISAPPEAR until the caller stops it. Nothing shows, takes input or answers a
 * query then. */
int ku_hidden(const kbdui *ui);
/* kbd's events of one frame merged: OK or Cancel win over a change, a change over nothing. */
int ku_merge(int a, int b);
/* Action a, within what the config allows (ku_action_allowed) and the row limit: a kbd event. */
int ku_act(kbdui *ui, kbd_action a);
/* Presses button i (its Pushed animation, then what it does): a kbd event. back: a key pressed
 * the other way (kbd_press_back). */
int ku_press_button(kbdui *ui, int i, int back);
/* Part p's buttons take no press now (ku_part.busy). */
int ku_busy(const kbdui *ui, int p);
/* The focus to button i (a refresh) and its KBDUI_FB_FOCUS (by_pointer its arg): KBDUI_EV_FOCUS, or 0 when it is
 * already there or there is none. */
int ku_set_focus(kbdui *ui, int i, int by_pointer);
/* The modal part when it is a dialog (it has a cancel), else NULL. */
const ku_part *ku_dialog(const kbdui *ui);
/* The config lets action a do something here: a board it allows, the
 * dictionary dialog, prediction. A part leaves out (and hides) the buttons
 * of actions it does not. */
int ku_action_allowed(const kbdui *ui, kbd_action a);
/* The focus is shown as pointed (Focus-IN): only while VISIBLE and not
 * suspended (not while the keyboard appears or disappears). */
int ku_pointing(const kbdui *ui);
/* Two units: lytgx's world, the screen (the projection: the plane widened by
 * the layout's stretch at 16:9, lg_set_aspect), and the layouts' plane
 * (KBDUI_W x KBDUI_H over the whole picture), which the API speaks. Only x
 * differs. A world rectangle of layout l in the plane: */
lg_rect ku_plane_rect(const lg_layout *l, lg_rect r);
int ku_part_shown(const kbdui *ui, int part);
/* Board b's keys as the keyboard's shift and page show them: the count. */
int ku_board_keys(const kbdui *ui, kbd_board b, const kbd_key **keys);
/* The Eng button's label: the dictionary in use's ("Eng", "Fra", "Esp" as the
 * US Wii writes them), KU_LABEL_NO_DICT when it has no word list. */
const char *ku_lang_label(const kbdui *ui);
#define KU_LABEL_NO_DICT "---"
/* Text pane `fmt` % i of a layout. */
void ku_textf(lg_layout *l, const char *fmt, int i, const char *s);
/* Hides each pane of a list. */
void ku_hide_all(lg_layout *l, const char *const *names, int count);
/* A board's button that is no key of kbd's board: its pane, kind (KU_K_*) and action. */
typedef struct {
	const char *pane;
	int kind;
	kbd_action act;
} ku_own;
/* Each own button of part: put at rest first on a new board (fresh), then added when the config allows its action
 * (ku_action_allowed), else hidden (More without the symbols, Enter without line feeds). */
void ku_own_buttons(kbdui *ui, int part, const ku_own *own, int n, int fresh);

/* What the US Wii writes on the symbols button (recording 2026-11-27). */
#define KU_LABEL_OTHERS "More"

/* ku_qwerty.c: why Shift or Caps changed (a ku_qwerty_cause bit): its own key
 * was pressed (the Menu's event 11 when that turns it off), or B went down
 * (event 10 even when Shift is lit already). Anything else that turns one off
 * is the quiet event 5. */
enum { KU_CAUSE_KEY = 1, KU_CAUSE_B = 2 };
/* Notes cause for action a (KBD_SHIFT or KBD_CAPS; others are ignored): the
 * next QWERTY refresh plays the toggle's animation by it. */
void ku_qwerty_cause(kbdui *ui, int a, int cause);

/* ku_focus.c */
/* Adds the button `name` of part's layout, unless another part is modal or
 * the pane is missing: the button, or NULL. */
ku_button *ku_button_add(kbdui *ui, int part, const char *name, int kind, ku_press press, int arg);
void ku_button_addf(kbdui *ui, int part, const char *fmt, int i, int kind, ku_press press, int arg);
/* The button's visual's rectangle in the plane (the layout laid out first),
 * cut to its `within` pane's. */
lg_rect ku_button_rect(const ku_button *b, lg_layout *l);
/* Its centre. */
void ku_button_centre(const ku_button *b, lg_layout *l, float *x, float *y);
/* After a refresh: the focus found again by name, else `first`, else the
 * first button; when it changed, KU_IN_POINT_OUT for the pane pointed before
 * and KU_IN_POINT_IN for it (only while ku_pointing), the tint when its
 * kind has no Focus-IN. */
void ku_focus_resolve(kbdui *ui, const char *first);
/* The nearest button that way from the focused one (dx, dy one of -1, 0, 1), -1 for none. */
int ku_focus_step(kbdui *ui, int dx, int dy);
/* The top button under (x, y) of the plane, -1 for none: the point is taken
 * to the screen as the panes are, and tested on the hit panes there. */
int ku_focus_hit(kbdui *ui, float x, float y);
/* Part's animations were cleared: its panes are at rest, and the pointed pane
 * is forgotten if it is one of them (the next resolve points it again).
 * part -1: every part. */
void ku_focus_forget(kbdui *ui, int part);
/* Nothing is pointed; tell: the pointed pane plays its KU_IN_POINT_OUT first. */
void ku_unpoint(kbdui *ui, int tell);

/* ku_textbox.c, for the text box and the big box. */
/* The text pane of both boxes (fs_VK_textBox_a and fs_VK_textBox_b). */
#define KU_BOX_TEXT "T_2l_TextBox"
/* Their title text: the hint (kbdui_setting.hint), over the text's place. */
#define KU_BOX_HINT "T_title_text"
/* What a secret field (KBDUI_PRESET_PIN) shows for each character: an asterisk.
 * The recording of 2026-11-27 has no secret field; the Wii's parental PIN
 * field is described as asterisks, and the system font (wbf1.brfna) has the
 * glyph (advance 18 against a digit's 20). */
#define KU_SECRET_CHAR 0x2Au
/* The text of part's box as the config shows it, the caret noted, and the
 * hint while the text is empty. */
void ku_box_sync(kbdui *ui, int part);
/* part's layout, then the caret (cut to the text pane: the Menu draws it
 * inside the box's scissor). */
int ku_box_draw(kbdui *ui, int part, ku_op *ops, int max);
/* A start: the window at the text's first row, nothing following the caret
 * (the Menu's prefilled open shows rows 1-2, the caret below them unseen,
 * until the first edit or caret move), no scroll running. */
void ku_box_reset(kbdui *ui);
/* The text box's calc after a frame's input (the Menu's Base::calc
 * 0x8141F070 after updateInput): the scroll's animation on, else the window
 * brought to the caret's row when an edit or a caret move asked for it
 * (autoScroll 0x81420CA8: the fewest whole rows, 15 frames, KBDUI_FB_SCROLL),
 * and the arrows' up and down at rest, each change a SHOW or HIDE to its
 * arrow (LayoutByNW4R::calc 0x814261A0). 1 when the box shows something
 * else or an arrow came or went (refresh), else 0. */
int ku_box_calc(kbdui *ui);
/* An arrow's press (onTiEvent 0x814274B0, command 0x18 to doScroll
 * 0x81420B90): one row up (dir -1) or down (1) when there are rows that way
 * and no scroll runs, over 15 frames, KBDUI_FB_SCROLL dir; the caret stays.
 * A kbd event. */
int ku_box_scroll(kbdui *ui, int dir);
/* There are rows that way (dir -1 up, 1 down): the arrow takes a press. */
int ku_box_can_scroll(const kbdui *ui, int dir);
/* Up (dir -1) or Down (1) by the box's displayed rows (moveCursorUp
 * 0x814226C8, moveCursorDown 0x81422828), else (no rows to move by) by the
 * text's lines (KBD_UP, KBD_DOWN): a kbd event. */
int ku_box_row_move(kbdui *ui, int dir);
/* The text lays out into more rows than the field's limit (the text box's
 * rows, else its lines): 1 and in *at where the Menu's isOverRowLimit
 * (0x8142706C) cuts it, else 0. */
int ku_box_over(kbdui *ui, size_t *at);
/* kbd_text.over for refuse_past_limit (ctx: the kbdui): the rows the text
 * lays out into when that is past the field's limit, else 0. */
unsigned ku_box_past(void *ctx, const kbd_text *t);

/* ku_wrap.c: the text box's rows (ku_row, above), as the Wii Menu's input
 * form lays its text out (textinput::inputform::Base, 4.3U:
 * doBeforeDrawProcess 0x8141FAB0, doWordWrap 0x8141F690, isOverLine
 * 0x8141F9E4; the research note word_wrap_2026-12-07.md). */

/* The pen's advance over code point `code`, in the units of the box's width. */
typedef float (*ku_advance_fn)(void *ctx, uint32_t code);

/* Where the Menu's pen starts each row, in the box's own units: one unit
 * in (draw and doLineFeed set the cursor to the text pane's scale, 1). */
#define KU_ROW_X0 1.0f

/* Lays the UTF-8 text s (len bytes) out into the rows the Menu draws in a
 * box `width` wide:
 *   - a line feed ends its row;
 *   - a character whose advance would take the pen to the box's edge or past
 *     it starts a new row (isOverLine, word wrap or not);
 *   - with wrap, at the start of each word (a run up to a space or a line
 *     feed) the word goes to a new row when it does not fit what is left of
 *     its row and is no wider than the box (doWordWrap). A word wider than the
 *     box stays and breaks at the character. A word with a hyphen after its
 *     first character breaks after the hyphen instead of moving, and a part
 *     after a hyphen moves even when it is wider than the box. A word with
 *     "http://" or "https://" at its start or after a character that is no
 *     ASCII letter or digit (findURL) never moves. The space before a moved
 *     word stays at the end of the row before.
 * mask (not 0): every character is laid out as that one (a secret field's).
 * adv NULL: nothing is measured, only the line feeds break. Returns the
 * number of rows (at least 1); the first max of them are stored. */
int ku_wrap_rows(const char *s, size_t len, uint32_t mask, float width, int wrap, ku_advance_fn adv, void *ctx,
                 ku_row *rows, int max);

/* Calls counted since the start, every keyboard's together, for a host
 * test's per-frame figures (lytgx's lg_count holds the layouts'):
 * kbdui_update, refresh (ku_core.c) and ku_wrap_rows. A caller may zero it. */
typedef struct {
	unsigned long update, refresh, wrap;
} ku_counts;
extern ku_counts ku_count;

/* part's text pane when its box lays its text out in measured rows (a rows
 * part, the art's advance), else NULL: the text's lines. */
lg_pane *ku_box_measured(kbdui *ui, int part);
/* The rows of the text in part's box as kbdui draws them: the Menu's in the
 * normal text box with the art's advance (at words with the config's wrap,
 * at the character without it), the text's lines otherwise (the big box, or
 * no advance: kbdui then draws a line as one row). The count, the first max
 * stored. */
int ku_box_rows(kbdui *ui, int part, ku_row *rows, int max);
/* The row the caret before byte `at` of the text stands on: the row that
 * holds that character (a line feed is held by the row it ends), or for the
 * text's end the last row. */
int ku_row_of(const ku_row *rows, int n, size_t at);
/* Where the pen is before byte `at` of row `row` of part's box (from
 * KU_ROW_X0, the advances ku_box_rows measures with): the Menu's cursorX. */
float ku_box_pen(kbdui *ui, int part, const ku_row *row, size_t at);
/* The caret a point x across row `row` stands for (calcCursorPos 0x81420618
 * with y in that row): the character under x, or after it when x is past its
 * middle; past the row's last character the row's end: a line feed's own
 * byte, the text's end, the character that did not fit (isOverLine), or for a
 * word that moved (doWordWrap) the character before it (the space that ends
 * the row). */
size_t ku_box_pos(kbdui *ui, int part, const ku_row *row, float x);
/* rows (n of part's box) over `limit` rows: 1, and in *at where
 * isOverRowLimit cuts the text: the line feed that ends row limit (it and all
 * after it), the character that went over the edge, or for a word that moved
 * the part of it that still fits the row; 0 when it fits. */
int ku_box_cut(kbdui *ui, int part, const ku_row *rows, int n, unsigned limit, size_t *at);
/* ku_feedback.c: the events for the app's sounds and rumble. A command (a
 * button's row in ku_controls.c) takes a snapshot of what the user can see
 * changing, runs, and says what it asked for; the events come from what
 * changed, read in the light of what was asked. */
typedef enum {
	KU_ASK_NONE,       /* nothing to be refused: the changes alone speak (Shift, a board, a page) */
	KU_ASK_INPUT,      /* a character, a space or a line feed: TYPE, and REFUSED after it when the text took none */
	KU_ASK_MODE,       /* a phone tab, or + on the phone pad: MODE, changed or not */
	KU_ASK_DELETE,     /* a backspace: DELETE, or REFUSED */
	KU_ASK_CARET,      /* a caret move: CARET, or CARET_EDGE */
	KU_ASK_WORD,       /* a candidate (a pick, T9's next): WORD */
	KU_ASK_DICT        /* a dictionary's toggle: DICT */
} ku_ask;

typedef struct {
	uint32_t text;     /* a hash of the text (a phone key's next letter changes no length) */
	size_t len, cursor;
	unsigned limit_hits;   /* kbd_text.limit_hits: the limit cut the text back or refused it */
	int board, layer, mode, page, predict, scrolling, dict_phase;
} ku_snap;

void ku_snap_take(const kbdui *ui, ku_snap *s);
/* What pressing button b asks for. */
ku_ask ku_ask_button(const kbdui *ui, const ku_button *b);
/* What action a asks for. */
ku_ask ku_ask_action(const kbdui *ui, kbd_action a);
/* The events of a command that asked for `ask`, from what changed since `before`. */
void ku_feedback_after(kbdui *ui, const ku_snap *before, ku_ask ask);
/* One event at the queue's end; the oldest goes when it is full. */
void ku_feedback_push(kbdui *ui, kbdui_fb_kind kind, int arg);
/* The queue emptied (a start). */
void ku_feedback_clear(kbdui *ui);

/* ku_strip.c: the strip's arrows. A press scrolls a page that way when there
 * is more to see (LayoutByNW4R::onRight/LeftPageScroll): KBD_EV_CHANGED, or
 * KBD_EV_NONE. */
int ku_strip_page(kbdui *ui, int dir);
/* A held on an arrow scrolls again now (UIButton::onGUIEvent's hold, as
 * decompiled: no scroll running, and the arrow's pointed time in frames not a
 * multiple of 20). */
int ku_strip_repeat(const kbdui *ui);

/* The Wii's colours the files do not hold (the Menu sets them in code). */
#define KU_FOCUS_TINT 0x8CC0FFFFu   /* a focused pane with no Focus-IN animation: light blue */

#endif
