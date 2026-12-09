# kbd: the keyboard SDK's core

Text entry for Wii homebrew without the drawing: the US QWERTY board and
symbols, the phone pad (multi-tap and T9), a UTF-8 text with a cursor and
limits, and word prediction from the Wii's own dictionaries. Plain C99, no
libogc, tested on a PC (`tests/host/test_kbd.py`). Public domain.

Version 0.5.0 (`KBD_VERSION`).

[kbdui](../kbdui/README.md) draws it with the Wii Menu's own keyboard; an
app that wants that look uses kbdui. kbd alone suits an app with its own
drawing, or a USB keyboard backend.

## Quick start

`make -C sdk/kbd` builds `libkbd.a` with devkitPPC (libogc or libogc2), or
copy the `.c` and `.h` files into a project.

```c
#include "kbd.h"

static kbd_dict dict;          /* a .zsd from sd:/wiimenu/keyboard/dict/, read into memory by you */
static kbd_learned learned;
static kbd_lexicon lex;
static char text[256];
static kbd k;

kbd_dict_open(&dict, zsd, zsd_size);
kbd_learned_load_file(&learned, "sd:/myapp/learned.txt");
lex.dict = &dict;
lex.learned = &learned;
kbd_init(&k, text, sizeof(text), &(kbd_field) { .lex = &lex, .learned = &learned });

/* Each frame: */
kbd_tick(&k, now_ms);
if (pressed_key >= 0)
	kbd_press(&k, pressed_key, now_ms);   /* key i of k.board */
/* draw k.text.buf with the cursor at k.text.cursor, [k.compose, k.text.cursor)
   underlined while k.composing, and k.cand[0 .. k.cands) (kbd_pick takes one) */
if (kbd_do(&k, KBD_ACCEPT) == KBD_EV_OK)
	kbd_learned_save_file(&learned, "sd:/myapp/learned.txt");
```

## Reference

| Part | Functions | What it does |
|---|---|---|
| Keyboard | `kbd_init`, `kbd_press`, `kbd_press_back`, `kbd_type`, `kbd_do`, `kbd_hold_shift`, `kbd_tick`, `kbd_tap_end`, `kbd_pick`, `kbd_set_cursor`, `kbd_cut` | the boards, Shift and Caps, the phone pad, the candidates |
| Text | `kbd_text_*` | a UTF-8 buffer with a cursor and limits |
| Dictionaries | `kbd_dict_open`, `kbd_words_open` | the Wii's eZiText files, read in place |
| Prediction | `kbd_predict`, `kbd_key_of`, `kbd_taps` | completions (QWERTY) and T9 words, best first |
| Learned words | `kbd_learn`, `kbd_learned_load_file`, `kbd_learned_save_file` | the words this user types, ranked first |
| Files | `kbd_file_read`, `kbd_file_write` | a small file saved so a power cut cannot lose it |
| Labels | `kbd_board_keys`, `kbd_key_label` | each board's keys in the order of the Wii's panes (`T_key_00`..., `T_SGNkey_00`...) |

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
refused. `limit_hits` counts every refusal and cut, for a sound. `digits`
takes only 0-9, and '.' too with `dot`.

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
HBC's "Save Wii Menu art" copies them to `sd:/wiimenu/keyboard/dict/`. Never
ship them.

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
  with no dictionary (the learned words only) starts with it off.

**Learned words.** `kbd_learned` keeps up to 256 words with their use
counts, as `uses last word` lines. A word is learned when the user ends it
(space, punctuation, OK) or picks it. Use one file per user.
`learned.clock` moves at every change, so save only when it moved.
`kbd_file_write` writes `<path>.part`, then puts it in place, so a power cut
leaves the old file or the new one; a `.part` left between the two steps is
what `kbd_file_read` then reads (and says so: save again).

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
  a millisecond on the Wii; each search stops after 2 MB of reads, so a
  damaged file cannot hang it. The file's own T9 jump table (record 1) is
  not used: it would save about 3,000 cell reads a lookup.
- Italian keeps two blocked words in its file, which the filter also drops.
