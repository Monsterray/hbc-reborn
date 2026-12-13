# kbd: the keyboard SDK's core

Text entry for Wii homebrew without the drawing: the US QWERTY board and
symbols, the phone pad (multi-tap and T9), a UTF-8 text with a cursor and
limits, and word prediction from the Wii's own dictionaries. Plain C99, no
libogc, tested on a PC (`tests/host/test_kbd.py`). Public domain. It changes
nothing on the Wii; an app saves the learned words if it wants.

Version 0.5.1 (`KBD_VERSION`), with HBC since 1.16.2: 0.5.1 (HBC 1.16.13)
documents every function, sizes the learned words' file buffer by
`KBD_LEARNED_MAX`, keeps the cursor when a delete is refused, and adds
`examples/minimal`.

[kbdui](../kbdui/README.md) draws it with the Wii Menu's own keyboard; an
app that wants that look uses kbdui. kbd alone suits an app with its own
drawing, or a USB keyboard backend.

## Quick start

`make -C sdk/kbd` builds `libkbd.a` with devkitPPC, or copy the `.c` and
`.h` files into a project:

```make
CFLAGS  += -I<hbc-reborn>/sdk/kbd
LDFLAGS += -L<hbc-reborn>/sdk/kbd
LIBS    := -lkbd $(LIBS)
```

```c
#include "kbd.h"

static kbd_dict dict;
static kbd_learned learned;   /* 26,632 bytes: not on the stack */
static kbd_lexicon lex;
static char text[256];
static kbd k;

/* zsd: a .zsd the app read into memory (see Prediction); it stays there. */
void field_open(const void *zsd, size_t zsd_size)
{
	if (kbd_dict_open(&dict, zsd, zsd_size) == KBD_OK)
		lex.dict = &dict;
	kbd_learned_load_file(&learned, "sd:/myapp/learned.txt");   /* empty without the file */
	lex.learned = &learned;
	kbd_init(&k, text, sizeof(text), &(kbd_field) { .lex = &lex, .learned = &learned });
}

/* Each frame. key: the board key pressed (k.board's, kbd_board_keys), -1 for
 * none; ok: the app's OK button; now_ms: any millisecond clock. */
int field_frame(int key, int ok, uint32_t now_ms)
{
	int ev = kbd_tick(&k, now_ms);

	if (key >= 0)
		ev = kbd_press(&k, key, now_ms);
	if (ok && kbd_do(&k, KBD_ACCEPT) == KBD_EV_OK) {
		kbd_learned_save_file(&learned, "sd:/myapp/learned.txt");
		return KBD_EV_OK;   /* the text is done: k.text.buf */
	}
	/* Draw k.text.buf with the cursor at k.text.cursor, [k.compose,
	 * k.text.cursor) underlined while k.composing, the keys' labels
	 * (kbd_key_label) and k.cand[0 .. k.cands) (kbd_pick takes one). */
	return ev;
}
```

[`examples/minimal`](examples/minimal/main.c) is a whole app on a text
console (`make -C sdk/kbd/examples/minimal`): the QWERTY board moved over
with the D-pad of a Wii Remote, Classic Controller or GameCube controller,
learned words as candidates, no art and no dictionary.

## Reference

In `kbd.h`'s order. Errors are the negative `KBD_E_*` values; the keyboard's
inputs return a `KBD_EV_*`.

### Constants

| Name | Value | What |
|---|---|---|
| `KBD_VERSION` | `"0.5.1"` | this library's version |
| `KBD_OK` | 0 | done |
| `KBD_E_FORMAT` | -1 | not the expected file or text (bad UTF-8, a non-digit in a digits field), or damaged |
| `KBD_E_SHORT` | -2 | an offset or size runs past the end of the file |
| `KBD_E_SPACE` | -3 | the output, or the text's limit, is full |
| `KBD_E_NOTFOUND` | -4 | no such record, word, key or file; nothing to delete |
| `KBD_E_IO` | -5 | a file not read or written, or no memory for it |
| `KBD_WORD_MAX` | 32 | letters in a predicted or learned word |
| `KBD_WORD_BYTES` | 97 | such a word as UTF-8 with its NUL |
| `KBD_LETTERS_MAX` | 128 | letters in a dictionary's alphabet |
| `KBD_NO_KEY` | 0xFF | a character on no phone key |

### Characters

| Function | What |
|---|---|
| `kbd_utf8_get(s, n, &cp)` | one code point from UTF-8: the bytes used, 0 for a bad sequence (strict: shortest form, no surrogates) |
| `kbd_utf8_put(cp, out)` | cp as UTF-8 (no NUL, 4 bytes of room): the bytes written, 0 for an invalid cp |
| `kbd_lower`, `kbd_upper` | case of Latin-1 and Latin Extended-A; other code points unchanged |
| `kbd_fold` | lower case without accents (é to e): what typed letters match on |
| `kbd_is_word_char` | a letter, digit, apostrophe or hyphen |
| `kbd_us_key` | the US phone key (0-9), or `KBD_NO_KEY` |

### Dictionaries

| Name | What |
|---|---|
| `kbd_dict` | a system dictionary, `eZTSystem*.zsd`: words, suffixes, prefixes (each a `kbd_dawg`), the blocked words, the multi-tap cycles |
| `kbd_words` | Nintendo's extra words, `eZTNintendo*.znd` |
| `kbd_dict_open(&z, data, size)` | opens a .zsd in place (keep the bytes): `KBD_OK`, `KBD_E_FORMAT`, `KBD_E_SHORT` |
| `kbd_words_open(&w, data, size)` | the same for a .znd |
| `kbd_words_get(&w, i, out, max)` | word i as code points: its length, or `KBD_E_NOTFOUND`, `KBD_E_SPACE`, `KBD_E_FORMAT`, `KBD_E_SHORT` |
| `kbd_dict_blocked(&z, i, out, max)` | blocked word i (the file's watermark left out) |
| `kbd_dict_taps(&z, key, upper, out, max)` | the characters phone key 0-9 cycles through: how many, `KBD_E_NOTFOUND`, `KBD_E_SPACE` |

### Learned words

| Name | What |
|---|---|
| `KBD_LEARNED_MAX` | 256 words a table keeps; define it the same for the library and the app to change it |
| `kbd_learned`, `kbd_learned_word` | the table: each word as typed, its uses and when last used (`clock`) |
| `kbd_learned_init` | an empty table |
| `kbd_learn(&h, word)` | one more use (a new word replaces the least used, the oldest of those): `KBD_OK`, `KBD_E_FORMAT` for no word |
| `kbd_unlearn(&h, word)` | the word out: `KBD_OK`, `KBD_E_NOTFOUND` |
| `kbd_learned_load(&h, text, n)` | the table from its text form, `uses last word` lines (bad lines and repeats left out) |
| `kbd_learned_save(&h, out, size)` | the text form: its length, or `KBD_E_SPACE` |
| `KBD_LEARNED_FILE_MAX` | the file buffer: 256 bytes a word (64 KB), room for a full table |
| `kbd_learned_load_file(&h, path)` | from a file (a .part a cut-off save left too): `KBD_OK`, `KBD_E_NOTFOUND` (empty table), `KBD_E_IO` |
| `kbd_learned_save_file(&h, path)` | to a file, as `kbd_file_write`: `KBD_OK`, `KBD_E_IO`, `KBD_E_SPACE` |

### Files

| Name | What |
|---|---|
| `KBD_PATH_MAX` | 256: the longest path, in bytes without the NUL |
| `kbd_file_read(path, buf, max, &part)` | the file, else the `.part` a cut-off save left (`part` 1): the bytes read, `KBD_E_NOTFOUND`, `KBD_E_IO` |
| `kbd_file_write(path, data, n)` | written whole to `<path>.part`, then put in place: `KBD_OK`, `KBD_E_IO` |

### Prediction

| Name | What |
|---|---|
| `kbd_lexicon` | where words come from: a dictionary, up to `KBD_EXTRA_MAX` (4) extra lists, the learned words, `blocked_words`; any may be NULL |
| `kbd_query` | what was typed: letters, or phone keys with `by_keys`; `completions`; `letter_case` (`KBD_CASE_LOWER`, `_INITIAL`, `_UPPER`) |
| `kbd_candidate` | a word found: its UTF-8, length, `exact`, `from` (`KBD_FROM_DICT`, `_EXTRA`, `_LEARNED`, `_BLOCKED`), uses, order |
| `kbd_predict(&lx, &q, out, max)` | the best candidates, best first: how many |
| `kbd_key_of(&lx, cp)` | the phone key of a character: the dictionary's, else US |
| `kbd_taps(&lx, key, upper, out, max)` | a phone key's multi-tap cycle: the dictionary's, else US |

### Text

| Name | What |
|---|---|
| `kbd_text` | the caller's buffer (`buf`, `cap`), `len`, `cursor` (a byte offset), and the limits: `max_chars`, `digits`, `dot`, `refuse_past_limit`, `over`, `limit_hits` |
| `kbd_text_init(&t, buf, cap, initial)` | the text set to `initial`, typed in through t's limits: `KBD_OK`, `KBD_E_SPACE` (cut), `KBD_E_FORMAT` (some left out) |
| `kbd_text_chars` | the characters in it |
| `kbd_text_insert(&t, cp)` | one character at the cursor |
| `kbd_text_replace(&t, from, s)` | bytes `[from, cursor)` replaced by UTF-8 s: every change goes through here |
| `kbd_text_backspace`, `kbd_text_delete` | the character before or at the cursor: `KBD_OK`, `KBD_E_NOTFOUND`, `KBD_E_SPACE` (refused by `over`) |
| `kbd_text_left`, `_right`, `_home`, `_end` | the cursor by a character, or to an end |
| `kbd_text_up`, `kbd_text_down` | the cursor a line up or down (lines end at '\n'), same column |
| `kbd_text_word_start` | where the word that ends at the cursor starts |
| `kbd_text_set_cursor(&t, at)` | the cursor to byte `at` |
| `kbd_text_truncate(&t, len)` | the text cut at byte `len`: `KBD_OK`, `KBD_E_NOTFOUND` when it is no longer |

### The keyboard

| Name | What |
|---|---|
| `kbd_board` | `KBD_QWERTY`, `KBD_SYMBOLS`, `KBD_PHONE`, `KBD_DIGITS` (the number entry) |
| `KBD_SYMBOL_PAGES` | 10 pages of 20 symbols |
| `KBD_MODE_*` | the phone pad's tabs: `INITIAL` (Abc), `LOWER`, `UPPER`, `123` |
| `kbd_action` | what a key does besides typing: `KBD_BACKSPACE`, `DELETE`, `ENTER`, `SPACE`, the cursor (`LEFT`, `RIGHT`, `HOME`, `END`, `UP`, `DOWN`), `SHIFT`, `CAPS`, the boards (`TO_QWERTY`...), the symbol pages, `LANGUAGE`, `PREDICT`, `NEXT_WORD`, `ACCEPT`, `DISMISS` |
| `kbd_key` | a board key: a character, or an action when `ch` is 0; `phone` its digit |
| `KBD_LAYER_*` | QWERTY's four layers: `PLAIN`, `CAPS`, `SHIFT`, `SHIFT_CAPS` |
| `kbd_board_keys(b, layer, page, &keys)` | a board's keys in the order of the Wii's panes: how many (QWERTY 50, symbols 20, phone 12, digits 12) |
| `kbd_symbol_pages` | `KBD_SYMBOL_PAGES` |
| `KBD_EV_*` | `NONE`, `CHANGED` (redraw), `OK`, `CANCEL` |
| `KBD_PHONE_TAP`, `KBD_PHONE_T9` | `kbd.composing`: a multi-tap letter or a T9 word being formed |
| `KBD_CANDIDATES` | 8 candidates a keyboard keeps |
| `KBD_TAP_MS` | 1500: a multi-tap letter ends this long after its last press |
| `kbd` | the keyboard: its text, board, Shift and Caps, phone mode, prediction, the span being formed, the candidates |
| `kbd_field` | what `kbd_init` sets up: initial text, lexicon, learned words, `multiline`, the limits, the phone tab and symbols page |
| `kbd_init(&k, buf, cap, &f)` | the keyboard on QWERTY for field f |
| `kbd_layer` | the QWERTY layer Shift and Caps select now |
| `kbd_press(&k, i, now_ms)`, `kbd_press_back` | key i of the board shown; back: a multi-tap key's cycle backward |
| `kbd_type(&k, cp)` | a character as a USB keyboard types it |
| `kbd_do(&k, action)` | an action: `KBD_EV_OK` for OK (and Enter in a one-line field), `KBD_EV_CANCEL` for Cancel |
| `kbd_hold_shift(&k, held)` | a button held as Shift (the Menu's B on QWERTY) |
| `kbd_tick(&k, now_ms)` | each frame: ends a multi-tap letter after `KBD_TAP_MS` |
| `kbd_tap_end` | ends a multi-tap letter now (the pointer left its key) |
| `kbd_set_phone_mode(&k, mode)` | a phone tab |
| `kbd_set_lexicon(&k, &lx)` | predict from another lexicon from now on |
| `kbd_key_label(&k, b, i, out, size)` | key i's label as the keyboard shows it (size at least 8) |
| `kbd_pick(&k, i)` | candidate i in place of the word being typed, then a space |
| `kbd_set_cursor(&k, at)` | the cursor to byte `at`, the span settling first |
| `kbd_cut(&k, len)` | the text's end cut at byte `len` (the Menu's setLength for a row limit) |

**The field.** `kbd_field` holds what a field sets up: the initial text
(it goes in through the field's own limits), the lexicon and learned
words, `multiline`, the limits (`max_chars`, `digits`, `dot`,
`refuse_past_limit`), a limit of the caller's (`over`), and the phone tab
and symbols page to start on. Zero what it does not use; leave `learned`
out of a password field.

**Limits.** A change past `max_chars` goes in and the text's end is cut
back to the limit, as the Wii Menu does (mid-text the last character falls
off); with `refuse_past_limit` it is refused whole. A text set past the
limit takes a change that leaves it no longer, uncut, so Backspace works.
`over(ctx, t)` says how far past a caller's own limit the text is (kbdui's
row limit); with `refuse_past_limit` a change that makes it larger is
refused, a delete too. `limit_hits` counts every refusal and cut, for a
sound. `digits` takes only 0-9, and '.' too with `dot`.

**Shift, Caps and the phone pad's case.** Each QWERTY key has four
characters, one a layer (`KBD_LAYER_*`), picked by Shift (one key,
`KBD_SHIFT`, or every key while a button is held, `kbd_hold_shift`) and Caps
(`KBD_CAPS`):

| Layer | Letters | Digits, punctuation | Example: `2` `q` `` ` `` |
|---|---|---|---|
| plain | small | plain | `2` `q` `` ` `` |
| Caps | capital | plain | `2` `Q` `` ` `` |
| Shift | capital | shifted | `\` `Q` `?` |
| Shift with Caps | small | shifted | `\` `q` `?` |

The phone pad's case is apart: its tab (`k.mode`: Abc, abc, ABC, 123) and,
in Abc, `k.capital`, the next letter a capital (set by a new tab, a space or
a mark). A multi-tap letter ends `KBD_TAP_MS` (1.5 s) after its last press,
or at `kbd_tap_end` when the pointer leaves its key. `kbd_layer` is
QWERTY's only.

**Prediction.** The dictionaries are eZiText's (`eZTSystem*.zsd`, and
Nintendo's extra words in `eZTNintendo*.znd`), from the user's own console:
HBC's "Save Wii Menu art" copies their archives (`eZTSystemNA.arc` and the
others, U8 archives that [wiifmt](../wiifmt/README.md) opens) to
`sd:/wiimenu/keyboard/dict/`. Never ship them.

- Candidates come after the user's learned words (most used first), the
  words as long as what was typed first, then in the file's order, which is
  most common first (4663: good, home, gone, hood).
- Typed letters match without accents ("resume" finds résumé); "john's",
  "wii.com", "l'homme" and "dell'acqua" are found as a word plus an ending
  or an elision.
- The dictionaries leave their blocked words out; `lexicon.blocked_words =
  1` suggests them.
- Phone keys and multi-tap follow the dictionary's language (é on 3, ß on
  7), with US tables without one.
- `k.predict` (`KBD_PREDICT`) turns T9 and the completions off. A lexicon
  with no dictionary (the learned words only) starts with it off and still
  shows the learned words' completions.

**Learned words.** `kbd_learned` keeps up to 256 words with their use
counts, as `uses last word` lines. A word is learned when the user ends it
(space, punctuation, OK) or picks it. Use one file per user.
`learned.clock` moves at every change, so save only when it moved.
`kbd_file_write` writes `<path>.part`, then puts it in place, so a power cut
leaves the old file or the new one; a `.part` left between the two steps is
what `kbd_file_read` then reads (and says so: save again).

**Memory and threads.** kbd allocates only short-lived buffers (a learned
words file, `over`'s copy of the text); every structure is the caller's,
and the dictionaries are read in place. It has no locks and no globals that
change: one keyboard and its learned words belong to one thread at a time.

## Design notes

- The characters are the US Wii Menu's own tables (wii-ipl decomp:
  `tiPkData.cpp` for QWERTY, `tiSwData.cpp` for the ten symbol pages);
  `kbd_hold_shift` is the Menu's B held.
- The dictionary format was learned from quatric's eZiTextTools (MIT); the
  code is new. The notes on the format are kept with the research files,
  outside the repository. The files store no frequencies, but the graph
  lists the words of one key sequence most common first, which is the
  ranking.
- Cost: a lookup reads about 4,000 graph cells, 25-40 µs on a PC and about
  a millisecond on the Wii; each search stops after 2,000,000 bytes of
  reads, so a damaged file cannot hang it. The file's own T9 jump table
  (record 1) is not used: it would save about 3,000 cell reads a lookup.
- Italian keeps two blocked words in its file, which the filter also drops.
- Tests: `tests/host/test_kbd.py` builds dictionaries with its own encoder
  of the format (no Nintendo files in the repository), then damages them
  (cut short, bytes flipped) and checks every reader returns an error or
  candidates without reading outside the buffer (AddressSanitizer). With
  `KBD_EZT` set to a folder of the Wii's files it checks every word of each.

## Versions

| Version | HBC | Changes |
|---|---|---|
| 0.5.1 | 1.16.13 | Every function's returns and lifetimes in `kbd.h`; `KBD_LEARNED_FILE_MAX` follows `KBD_LEARNED_MAX` (a larger table no longer loads cut short or fails to save) and `kbd_learned_save_file` returns `KBD_E_SPACE` as such; a delete the `over` hook refuses keeps the cursor; `kbd_key_label` writes nothing for size 0; `examples/minimal`; the quick start compiles. |
| 0.3.0 - 0.5.0 | 1.16.4 | `kbd_key_label` takes the board; QWERTY's Shift apart from the phone case; `kbd_field` for `kbd_init`; `kbd_text.over`; one UTF-8 rule; `kbd_type` and `kbd_do` lose `now_ms`. |
| 0.1.0 | 1.16.2 | The core: text, prediction from the Wii's dictionaries, the US Wii Menu's boards (four QWERTY layers, ten symbol pages, the phone pad, the number pad with its dot), `kbd_press_back`, `kbd_hold_shift`, `kbd_file_*`. |

## Licence

Public domain: no conditions. Copy, change and ship it in anything.
