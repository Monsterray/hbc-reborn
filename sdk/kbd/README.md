# kbd: the keyboard SDK's core

Text entry for Wii homebrew: the US boards, the phone pad (multi-tap and T9)
and word prediction from the Wii's own dictionaries. Public domain.
Version 0.4.0.

This is the core: plain C99 with no libogc, tested on a PC
(`tests/host/test_kbd.py`). The on-screen keyboard that draws it with the Wii
Menu's own art (read with [sdk/wiifmt](../wiifmt/README.md)) and the USB
keyboard backend build on it.

| Part | Functions | What it does |
|---|---|---|
| Keyboard | `kbd_init`, `kbd_press`, `kbd_press_back`, `kbd_type`, `kbd_do`, `kbd_hold_shift`, `kbd_tick`, `kbd_tap_end`, `kbd_pick`, `kbd_set_cursor`, `kbd_cut` | boards, shift and caps lock, the phone pad (a multi-tap letter ends `KBD_TAP_MS`, 1.5 s, after its last press as on the Wii Menu, or at `kbd_tap_end` when the pointer leaves its key), the candidate bar |
| Text | `kbd_text_*` | a UTF-8 buffer with a cursor; a size limit in bytes or characters, where a change past it goes in and the text's end is cut back to the limit, as the Wii Menu does (mid-text the last character falls off), or with `refuse_past_limit` is refused whole (a text set past `max_chars` takes a change that leaves it no longer, uncut, so Backspace works) (`limit_hits` counts either, and `kbd_cut`'s cut, for a UI's sound); digits only for a number field (`digits`), with '.' too for an IP address (`dot`) |
| Dictionaries | `kbd_dict_open`, `kbd_words_open` | the Wii's eZiText files, read in place |
| Prediction | `kbd_predict`, `kbd_key_of`, `kbd_taps` | completions (QWERTY) and T9 words, best first |
| Learned words | `kbd_learn`, `kbd_learned_load_file`, `kbd_learned_save_file` | the words this user types, ranked first |
| Files | `kbd_file_read`, `kbd_file_write` | a small file saved so a power cut cannot lose it (the learned words use it) |

## A keyboard in a few lines

```c
#include "kbd.h"

static kbd_dict dict;          /* sd:/wiimenu/keyboard/dict/..., loaded by you */
static kbd_learned learned;
static kbd_lexicon lex;
static char text[256];
static kbd k;

kbd_dict_open(&dict, zsd, zsd_size);
kbd_learned_load_file(&learned, "sd:/wiimenu/keyboard/learned-1.txt");
lex.dict = &dict;
lex.learned = &learned;
kbd_init(&k, text, sizeof(text), &(kbd_field) { .lex = &lex, .learned = &learned });

/* Each frame: */
kbd_tick(&k, now_ms);
if (pointer_pressed_key >= 0)
	kbd_press(&k, pointer_pressed_key, now_ms);   /* key i of k.board */
/* draw k.text.buf with the cursor at k.text.cursor, the span
   [k.compose, k.text.cursor) underlined while k.composing,
   and k.cand[0 .. k.cands) in the candidate bar (kbd_pick to take one) */
if (kbd_do(&k, KBD_ACCEPT) == KBD_EV_OK)
	kbd_learned_save_file(&learned, "sd:/wiimenu/keyboard/learned-1.txt");
```

`kbd_field` holds everything a field sets up: the initial text, which goes in
through the field's own limits (a digits field leaves the rest out), the
lexicon and learned words, `multiline`, the text's limits (`max_chars`,
`digits`, `dot`, `refuse_past_limit`), a limit of the caller's (`over`, see
below) and the phone tab and symbols page to start on. Zero what it does not
use.

`over(ctx, t)`, with `refuse_past_limit`, says how far past a limit of the
caller's the text is (0: not past it); a change that makes it larger is
refused whole, as one past `max_chars` is. kbdui's row limit is one: the rows
the text lays out into in its box. The initial text is not held to it.

`kbd_board_keys` gives each board's keys in the order of the Wii's panes
(`T_key_00`..., `T_SGNkey_00`...), so a renderer can label Nintendo's layout.
`kbd_board_keys(k.board, kbd_layer(&k), k.page, &keys)` gives the keys shown.

The characters are the US Wii Menu's own tables (wii-ipl decomp:
`tiPkData.cpp` for QWERTY, `tiSwData.cpp` for the ten symbol pages). Each
QWERTY key has four characters, one a layer (`KBD_LAYER_*`), picked by Shift
(one key, `KBD_SHIFT`; or every key while a button is held as Shift,
`kbd_hold_shift`, the Wii Menu's B) and Caps lock (`KBD_CAPS`, `k.caps`):

| Layer | Letters | Digits, punctuation | Example: `2` `q` `` ` `` |
|---|---|---|---|
| plain | small | plain | `2` `q` `` ` `` |
| Caps | capital | plain | `2` `Q` `` ` `` |
| Shift | capital | shifted | `\` `Q` `?` |
| Shift with Caps | small | shifted | `\` `q` `?` |

The phone pad's case is apart from QWERTY's Shift (kbd 0.4.0): its tab
(`k.mode`: Abc, abc, ABC, 123) and, in Abc, `k.capital`, the next letter a
capital (set by a new tab, a space or a mark; a letter uses it up).
`kbd_layer` is QWERTY's only.

## Prediction

The Wii's dictionaries (eZiText by Zi Corporation, `eZTSystem*.zsd` and
Nintendo's extra words in `eZTNintendo*.znd`) are read where they lie in
memory. They come from the user's own console: HBC's "Save Wii Menu art"
copies them to `sd:/wiimenu/keyboard/dict/`. Never ship them with an app.

- **Ranking.** The files store no frequencies, but the graph lists the words
  of one key sequence most common first: 4663 gives good, home, gone, hood.
  Candidates come in that order, after the words as long as what was typed,
  and after the user's learned words (most used first).
- **Accents.** Typed letters match without accents: "resume" finds resume
  and résumé.
- **Suffixes and prefixes.** "john's", "wii.com", French "l'homme" and
  Italian "dell'acqua" are found as a word plus an ending or an elision.
- **The profanity filter.** The dictionaries leave their blocked words out
  (Italian keeps two, which the filter also drops). Set
  `lexicon.blocked_words = 1` to suggest them.
- **Phone keys and multi-tap** follow the dictionary's language (é is on 3,
  ß on 7), with US tables when there is no dictionary.
- **Prediction off.** `k.predict` (`KBD_PREDICT`, the Wii's button) turns
  T9 and the completions off. A lexicon without a dictionary (the learned
  words only) starts with it off and still completes from the learned words;
  turned on, T9 runs on the learned words.
- **Cost.** A lookup reads about 4,000 graph cells: 25-40 µs on a PC, about
  a millisecond on the Wii. Each search stops after 2 MB of reads, so a
  damaged file cannot hang it.

The file's own T9 jump table (record 1) is not used: it would save about
3,000 cell reads a lookup, under a millisecond.

## Learned words

`kbd_learned` keeps up to 256 words with their use counts, in a text file of
`uses last word` lines. A word is learned when the user ends it (space,
punctuation, OK) or picks it. Use one file per user, and leave `learned` out
of the `kbd_field` of passwords and other private fields. `learned.clock` moves at every
change, so an app saves the file only when it moved.

The file is saved with `kbd_file_write`: the whole of it to `<path>.part`,
then put in place, so a power cut leaves the old file or the new one, or
between the two steps only the `.part`, which `kbd_file_read` then reads
(and says so: save again to put it in place).

## Building

`make -C sdk/kbd` builds `libkbd.a` with devkitPPC, for libogc and libogc2
alike. Or copy the `.c` and `.h` files into a project.

## Sources

The dictionary format was learned from quatric's eZiTextTools (MIT); the
code is written new. Our notes on the format, with what each record holds,
are kept with the research files, outside the repository.

## Licence

Public domain, like the other SDKs here: use it for anything, no credit
needed.
