/*
 * kbd.h - the keyboard SDK's core: text editing, the US boards, the phone pad
 * (multi-tap and T9) and word prediction from the Wii's own dictionaries.
 * Public domain. KBD_VERSION below.
 *
 * Plain C99 with no libogc: the on-screen renderer and the USB keyboard feed
 * this core, and tests/host/test_kbd.py runs it on a PC.
 *
 *   kbd_dict    a Wii eZiText dictionary (.zsd, .znd), read in place
 *   kbd_learned the words this user types, saved on the SD card
 *   kbd_lexicon the word sources a keyboard predicts from
 *   kbd_text    a UTF-8 text buffer with a cursor
 *   kbd         a keyboard: boards, shift, phone pad, candidates
 *
 * Text is UTF-8 (any Unicode character, kbd_utf8_get); the words predicted
 * and learned are BMP code points inside.
 *
 * Memory: nothing is allocated but a few short-lived buffers (the learned
 * words' file, kbd_text.over's copy); every structure is the caller's, and
 * a dictionary is read in place, so its bytes must outlive it. Threads: no
 * locks and no globals that change; one keyboard (and its lexicon's
 * learned words) belongs to one thread at a time.
 */

#ifndef KBD_H
#define KBD_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define KBD_VERSION "0.5.1"

enum {
	KBD_OK = 0,
	KBD_E_FORMAT = -1,   /* not the expected file, or damaged */
	KBD_E_SHORT = -2,    /* an offset or size runs past the end */
	KBD_E_SPACE = -3,    /* the output (or the text buffer) is full */
	KBD_E_NOTFOUND = -4, /* no such record, word, key or file; nothing to delete */
	KBD_E_IO = -5        /* a file could not be read or written, or no memory for it */
};

#define KBD_WORD_MAX 32                      /* letters in a word */
#define KBD_WORD_BYTES (3 * KBD_WORD_MAX + 1) /* as UTF-8, with the NUL */
#define KBD_LETTERS_MAX 128                  /* a dictionary's alphabet */
#define KBD_NO_KEY 0xFF                      /* a letter on no phone key */

/* ---- Characters ---------------------------------------------------------- */

/* UTF-8, strict both ways: any Unicode scalar value (U+0000-U+10FFFF but the
 * surrogates), 1-4 bytes, shortest form. kbd_text takes nothing else
 * (lytgx draws bad bytes as U+FFFD; valid text decodes the same in both). */
/* One code point: the bytes used, or 0 for a bad sequence or n == 0. */
int kbd_utf8_get(const char *s, size_t n, uint32_t *cp);
/* Writes cp (no NUL; out has room for 4): the bytes written (1-4), or 0 for
 * an invalid cp. */
int kbd_utf8_put(uint32_t cp, char *out);

/* Case of one code point. Latin-1 and Latin Extended-A, the letters of the
 * Wii's European dictionaries, change; every other code point comes back as
 * it is. */
uint32_t kbd_lower(uint32_t cp);
uint32_t kbd_upper(uint32_t cp);
/* Lower case without accents (é -> e, Ä -> a): what typed text matches on. */
uint32_t kbd_fold(uint32_t cp);
/* A letter, digit, apostrophe or hyphen: the characters a word is made of. */
int kbd_is_word_char(uint32_t cp);
/* The US phone key (0-9) of a character, or KBD_NO_KEY. */
int kbd_us_key(uint32_t cp);

/* ---- Dictionaries ---------------------------------------------------------- */

/* A DAWG of words (one section of a .zsd). Empty when letters == 0. */
typedef struct {
	const uint8_t *d;       /* the whole file */
	uint32_t graph, end;    /* the first cell and the section's end */
	int letters;
	uint16_t alpha[KBD_LETTERS_MAX];  /* code point of each letter index */
	uint8_t key[KBD_LETTERS_MAX];     /* its phone key 0-9, or KBD_NO_KEY */
} kbd_dawg;

/* A system dictionary, eZTSystem*.zsd (sd:/wiimenu/keyboard/dict/). */
typedef struct {
	kbd_dawg words;     /* every word, lower case */
	kbd_dawg suffixes;  /* endings: 's 'll .com (English), -moi (French) */
	kbd_dawg prefixes;  /* elisions: l' qu' dell' (French, Spanish, Italian) */
	const uint8_t *blocked;   /* the profanity list: u8 length + Latin-1 */
	uint32_t blocked_count, blocked_size;
	const uint8_t *taps;      /* multi-tap cycles, 0-9 lower then upper */
	uint32_t taps_size;
} kbd_dict;

/* Nintendo's extra words, eZTNintendo*.znd: a count, offsets, UTF-16BE words. */
typedef struct {
	const uint8_t *d;
	uint32_t size, count;
} kbd_words;

/* Opens a .zsd (size bytes at data, read in place: keep them while z is
 * used). The word list is required; the suffixes, prefixes, blocked words
 * and multi-tap cycles are used when the file has them. KBD_OK,
 * KBD_E_FORMAT (not a .zsd), KBD_E_SHORT (a section runs past the end); do
 * not predict from z after an error. */
int kbd_dict_open(kbd_dict *z, const void *data, size_t size);
/* Opens a .znd word list in place, as kbd_dict_open: KBD_OK, KBD_E_FORMAT
 * or KBD_E_SHORT. */
int kbd_words_open(kbd_words *w, const void *data, size_t size);
/* Word i of a .znd list as code points (at most max): its length, or
 * KBD_E_NOTFOUND (no word i), KBD_E_SPACE (longer than max), KBD_E_FORMAT or
 * KBD_E_SHORT (damaged). */
int kbd_words_get(const kbd_words *w, uint32_t i, uint16_t *out, int max);
/* Blocked word i (the watermark left out) as code points: its length, or
 * KBD_E_NOTFOUND, KBD_E_SPACE as kbd_words_get. */
int kbd_dict_blocked(const kbd_dict *z, uint32_t i, uint16_t *out, int max);
/* The characters phone key 0-9 cycles through, lower or upper case: how
 * many, KBD_E_NOTFOUND (no cycles in the file, or key out of range) or
 * KBD_E_SPACE (more than max). */
int kbd_dict_taps(const kbd_dict *z, int key, int upper, uint16_t *out, int max);

/* ---- Learned words --------------------------------------------------------- */

/* Words a table keeps. To change it, define it the same for the library's
 * build and every file that includes kbd.h (the table is inline). */
#ifndef KBD_LEARNED_MAX
#define KBD_LEARNED_MAX 256
#endif

typedef struct {
	char word[KBD_WORD_BYTES];  /* as the user typed it */
	uint16_t uses;
	uint32_t last;              /* kbd_learned.clock when last used */
} kbd_learned_word;

/* The words one user types, most used first in predictions. A word the
 * table has no room for replaces the least used (the oldest of those). */
typedef struct {
	kbd_learned_word w[KBD_LEARNED_MAX];
	int count;
	uint32_t clock;   /* moves at each learn and unlearn: the table needs saving when it moved */
} kbd_learned;

/* An empty table. */
void kbd_learned_init(kbd_learned *h);
/* One more use of word (UTF-8, word characters of the BMP only, at most
 * KBD_WORD_MAX of them), matched without case; the spelling with fewer
 * capitals is kept. KBD_OK, or KBD_E_FORMAT for anything that is no word. */
int kbd_learn(kbd_learned *h, const char *word);
/* The word (without case) out of the table: KBD_OK, or KBD_E_NOTFOUND. */
int kbd_unlearn(kbd_learned *h, const char *word);
/* Text form, one "uses last word" line each. load replaces the table with
 * the n bytes of text (lines that do not parse and repeats left out; always
 * KBD_OK). save writes it to out with a NUL when there is room: the bytes
 * written without the NUL, or KBD_E_SPACE when size is too small. */
int kbd_learned_load(kbd_learned *h, const char *text, size_t n);
long kbd_learned_save(const kbd_learned *h, char *out, size_t size);
/* The text form in a file, through kbd_file_read and kbd_file_write (a .part
 * a cut-off save left is read too). load reads at most KBD_LEARNED_FILE_MAX
 * bytes, an empty table without the file: KBD_OK, KBD_E_NOTFOUND (no file),
 * KBD_E_IO (not read, or no memory). save: KBD_OK, KBD_E_IO or KBD_E_SPACE.
 * Each allocates a KBD_LEARNED_FILE_MAX buffer for the call. The default is
 * 256 bytes a word, room for a full table (a line is at most 114 bytes). */
#ifndef KBD_LEARNED_FILE_MAX
#define KBD_LEARNED_FILE_MAX (KBD_LEARNED_MAX * 256)
#endif
int kbd_learned_load_file(kbd_learned *h, const char *path);
int kbd_learned_save_file(const kbd_learned *h, const char *path);

/* ---- Files ----------------------------------------------------------------- */

/* A small file saved so a power cut cannot lose it (kbd_file.c, stdio): the
 * whole of it is written to "<path>.part", then put in place, so a cut leaves
 * the old file or the new one, or between the two steps only the .part.
 * A path may be KBD_PATH_MAX bytes long (without its NUL); a longer one
 * cannot be saved (KBD_E_IO) and its .part is not looked for. */
#define KBD_PATH_MAX 256
/* The file read into buf, at most max bytes; without it, the .part a cut-off
 * save left (*part = 1; part may be NULL). The bytes read, KBD_E_NOTFOUND
 * when neither file is there, KBD_E_IO when one is and cannot be read. */
long kbd_file_read(const char *path, void *buf, size_t max, int *part);
/* n bytes written whole to "<path>.part", then put in place: KBD_OK or KBD_E_IO. */
int kbd_file_write(const char *path, const void *data, size_t n);

/* ---- Prediction ------------------------------------------------------------ */

#define KBD_EXTRA_MAX 4   /* extra word lists a lexicon takes */

/* Where words come from. Any source may be absent (NULL); each must live as
 * long as the lexicon is used. */
typedef struct {
	const kbd_dict *dict;
	const kbd_words *extra[KBD_EXTRA_MAX];
	int extras;
	const kbd_learned *learned;
	int blocked_words;  /* 0: never suggest the dictionary's blocked words */
} kbd_lexicon;

enum { KBD_FROM_DICT, KBD_FROM_EXTRA, KBD_FROM_LEARNED, KBD_FROM_BLOCKED };

typedef struct {
	char word[KBD_WORD_BYTES];
	uint8_t letters;
	uint8_t exact;     /* as long as what was typed (else a completion) */
	uint8_t from;      /* KBD_FROM_* */
	uint16_t uses;     /* from the learned words */
	uint32_t order;    /* the order found in: the dictionary's own order */
} kbd_candidate;

/* What was typed: letters (QWERTY) or phone keys 0-9 (T9). */
typedef struct {
	uint16_t text[KBD_WORD_MAX];
	uint8_t keys[KBD_WORD_MAX];
	int len;
	int by_keys;      /* match keys[] instead of text[] */
	int completions;  /* also words longer than len */
	int letter_case;  /* KBD_CASE_*: how to write the candidates */
} kbd_query;

enum { KBD_CASE_LOWER, KBD_CASE_INITIAL, KBD_CASE_UPPER };

/* The best candidates, best first: as long as what was typed before longer,
 * then the user's most used, then the shortest, then the dictionary's order
 * (most common first within one key sequence). Returns how many (0 to max;
 * 0 for a query of no letters or more than KBD_WORD_MAX). A damaged
 * dictionary gives fewer candidates, never a read outside it, and each
 * search stops after 2 MB of reads. */
int kbd_predict(const kbd_lexicon *lx, const kbd_query *q, kbd_candidate *out, int max);
/* The phone key of a character for this lexicon (lx may be NULL): the
 * dictionary's, else US; KBD_NO_KEY for none. */
int kbd_key_of(const kbd_lexicon *lx, uint32_t cp);
/* The characters phone key 0-9 cycles through: the dictionary's, else US
 * (lx may be NULL). How many, or KBD_E_NOTFOUND, KBD_E_SPACE as
 * kbd_dict_taps. */
int kbd_taps(const kbd_lexicon *lx, int key, int upper, uint16_t *out, int max);

/* ---- Text ------------------------------------------------------------------ */

typedef struct kbd_text {
	char *buf;          /* the caller's buffer: UTF-8, NUL-terminated */
	size_t cap;         /* its size in bytes */
	size_t len;         /* bytes in use */
	size_t cursor;      /* a byte offset on a character boundary */
	size_t max_chars;   /* 0: only the buffer limits it */
	int digits;         /* a number field: only the digits 0-9 go in */
	int dot;            /* with digits: '.' goes in too (an IP address) */
	/* A change that would go past the limit (cap - 1 bytes, max_chars):
	 * 0, the Wii Menu's rule: it goes in, then the text is cut back to the
	 *    limit at its end, a whole character at a time. Typed mid-text, the
	 *    new character stays and the last one falls off; at the end the new
	 *    one is cut (the text stays as it was: KBD_E_SPACE).
	 * 1: refused whole, the text as it was (KBD_E_SPACE), when it would take
	 *    the text past the limit or further past it (a text set longer than
	 *    max_chars). A change that leaves such a text no longer goes in uncut,
	 *    so a Backspace deletes it back under the limit. */
	int refuse_past_limit;
	/* A limit of the caller's, with refuse_past_limit only (NULL: none): how
	 * far past it text t is, 0 when it is not (kbdui: the rows past its row
	 * limit). A change that makes it larger is refused whole, as above. It is
	 * called on the text before a change and after it, changed in place. */
	unsigned (*over)(void *ctx, const struct kbd_text *t);
	void *over_ctx;
	unsigned limit_hits;   /* counts the changes a limit cut back or refused (kbd_cut's too): a UI's "full" cue */
} kbd_text;

/* The text set to `initial`, put in as typed, a character at a time: a digits
 * field leaves out what it refuses, and the limits stop it. The limits are
 * t's already (set them, or zero t, first). KBD_OK,
 * KBD_E_SPACE when the limit stopped it, KBD_E_FORMAT when it left some out. */
int kbd_text_init(kbd_text *t, char *buf, size_t cap, const char *initial);
/* The characters (code points) in the text. */
size_t kbd_text_chars(const kbd_text *t);
/* Code point cp typed at the cursor (kbd_text_replace): KBD_OK, KBD_E_SPACE,
 * or KBD_E_FORMAT (an invalid cp, or a non-digit in a digits field). */
int kbd_text_insert(kbd_text *t, uint32_t cp);
/* Replaces the bytes [from, cursor) with UTF-8 s; the cursor goes after it
 * (after what is left of it, when the limit cut into s). KBD_OK when the
 * text changed, KBD_E_SPACE when the limit left it as it was (see
 * refuse_past_limit), KBD_E_FORMAT for bad UTF-8 or a non-digit in a digits
 * field. Every kbd function that types goes through here. */
int kbd_text_replace(kbd_text *t, size_t from, const char *s);
/* The character before (backspace) or at (delete) the cursor removed:
 * KBD_OK, or KBD_E_NOTFOUND when there is none (a limit's over hook can
 * still refuse it: KBD_E_SPACE). */
int kbd_text_backspace(kbd_text *t);
int kbd_text_delete(kbd_text *t);
/* The cursor one character left or right, to the start or the end; it
 * stays at an edge. */
void kbd_text_left(kbd_text *t);
void kbd_text_right(kbd_text *t);
void kbd_text_home(kbd_text *t);
void kbd_text_end(kbd_text *t);
/* The line before or after the cursor's (lines end at '\n'), in the same column
 * (characters from the line's start), or that line's end if it is shorter. On
 * the first (last) line the cursor stays. */
void kbd_text_up(kbd_text *t);
void kbd_text_down(kbd_text *t);
/* Where the word that ends at the cursor starts (== cursor if none). */
size_t kbd_text_word_start(const kbd_text *t);
/* The cursor to byte `at` (the end when past it, back to a character's start). */
void kbd_text_set_cursor(kbd_text *t, size_t at);
/* The text cut at byte `len` (back to a character's start), the cursor no
 * further than its new end: KBD_OK, or KBD_E_NOTFOUND when it is no longer. */
int kbd_text_truncate(kbd_text *t, size_t len);

/* ---- The keyboard ---------------------------------------------------------- */

typedef enum {
	KBD_QWERTY, KBD_SYMBOLS, KBD_PHONE,
	KBD_DIGITS        /* the number entry (Address Book): 1-9, 0, backspace, '.' */
} kbd_board;

#define KBD_SYMBOL_PAGES 10   /* the symbols window: 10 pages of 5 x 4, "n/10" */

/* The phone pad's four tabs, in the Wii's order. */
enum {
	KBD_MODE_INITIAL,   /* Abc: a capital first letter, then lower case (again after a space) */
	KBD_MODE_LOWER,     /* abc */
	KBD_MODE_UPPER,     /* ABC */
	KBD_MODE_123,       /* digits only: the keys type 1-9 and 0 */
	KBD_MODES
};

/* What a key or a USB key does besides typing a character. */
typedef enum {
	KBD_NONE,
	KBD_BACKSPACE, KBD_DELETE, KBD_ENTER, KBD_SPACE,
	KBD_LEFT, KBD_RIGHT, KBD_HOME, KBD_END,
	KBD_SHIFT,        /* QWERTY: the next key from the Shift layer, Caps off; again: off */
	KBD_CAPS,         /* QWERTY: Caps lock on or off (the Caps layers), Shift off */
	KBD_TO_QWERTY, KBD_TO_SYMBOLS, KBD_TO_PHONE, KBD_TO_DIGITS,
	KBD_NEXT_PAGE,    /* symbols: the next page, 10 then 1 again */
	KBD_PREV_PAGE,    /* symbols: the page before, 1 then 10 */
	KBD_LANGUAGE,     /* the Eng key: does nothing here, the UI shows its dictionary dialog */
	KBD_PREDICT,      /* prediction on or off: T9 on the phone pad, completions on QWERTY */
	KBD_NEXT_WORD,    /* T9: the next candidate */
	KBD_ACCEPT,       /* OK: the text is done */
	KBD_DISMISS,      /* Cancel */
	KBD_UP, KBD_DOWN  /* the cursor to the line before or after, same column (kbd_text_up) */
} kbd_action;

/* A key on a board: a character, or an action when ch == 0. */
typedef struct {
	uint32_t ch;
	kbd_action act;
	int phone;        /* phone pad: the key's digit 0-9, else -1 */
} kbd_key;

/* The QWERTY board's layers: the Wii Menu's four characters a key (tiPkData). Caps
 * changes the letters only; Shift gives capitals and the shifted punctuation; Shift
 * with Caps gives small letters and the shifted punctuation. The bits: Caps 1, Shift 2. */
enum {
	KBD_LAYER_PLAIN,
	KBD_LAYER_CAPS,
	KBD_LAYER_SHIFT,
	KBD_LAYER_SHIFT_CAPS,
	KBD_LAYERS
};

/* Board keys, in the order of the Wii's panes (T_key_00.., T_SGNkey_00..).
 *   QWERTY   50 keys of layer KBD_LAYER_*, T_key_00-49. T_key_41-43 are empty (ch 0,
 *            act KBD_NONE): hide them. Caps, Shift, Space, Back and Enter are not keys
 *            of the board: use kbd_do.
 *   SYMBOLS  20 keys of page 0-9 (KBD_SYMBOL_PAGES); the page arrows are KBD_PREV_PAGE/NEXT_PAGE.
 *   PHONE    12 keys: 0-8 are 1-9, 9 is Eng (KBD_LANGUAGE), 10 is 0, 11 is More (KBD_TO_SYMBOLS).
 *   DIGITS   12 keys: 0-8 are 1-9 (W_CPkey_00-08), 9 is 0 (W_CPkey_10), 10 is backspace,
 *            11 is '.' (W_CPkey_11; only a field with kbd_text.dot takes it).
 * The layer counts on QWERTY only, the page on SYMBOLS only. Returns the count; an out
 * of range layer shows the plain one, an out of range page page 0. */
int kbd_board_keys(kbd_board b, int layer, int page, const kbd_key **keys);
/* How many symbol pages there are (KBD_SYMBOL_PAGES), for the "n/10" text: page + 1. */
int kbd_symbol_pages(void);

/* What an input did (kbd_press, kbd_do and the others): nothing (refused,
 * or nothing to do), changed the text, the board or the candidates (redraw),
 * or ended the field with OK or Cancel. */
enum { KBD_EV_NONE, KBD_EV_CHANGED, KBD_EV_OK, KBD_EV_CANCEL };
/* kbd.composing: a multi-tap letter or a T9 word being formed. */
enum { KBD_PHONE_TAP = 1, KBD_PHONE_T9 };

#define KBD_CANDIDATES 8   /* candidates a keyboard keeps (kbd.cand) */
/* Multi-tap: a pause this long ends the letter. The Wii Menu's phone pad ends
 * it 90 frames (1.5 s at 60 Hz) after the last press while the key stays
 * pointed (cellphonetype::EventHandler::onTiEvent, 4.3U 0x8141b988). */
#define KBD_TAP_MS 1500

/* A keyboard. Read its fields to draw it; change them only through the
 * functions below. */
typedef struct {
	kbd_text text;
	const kbd_lexicon *lex;   /* NULL: no prediction */
	kbd_learned *learned;     /* NULL: nothing is learned (passwords and other private fields) */
	int multiline;            /* Enter types a new line; else Enter is OK */

	kbd_board board;
	int page;                 /* symbols page; kept while other boards show */
	int shift;                /* QWERTY: Shift (KBD_SHIFT), the next key from the Shift layer: a key
	                           * or a typed letter uses it up */
	int caps;                 /* QWERTY: Caps lock (KBD_CAPS) */
	int shift_held;           /* QWERTY: a button held as Shift (kbd_hold_shift) */
	int mode;                 /* phone pad: KBD_MODE_* (set with kbd_set_phone_mode) */
	int capital;              /* phone pad, Abc: the next letter a capital (a new tab, after a
	                           * space or a mark); a letter uses it up */
	/* Prediction on: T9 instead of multi-tap on the phone pad, completions on
	 * QWERTY. A lexicon with no dictionary (lex->dict NULL: the learned words
	 * only) starts with it off (kbd_init) and finds the learned words'
	 * completions with it off too; KBD_PREDICT turns it on, T9 on the
	 * learned words. */
	int predict;

	/* A provisional span [compose, text.cursor): a multi-tap letter or a T9
	 * word. A UI reads these (and the fields above) to draw them. */
	int composing;            /* 0, or KBD_PHONE_TAP or KBD_PHONE_T9 */
	size_t compose;
	int tap_key;              /* KBD_PHONE_TAP: the phone digit (0-9) of the letter being formed */
	int tap_index, tap_upper; /* its place in the key's cycle (kbd_taps), and the cycle's case */
	uint32_t tap_time;        /* the key's last press (now_ms) */
	kbd_query typed;          /* T9: the keys pressed */
	int choice;               /* T9: which candidate is shown */

	kbd_candidate cand[KBD_CANDIDATES];   /* for the word at the cursor, best first (kbd_predict) */
	int cands;
} kbd;

/* A field to edit: what kbd_init sets up. Zero what it does not use. */
typedef struct {
	const char *initial;      /* the text it starts with (kbd_text_init), NULL: none */
	const kbd_lexicon *lex;   /* NULL: no prediction */
	kbd_learned *learned;     /* NULL: nothing is learned */
	int multiline;
	size_t max_chars;         /* kbd_text's limits */
	int digits, dot, refuse_past_limit;
	unsigned (*over)(void *ctx, const kbd_text *t);   /* set after the initial text: not held to it */
	void *over_ctx;
	int mode, page;         /* the phone pad's KBD_MODE_* and the symbols page it starts on */
} kbd_field;

/* The keyboard on QWERTY for field f in buf (cap bytes, the caller's: it
 * must live as long as k), prediction on when f's lexicon has a dictionary.
 * The initial text goes in as kbd_text_init puts it. */
void kbd_init(kbd *k, char *buf, size_t cap, const kbd_field *f);
/* The QWERTY layer (KBD_LAYER_*) Shift (or a button held as Shift) and Caps select
 * now: for kbd_board_keys. */
int kbd_layer(const kbd *k);
/* Input. Each returns a KBD_EV_*. now_ms is any millisecond clock; it times
 * the multi-tap. kbd_press: key i of the board shown (kbd_board_keys);
 * KBD_EV_NONE for i out of range or a key the text refused. */
int kbd_press(kbd *k, int key, uint32_t now_ms);
/* Key i pressed the other way (the Wii Menu's phone pad, B on a key): a
 * multi-tap key steps back through its characters, and a new one starts at
 * its last (key 2: 2, C, B, A). Any other key does what kbd_press does. */
int kbd_press_back(kbd *k, int key, uint32_t now_ms);
/* A character typed as it is (a USB keyboard), in Shift's case on QWERTY
 * and the tab's on the phone pad: KBD_EV_CHANGED, or KBD_EV_NONE when the
 * text refused it. A character that ends a word learns the word. */
int kbd_type(kbd *k, uint32_t cp);
/* An action (kbd_action): KBD_EV_OK for OK (and Enter in a one-line field),
 * KBD_EV_CANCEL for Cancel, KBD_EV_CHANGED, or KBD_EV_NONE for KBD_NONE,
 * KBD_LANGUAGE (the UI's), a refused Backspace and an action that does
 * nothing here. */
int kbd_do(kbd *k, kbd_action a);
/* A button held down as Shift (the Wii Menu's B on QWERTY): while held, the
 * keys come from the Shift layer and Shift shows lit (kbd_layer). Its release
 * turns Shift off, as the Menu does, even when the Shift key had turned it on.
 * Only on QWERTY: held elsewhere it does nothing (KBD_EV_NONE). */
int kbd_hold_shift(kbd *k, int held);
/* Call each frame: ends a multi-tap letter after KBD_TAP_MS (KBD_EV_CHANGED),
 * else KBD_EV_NONE. */
int kbd_tick(kbd *k, uint32_t now_ms);
/* Ends a multi-tap letter now (KBD_EV_CHANGED), as the Wii Menu does when the
 * pointer leaves its key; KBD_EV_NONE when none is being formed. */
int kbd_tap_end(kbd *k);
/* Selects a phone tab (KBD_MODE_*): the case the pad types in, or digits only. Ends
 * the letter being formed. KBD_TO_PHONE keeps the mode (Abc at the start).
 * KBD_EV_CHANGED, or KBD_EV_NONE for a mode out of range. */
int kbd_set_phone_mode(kbd *k, int mode);
/* Predicts from lex from now on (another dictionary, the UI's dialog behind
 * the Eng key; NULL: no prediction): ends the letter or T9 word being formed,
 * as it stands, and finds the candidates again. Prediction stays on or off.
 * KBD_EV_CHANGED. */
int kbd_set_lexicon(kbd *k, const kbd_lexicon *lex);
/* The text of key i of board b (k->board: the one shown; another: the board under the
 * symbols window) as the keyboard's shift, page and phone mode show it, as UTF-8
 * (NUL-ended; size at least 8, else 0 and "" when size > 0): its length. A phone key reads ".,?@", "ABC" ..
 * "WXYZ", "_0" (lower case in abc) or, in 123, its digit; a character key its character;
 * an action key (Eng, More, the digits board's backspace) is empty. */
int kbd_key_label(const kbd *k, kbd_board b, int i, char *out, size_t size);
/* Takes candidate i in place of the word being typed, then types a space
 * (left out when the limit refuses it). KBD_EV_CHANGED, or KBD_EV_NONE for i
 * out of range or a word the limit refused. */
int kbd_pick(kbd *k, int i);
/* The cursor to byte `at` of the text (the text's end when past it, back to
 * a character's start), as KBD_LEFT moves it: the letter or word being
 * formed settles first, and the candidates follow. A UI that lays the text
 * out in rows moves by them with this (kbdui's text box: the Wii Menu's
 * moveCursorUp/Down by displayed rows). KBD_EV_CHANGED, or KBD_EV_NONE when
 * the cursor stays where it is and nothing is being formed. */
int kbd_set_cursor(kbd *k, size_t at);
/* The text's end cut at byte `len` (back to a character's start; nothing
 * when the text is no longer): the Wii Menu's setLength, which its input
 * form calls when the text lays out into more rows than its row limit
 * (kbdui does the same). The cursor, and a letter or word being formed past
 * the cut, come back to the new end (the span settles); limit_hits counts
 * the cut. KBD_EV_CHANGED, or KBD_EV_NONE when nothing was cut. */
int kbd_cut(kbd *k, size_t len);

#ifdef __cplusplus
}
#endif

#endif
