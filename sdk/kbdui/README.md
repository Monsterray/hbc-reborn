# kbdui: the Wii Menu's software keyboard for homebrew

kbdui is the Wii Menu's on-screen keyboard as a library: the QWERTY board,
the phone pad with its Abc/abc/ABC/123 tabs, the symbols window, word
prediction and the toolbar, drawn from the Menu's own layouts by
[lytgx](../lytgx/README.md) on the keyboard logic of [kbd](../kbd/README.md).
An app starts it with a setting, runs it each frame, and reads the text and
"pressed OK" when it has gone.

Public domain. The art, the fonts and the dictionaries belong to Nintendo:
kbdui reads the user's own copies from the SD card. Never ship them; no free
asset set exists yet.

Version 0.29.3 (`KBDUI_VERSION`), with HBC since 1.16.2; the changes of each version are under [Versions](#versions).

## Quick start

Build the four libraries (`make -C sdk/wiifmt && make -C sdk/lytgx && make -C
sdk/kbd && make -C sdk/kbdui`), then link them in this order, before libogc's:

```make
CFLAGS  += -I<hbc-reborn>/sdk/kbdui
LDFLAGS += -L<hbc-reborn>/sdk/kbdui -L<hbc-reborn>/sdk/lytgx -L<hbc-reborn>/sdk/kbd -L<hbc-reborn>/sdk/wiifmt
LIBS     = -lkbdui -llytgx -lkbd -lwiifmt -lfat -lwiiuse -lbte -logc -lm
```

```c
#include <stdio.h>
#include <gccore.h>
#include <wiiuse/wpad.h>
#include "kbdui_app.h"

static kbdui_app app;   // large: not on the stack

// Asks for a name in the app's GX frame loop: 1 with it in name, 0 when the
// user cancelled or the art is not on the card.
int ask_name(GXRModeObj *mode, char *name, size_t size)
{
	int ok = 0;

	WPAD_SetDataFormat(WPAD_CHAN_ALL, WPAD_FMT_BTNS_ACC_IR);   // the pointer
	if (kbdui_app_open(&app, "sd:/wiimenu", NULL, NULL, NULL) == KBDUI_OK) {
		kbdui_setting s = kbdui_app_setting(&app, KBDUI_PRESET_NORMAL);

		s.hint = "Your name";
		kbdui_app_start(&app, &s);
		while (kbdui_app_frame(&app, mode->fbWidth, mode->efbHeight)) {   // pads, update, rumble, draw
			// your frame's end: GX_CopyDisp, next framebuffer, VIDEO_WaitVSync
		}
		if ((ok = kbdui_pressed_ok(app.ui)))
			snprintf(name, size, "%s", kbdui_text(app.ui));
	}
	kbdui_app_close(&app);   // also after a failed open: the user's files saved, all freed
	return ok;
}
```

[`examples/minimal`](examples/minimal/main.c) is that as a whole app
(`make -C sdk/kbdui/examples/minimal`), with its GX setup.

## What it needs

- **The art on the SD card**, laid out as HBC's HOME > HBC > Save Wii Menu
  art writes it to `sd:/wiimenu`:

  ```
  sd:/wiimenu/keyboard/sofkeybd.ash   the layouts (required)
  sd:/wiimenu/font/wbf1.brfna         the system font (required)
  sd:/wiimenu/font/wbf2.brfna         the letter font (optional: the letters use wbf1)
  sd:/wiimenu/keyboard/dict/          the eZiText dictionaries (optional: no prediction)
  ```

  Without the first two `kbdui_app_open` returns `KBDUI_E_FILE` and `app.ui`
  stays NULL.
- **The pointer:** `WPAD_SetDataFormat(..., WPAD_FMT_BTNS_ACC_IR)`. Without
  IR the D-pad still moves the focus.
- **A GX frame.** `kbdui_app_frame` draws into the app's own GX frame and
  puts nothing back. An app with no GX renderer of its own (a text console
  app) takes the example's `gx_init` and frame loop. There is no blocking
  "ask for a text" call: the keyboard runs inside the app's frame loop.
- **Two defaults to know.** `kbdui_app_setting` fills in the app's
  dictionaries, memo and learned words. A zeroed `kbdui_setting` predicts
  nothing and learns nothing: `learned == NULL` is how a secret field (a
  password) opts out of learning.

## Reference

In `kbdui.h`'s order. `kbdui_app.h` covers the common case; this is what
lies under it.

### The keyboard's life

```
HIDDEN --kbdui_start--> APPEARING --500 ms--> VISIBLE
APPEARING / VISIBLE --OK, Cancel, kbdui_close--> DISAPPEARING --500 ms--> HIDDEN_AFTER_DISAPPEAR
any --kbdui_stop--> HIDDEN
```

- `kbdui_new(&art)` opens the layouts; `kbdui_free` (NULL is fine) closes
  them and frees the keyboard, not the art. One thread: nothing locks.
- `kbdui_start(ui, &setting, now_ms)` opens a keyboard from either hidden
  state (`KBDUI_E_STATE` while one is up).
- `kbdui_update(ui, &input, now_ms)` once a frame; input is read only while
  VISIBLE.
- `kbdui_draw(ui, &view)` in the app's GX frame. The view's window is in the
  layouts' plane, `KBDUI_W` x `KBDUI_H` (608 x 456, origin in the middle, y
  down) for the whole picture; the plane is stretched over the picture at 4:3
  and 16:9 alike, so the app's mapping does not change with the TV.
- `kbdui_state`, then at HIDDEN_AFTER_DISAPPEAR `kbdui_pressed_ok` and
  `kbdui_text` (UTF-8). The text points into `ui`: live while the user
  types, kept until the next `kbdui_start` or `kbdui_free`.
- `kbdui_close(ui, ok)` closes it as the toolbar does; `kbdui_stop` hides it
  at once.
- `kbdui_suspend(ui, hidden)` while the app shows something over it (a
  dialog, the HOME menu): no input, what was pointed or pressed goes back to
  rest, and with `hidden` it is not drawn; the text, the board and the
  animations go on. `kbdui_resume` takes input again; the first update with
  the pointer on the picture focuses what it points at. Start, close and
  stop end a suspend.

### Settings and presets

A `kbdui_setting` is the options (`opt`), the controls, the initial text,
a hint shown greyed while the text is empty, and the word sources (`dicts`,
`memo`, `learned`). Start from a preset, then change any option:

```c
kbdui_preset_set(&s, KBDUI_PRESET_NUMERIC_DOT);   // an IP address
s.opt.limit = 15;                                 // the field's own limit
```

#### Presets

A keyboard is one of two bases, `KBDUI_BASE_TEXT` (QWERTY and the phone
pad, the symbols, the strip, the dictionaries) or `KBDUI_BASE_NUMBER` (the
phone pad's plates held to digits, backspace, a '.' key with `dot`), styled
by options. Presets 0-13 are the Wii Menu's 14 keyboard configs; a Menu
preset sets no limits except the letters' 256 / 16, so set the field's own
`limit` and `rows`. kbdui's own presets carry their field's.

| Preset | Base, box | First, switch | Enter | Strip, Eng, More | Other |
|---|---|---|---|---|---|
| `DEFAULT` | text, normal | QWERTY, yes | yes | yes, yes, yes | wrap |
| `LETTER` | text, letter | saved, yes | yes | yes, yes, yes | wrap, Right types a space, "Back", 256 / 16 |
| `PHOTO_LETTER` | text, photo letter | saved, yes | yes | yes, yes, yes | as LETTER |
| `NUMERIC` | number, big | digits | no | no | (a port, a PIN) |
| `NORMAL` | text, normal | QWERTY, yes | no | no, no, no | |
| `NORMAL_SIGN` | text, normal | QWERTY, yes | no | no, no, yes | |
| `BIG` | text, big | QWERTY, yes | no | no, no, no | (the console's nickname) |
| `ONLY_QWERTY` | text, normal | QWERTY, no | no | no, no, no | (a network name, a key, an e-mail address) |
| `ONLY_QWERTY_BIG` | text, big | QWERTY, no | no | no, no, no | |
| `NUMERIC_DOT` | number, big | digits | no | no | the dot |
| `NUMERIC_DOT_BIG` | number, big | digits | no | no | as NUMERIC_DOT (an IP address) |
| `BIG_SIGN` | text, big | QWERTY, yes | no | no, no, yes | |
| `WII_NUMBER` | number, big | digits | no | no | the bars (give 16 / 2) |
| `PREDICT` | text, normal | QWERTY, yes | no | yes, yes, yes | wrap |
| `MII_NAME` | text, normal | QWERTY, yes | no | no, no, yes | 10 characters, one row |
| `PIN` | number, big | digits | no | no | secret, 4 digits, one row |

(All are `KBDUI_PRESET_*`.) A Mii's name is 10 UTF-16 characters; the limit
counts code points, so a character outside the BMP takes two of the Mii's
ten but one of the limit. A digits field takes only 0-9 (and '.' with `dot`):
anything else is refused, the initial text too, which is also cut to the
limit.

#### Options

| Option | Values | For |
|---|---|---|
| `box` | `KBDUI_BOX_NORMAL` (two lines), `_BIG` (one big line), `_LETTER`, `_PHOTO_LETTER` (the Message Board's paper; art without those layouts draws the normal box) | both |
| `first` | `KBD_QWERTY`, `KBD_PHONE`, or `KBDUI_FIRST_SAVED` (the board the user left) | text |
| `board_switch` | the toolbar's QWERTY / phone pad switch | text |
| `linefeed` | the Enter keys (0 hides them) | text |
| `predict` | the prediction strip | text |
| `dictionary` | the Eng buttons (the dictionary dialog); needs `predict` | text |
| `symbols` | the More buttons (the symbols window) | text |
| `learn` | the words typed are learned; needs `predict` | text |
| `dot` | a '.' key right of the 0 | number |
| `separators` | three bars that split the big box in four | big box |
| `wrap` | word wrap in the normal box ([The text box](#the-text-box)) | both |
| `space_by_right` | Right at the end of the text types a space (the Menu's controls) | both |
| `repeat_typing` | A held repeats every key that types, not only Backspace and Space; kbdui's own, 0 in every preset | both |
| `refuse_past_limit` | a key typed into a full field is refused ([Limits](#limits)); kbdui's own, 0 in every preset | both |
| `secret` | a '*' for each character; nothing predicted or learned | both |
| `cancel` | the toolbar's cancel caption, NULL: "Quit"; copied at the start (63 bytes) | both |
| `limit`, `rows` | characters and rows, 0 for none | both |

An option with no meaning for the base or the box is ignored, and a few
follow from others: `dictionary` and `learn` need `predict`; `secret` turns
`predict` off; `rows` 1 turns `wrap` off; `KBDUI_FIRST_SAVED` needs the board
switch. A base or a box out of range is `KBDUI_E_UNSUPPORTED`. Only the
parts the options need are opened and drawn.

#### Controls

`kbdui_setting.controls` picks what the Wii Remote's buttons do. The
pointer and A are the same under both.

| Button | kbdui's own (`KBDUI_CONTROLS_KBDUI`, 0) | The Wii Menu's (`KBDUI_CONTROLS_MENU`) |
|---|---|---|
| Pointer | the focus; over no button nothing is pointed | the same (with no window open, the only way to move the focus) |
| A | press the focused button; held on Backspace or Space it repeats, on a strip or text box arrow it scrolls on | the same |
| D-pad | the focus, to the nearest button that way | the caret, repeating; Up and Down a row as the box shows it; Right at the end of a letter types a space |
| - | T9: the next candidate | backspace, repeating, the symbols window open too |
| B | backspace | held on QWERTY: Shift while held; on a phone key: its letters backward |
| + | Shift; on the phone pad Abc, abc, ABC in turn | nothing |
| 2 | prediction on or off | nothing |

- **Repeats.** A held on Backspace or Space presses it again 36 frames
  after A went down on it, then every 9 (with `repeat_typing`, any key that
  types: letters, digits, symbols, Enter; never Shift, Caps, the toolbar or
  the phone pad's letter keys). A held on a text box arrow scrolls again
  after 60 frames, then every 20. Under the Menu's controls the D-pad and -
  repeat after 29 frames, then every 9. A button counts as held only from a
  press the keyboard took, and not across a dialog opening or closing.
- **The pointer leaving.** Over no button or off the picture nothing is
  pointed and A presses nothing. kbdui keeps the focus for the D-pad: the
  first D-pad step shows it, the next ones move it. The pointer lost
  (`pointer` 0) leaves the key pointed and A presses it, but A held does not
  repeat.
- **A phone key's letter** (multi-tap) ends 90 frames (1.5 s) after the
  key's last press, or at once when the pointer or the D-pad's focus leaves
  the key. B on a phone key starts at the last entry of its cycle (key 2
  gives 2, C, B).
- **A dialog** (the dictionary dialog) takes the D-pad for its focus, A,
  and B as its cancel, under both controls. Under the Menu's controls the
  symbols window takes the pointer and the D-pad for its focus, A, and - as
  backspace.

#### Limits

`limit` counts characters (code points); the buffer holds 512 bytes of
UTF-8 too. `rows` counts the rows the text box lays the text out in (after
word wrap). What a change past either does is `refuse_past_limit`:

- **0, the Wii Menu's rule (every preset).** The change goes in, then the
  text's end is cut back to the limit. At the end of the text the new
  character is the one cut; typed mid-text it stays and the last character
  falls off ("dolphinabc", limit 10, caret after "dolph", `z`: "dolphzinab").
  Past the row limit the text is cut where the next row would start.
- **1, kbdui's own.** The change is refused whole: the text and the caret
  stay. The key still uses up Shift and settles a multi-tap letter or T9
  word being formed; a candidate whose space does not fit goes in without
  it.

Either way the key gives its TYPE (or WORD) then REFUSED
`KBDUI_REFUSED_INPUT`. The initial text is cut to `limit` but not to `rows`.

#### The text box

The normal box shows two rows of the text. With `wrap`, a word that does
not fit its row moves to the next (a URL never moves; a hyphen can break a
word); without it a row breaks at the character that reaches the edge. The
box scrolls by whole rows to keep the caret in view, and shows up and down
arrows while rows lie that way (pointer only: A scrolls a row). The big box
is one line, never broken; a text longer than it shows the end that fits.
The letter boxes are the text box's model on the Message Board's ruled
paper, in the letter font. Word wrap needs the art's `advance` (Advanced);
without it rows break at line feeds only.

### Feedback: sounds and rumble

kbdui plays nothing and ships no sounds. It queues an event for each thing
the user does; the app drains the queue after each `kbdui_start`,
`kbdui_update` and `kbdui_close` (`kbdui_app_frame` does it, and rumbles):

```c
kbdui_feedback fb;
while (kbdui_feedback_next(ui, &fb)) {
	play(my_sounds[fb.kind]);              // fb.arg says more: the way a scroll went, prediction on or off
	if (kbdui_feedback_rumbles(&fb))
		pulse(the_controller_that_moved_the_focus);   // the Menu's: 58 ms, at most one per 300 ms
}
```

| Kind (`KBDUI_FB_*`) | arg | When |
|---|---|---|
| OPEN | 0 | `kbdui_start` |
| FOCUS | 1 by the pointer, 0 by the D-pad | the focus moves to a button, or the pointer comes back onto one |
| TYPE | 0 | a key that types (a character, a space, a line feed, a phone key's next letter), even one REFUSED then follows |
| DELETE | 0 | a backspace deleted |
| REFUSED | `KBDUI_REFUSED_DELETE` | a backspace with nothing before the caret |
| REFUSED | `KBDUI_REFUSED_INPUT` | a key the text did not take or that made the limit cut ([Limits](#limits)), after its TYPE or WORD |
| CARET | 0 | the caret moved |
| CARET_EDGE | 0 | the caret was asked to move and could not |
| SHIFT | the QWERTY layer now (`KBD_LAYER_*`, 0 off) | Shift or Caps on or off |
| MODE | the tab now (`KBD_MODE_*`) | a phone pad tab pressed (the lit one too); kbdui's + on the phone pad |
| BOARD | the `kbd_board` now | QWERTY and the phone pad switched |
| WINDOW_OPEN | `KBDUI_PART_SYMBOLS` or `KBDUI_PART_DICT` | the symbols window or the dictionary dialog opens |
| WINDOW_CLOSE | its part | it closes with nothing picked |
| PAGE | the page now | the symbols window's arrows |
| SCROLL | -1 left, 1 right; the text box: -1 up, 1 down | the strip scrolls a page; the text box scrolls a row |
| WORD | 0 | a candidate taken (picked, or T9's next) |
| PREDICT | 1 on, 0 off | prediction switched |
| DICT | the `KBDUI_DICT_*` now in use | a dictionary picked in its dialog |
| OK, CANCEL | 0 | closing (`kbdui_close` too) |

The queue holds `KBDUI_FEEDBACK_MAX` (16), the oldest going when it is full;
one update makes a few at most, and `kbdui_start` empties it first. A held
key's repeats report as presses (no rumble). `kbdui_feedback_rumbles` is
true for every FOCUS; the console's rumble setting, the pacing and which
controller to pulse are the app's (the pointing remote for arg 1, the one
whose D-pad moved for arg 0). `kbdui_app_frame` pulses as the Menu does and
as HBC's `view.c`: the motor on from the next frame until 7/120 s (58 ms)
from the request, no new pulse until 300 ms from it, A stopping the motor at
once; for arg 0 the remote whose D-pad went down this frame, else one holding
it. [Design notes](#feedback-the-menus-sounds)
give the Menu's sound for each kind.

### The art, the dictionaries and the user's files

```c
kbdui_art art;                          // the layouts and fonts (ku_files.c, libogc)
kbdui_lexicon lex;                      // the console's region's dictionaries
static kbdui_user user;                 // 27,180 bytes: not on the stack
kbdui_art_load(&art, "sd:/wiimenu/keyboard/sofkeybd.ash", "sd:/wiimenu/font/wbf1.brfna");
kbdui_art_load_font2(&art, "sd:/wiimenu/font/wbf2.brfna");   // optional: the letters' font
kbdui_user_load(&user, "sd:/myapp/learned.txt", "sd:/myapp/memo.bin", NULL);
kbdui_lexicon_load(&lex, "sd:/wiimenu/keyboard/dict", &user.learned);
// setting: .dicts = &lex.set, .memo = &user.memo, .learned = &user.learned
// after each keyboard: kbdui_memo_get(ui, &user.memo); kbdui_user_save(&user);
// at the end, after kbdui_free: kbdui_lexicon_free(&lex); kbdui_art_free(&art);
```

- **Freeing.** `kbdui_art_free` and `kbdui_lexicon_free` free what the loads
  took and zero the struct; both are safe after a failed load or twice.
  Free the keyboards that use them first.

- **Dictionaries.** `kbdui_lexicon_load` reads the console's region's group
  (US: English, French, Spanish; EU: English, German, French, Spanish,
  Italian, Dutch), each predicting the learned words too. A dictionary whose
  word list is missing shows greyed in the dialog and cannot be picked; if
  the one in use has none, the Eng button reads "---". `KBDUI_DICT_*`
  numbers them in the dialog's order.
- **The memo** (`kbdui_memo`) is the user's keyboard settings: the
  dictionary (`KBDUI_DICT_DEFAULT` follows the console's language), prediction
  on or off, the symbols page, the board a letter opens on and the phone
  pad's tab. OK and Cancel alike take what the user left; a field changes
  only what it lets the user change (the number pad changes nothing).
  `kbdui_memo_get` gives it for the next start.
- **The user's files** (`kbdui_user`, `ku_user.c`, plain stdio; optional):
  the learned words (kbd's text form) and the memo's 8 bytes, in two files
  the app names. A file is written only when it changed, whole beside it and
  then put in place, so a power cut leaves the old file or the new one; a
  `.part` a cut-off save left is read and put in place. The last argument
  names a file to take the words from while the user has none of their own
  (HBC keeps both files per Wii and starts from an older shared one:
  `channel/channelapp/source/kbdhost.c`).

### Advanced

The whole API without `kbdui_app.h`, for an app with its own input, files
or drawing:

```c
kbdui *ui = kbdui_new(&art);
kbdui_setting s = { .initial = "", .hint = "Type here", .dicts = &lex.set, .memo = &user.memo,
                    .learned = &user.learned };
kbdui_preset_set(&s, KBDUI_PRESET_PREDICT);
kbdui_start(ui, &s, now_ms);
while (kbdui_state(ui) != KBDUI_HIDDEN_AFTER_DISAPPEAR) {
	kbdui_input in = { .down = my_buttons_down_as_KBDUI_IN(), .held = my_buttons_held_as_KBDUI_IN(),
	                   .pointer = ir_ok, .x = plane_x, .y = plane_y };
	kbdui_update(ui, &in, now_ms);
	play_feedback(ui);
	// in the frame's draw: kbdui_draw(ui, &view), then put your GX state back
}
if (kbdui_pressed_ok(ui))
	use(kbdui_text(ui));
kbdui_memo_get(ui, &user.memo);
kbdui_free(ui);
```

- **`kbdui_input`.** `down` holds the `KBDUI_IN_*` buttons that went down
  this frame, `held` those held (those that went down too); a caller that
  leaves `held` 0 loses only the repeats and B held as Shift. The pointer is
  in plane units; only the caller knows how the plane lies on its picture
  (`kbdui_app_pointer` maps a w x h picture). A point off the plane counts
  as no pointer. `kbdui_app_buttons` maps a Wii Remote, a Classic Controller
  and a GameCube controller to `KBDUI_IN_*`.
- **`kbdui_art`'s metrics.** `caret` and `advance` measure text as lytgx
  draws it (`lg_text_caret`, `lg_text_advance` in the loaded font), and
  `aspect` is the TV's shape (`lg_console_aspect`). `kbdui_art_load` sets
  them; a PC test or an app with art of its own sets its own.
- **The memo's bytes.** `kbdui_memo_pack` writes `KBDUI_MEMO_BYTES` (8):
  the format's revision (1), the dictionary (0xFF for the console's),
  prediction, the page, the board, the mode and two zeros.
  `kbdui_memo_unpack` gives -1 for a short blob, another revision, a value
  out of range or a non-zero pad, with the defaults for what it could not
  read, so a cut-off write reads back as the defaults. `kbdui_memo_default`
  is a new user's.

### kbdui_debug.h

What HBC's keyboard test and playground and the PC tests read; an app need
not: the update's `KBDUI_EV_*` bits, `kbdui_suspended`, `kbdui_dictionary`,
`kbdui_hint`, `kbdui_options_get` and `kbdui_options_effective` (what kbdui
makes of a set of options), `kbdui_preset_options`, names for logs
(`kbdui_preset_name`, `_menu`, `kbdui_feedback_name`, `kbdui_dict_name`),
`kbdui_focus` (the focused button's pane, centre and character),
`kbdui_modal`, `kbdui_kbd` (kbd's state), `kbdui_anims`, `kbdui_strip` (the
candidate line), `kbdui_textbox` (the text box's window on its rows) and
`kbdui_scene` (each step a frame draws, with its rectangle, clip, alpha,
colours and text, so a PC test checks the look without a Wii).

### Files and tests

| File | What | Runs on a PC |
|---|---|---|
| `kbdui.h`, `kbdui_debug.h`, `kbdui_app.h` | the API, the tests' queries, the app layer | |
| `ku_int.h` | the parts, buttons, animation kinds and state, shared by the files below | |
| `ku_core.c` | start, update, the state machine, the refresh pass, presses, the draw list, the queries | yes |
| `ku_config.c` | the options' rules, the config the parts read, the presets | yes |
| `ku_memo.c` | the memo: defaults, checks, bytes, what a close takes | yes |
| `ku_anim.c` | the animation player and the per-pane state machine | yes |
| `ku_focus.c` | buttons, B_ pairing, focus, the D-pad and the pointer | yes |
| `ku_controls.c` | what the buttons do: the three tables, repeat and held | yes |
| `ku_feedback.c` | the feedback queue and the events from what a command changed | yes |
| `ku_user.c` | the user's files | yes (stdio) |
| `ku_place.c`, `ku_place.h` | where panes laid out for another region go, and the strip's text area | yes |
| `ku_bg.c`, `ku_textbox.c`, `ku_letter.c`, `ku_bigbox.c`, `ku_qwerty.c`, `ku_phone.c`, `ku_symbols.c`, `ku_strip.c`, `ku_toolbar.c`, `ku_dict.c` | the parts | yes |
| `ku_wrap.c` | the text box's rows, the caret's row and x, where the row limit cuts | yes |
| `ku_gx.c` | carries out the draw list with GX; the font's metrics | no (libogc) |
| `ku_files.c` | loads the art, the fonts and the dictionaries | no (libogc) |
| `ku_app.c` | `kbdui_app.h` | on stand-in headers (`test_kbdui_app.py`) |
| `examples/minimal` | the smallest app | |

`tests/host/test_kbdui.py` (with `kbdui_host/main.c`) checks the presets
against the Menu's configs, the options' rules, the states, the animations,
the focus, the parts' placement, a scene of each board, the feedback, the
user's files, the text box's rows, window and limits, and the letter boxes;
with the real layouts when `LYTGX_MENU_U8` names the unpacked `sofkeybd.ash`
and in the Wii's fonts with `WIIFMT_FONT` (and `WIIFMT_FONT2`), each named in
the environment or `~/.wii-tools.env` (`tools/wii_paths.py`). The look is
checked on a Wii with `tests/wii/wii_kbdtest.py`.

## Design notes

kbdui follows the 4.3U Wii Menu's keyboard (`textinput` and
`ipl::keyboard`, read from the wii-ipl decomp; `system_menu_keyboard.md` and
the dated research notes in the keyboard research folder): one part per
layout with its logic apart from its drawing, a caller contract of a
setting, a five-state poll and a result, and one animation state machine
for every pane. Addresses below are the 4.3U Menu's.

### The Menu's caller contract

| Wii Menu (`ipl::keyboard`) | kbdui |
|---|---|
| `KeyboardSetting` { type, initial text, stringLimit, rowLimit } | `kbdui_setting` { opt, initial } plus the word sources |
| `start(chan, setting)`, `getState()`, `State.pressOK` and the string | `kbdui_start`, `kbdui_state`, `kbdui_pressed_ok`, `kbdui_text` |
| the Wii Remote's buttons down and held, the pointer | `kbdui_input` to `kbdui_update` |
| the title text a caller sets (the parental PIN's "no PIN" line, `iplParentalDialog.cpp`) | `kbdui_setting.hint` |
| `deactivate` and `sendRelease` | `kbdui_suspend`, `kbdui_resume` |
| `MemoSetting` (8 bytes in iplsave.bin), saved by `doSave` | `kbdui_memo`, `kbdui_memo_get` |
| 14 `KeyboardType`s, each a config (`memo::Manager::config*`) | two bases, `kbdui_options`, a preset per config (`kbdui_preset_menu` names it) |
| `setSecretInputMode` | `secret` |
| `textinput::EventObserver::onSE` | the feedback queue |

No callbacks: like the Menu's callers, the app polls, and a queue rather
than a callback keeps a sound handler from closing or starting the keyboard
inside its own update.

The options are the members each config sets
(`big_text_and_configs_2026-11-30.md`, section 3): `box` the input form
(mgr+0x1C), `first` the toolbar's `setQwerty` (the letters'
`reflectSaveData`), `board_switch` `enableKeytopChange`, `linefeed`
`setLineFeedButton`, `predict` `candidatebox::setActive`, `dictionary`
`setPredictLanguageButton`, `symbols` `setSignWindowButton`, `dot`
`doNumericWithDotMode`, `separators` `visibleSeparator`, `wrap` `doWordWrap`,
`space_by_right` `enableSpaceByRight`, `cancel` `setCancelButtonCaption`,
`limit` and `rows` `limitStringLength` and `limitRowNum`. `learn`,
`repeat_typing` and `refuse_past_limit` are kbdui's. Every number config
uses the big box (`configNumeric`); `NUMERIC_BIGTEXT_WITH_DOT` differs from
`NUMERIC_WITH_DOT` only in the Menu's bookkeeping. Only the letters'
configs set limits; the Wii Number's 16 / 2 come from the Address Book, its
caller. Which config the Mii Channel uses is not traced; the Wii's manual
has predictive text only in the Message Board, hence `MII_NAME` without a
strip.

### Feedback: the Menu's sounds

Each part calls one observer (`onSE`, vtable slot 0x14) with an `SE` id,
and `ipl::keyboard::EventObserver::onSE` maps it to a sound. The events come
from one place in kbdui: each command of the controls tables takes a
snapshot of what the user can see (text, caret, board, Shift, tab, page,
prediction, strip, dialog), runs, and `ku_feedback_after` reads what changed,
so a key, a toolbar button, the D-pad and B held give the same event for
the same thing.

| Kind | The Menu's SE (id): sound (`WIPL_SE_*`) |
|---|---|
| OPEN | `Manager::start` plays `SK_OPEN` |
| FOCUS | `SE_SELECT` (4): `CHAR_FOCUS`, and the rumble |
| TYPE | `SE_CHAR_INPUT` (10): `CHAR_INPUT` |
| DELETE | `SE_CHAR_DELETE` (7): `CHAR_DELETE` |
| REFUSED | `SE_CHAR_DELETE_ERROR` (8): `CHAR_DELETE_ERROR`; a key past the limit plays SE 10, then SE 8 |
| CARET, CARET_EDGE | `SE_CHAR_CURSOR` (5), `SE_CHAR_CURSOR_FIX` (6) |
| SHIFT, MODE | `SE_KETAI_MODE_SWITCHING` (13): `SK_SWITCHING_02` (nothing when B is let go) |
| BOARD | `SE_SWITCH_TO_KEYBOARD` (22): `SK_SWITCHING_01`; `SE_SWITCH_TO_KETAI` (23): `SK_SWITCH_TO_KETAI` |
| WINDOW_OPEN | `SE_SYMBOL_PAGE_OPEN` (14), `SE_LANGUAGE_PAGE_OPEN` (19): both `SYMBOL_PAGE_OPEN` |
| WINDOW_CLOSE | the symbols window's Close: `SE_CHAR_DECIDE` (9) (`signwindow::LayoutByNW4R::onKey`, 0x81431414); the dictionary dialog: none found |
| PAGE | SE 15: `WSD_SELECT` |
| SCROLL | `SE_LINE_SCROLL` (11): `LINE_SCROLL` |
| WORD | `SE_CHAR_DECIDE` (9): `CHAR_DECIDE` |
| PREDICT | `SE_PREDICT_ON` (16) / `OFF` (17) |
| DICT | `SE_LANGUAGE_SWITCHING` (3): `SK_SWITCHING_02` |
| OK, CANCEL | `SE_CHAR_DECIDE` (9), then `SK_DECIDE_CLOSE` / `SK_CANCEL_CLOSE` |

The SE 8 at 0x81426d68 is a Korean-only branch; the US/EU one is at
0x81426df8. The Menu's SE 20/21 belong to `B_smlCptChngeBT`, a key the
US/EU pad does not show.

**Rumble.** The Menu rumbles only for `SE_SELECT` (`Manager::doRumble`,
`controller::Base::rumble`): when the console's rumble setting is on
(`WPADIsMotorEnabled`) and no pulse runs, the motor on for 7/120 s (58 ms),
then off until 0.3 s have passed; A during a pulse stops it. The Menu has no
D-pad focus (`GUIManager::update` is its only source of point-in), so the
D-pad's focus, its FOCUS 0 and its rumble are kbdui's (Monty's decision: the
controller that moved the focus rumbles). kbdui moves the focus with the
D-pad under its own controls, in a dialog and in the symbols window: the
only way to reach a button from a GameCube pad or a Classic Controller.

### Controls in the Menu

- **The Menu's controls** come from `inputform::LayoutByNW4R::updateInput`
  and `updateInputCommon` (the D-pad, Minus), `Base::enableSpaceByRight`
  (set by `configLetter`), `pctype::LayoutByNW4R::updateInput` (B held) and
  `cellphonetype::EventHandler::onTiEvent` (B on a phone key). Its Classic
  Controller adds only A, the D-pad and Minus. With the symbols window open
  `EditMemoState::updateInput` (0x8143f8a0) runs `updateInputCommon` (-
  deletes) and then gives the window only the pointer; kbdui adds the
  window's D-pad focus.
- **Repeats.** The D-pad and - follow `updateRepeatInput` (29 frames, then
  every 9). A key's repeat is `pctype::` and `cellphonetype::EventHandler::
  onTiEvent` (0x81415c38, 0x8141b8e0): only `P_key_DELETE`, `P_key_SPACE` and
  `W_CPkey_DELETE`, on each frame the key's pointed time (`GUIComponent`'s
  flight, from A going down on it) is at least 30 and a multiple of 9; only
  the key A went down on (`mbDragging`). Each repeat is a fresh press: its
  Pushed restarts from frame 0. The text box arrows' repeat is
  `inputform::EventHandler::onTiEvent` (0x814274B0): pointed time over 59
  and a multiple of 20, with no `mbDragging` check. `repeat_typing` is
  kbdui's; one predicate decides (`ku_controls.c`'s `repeats_held`).
- **The pointer leaving** (`pointer_and_multitap_2026-12-07.md`): the Menu
  sends a point outside its projection as none; the pane plays Focus-OUT
  with no sound (`GUIComponent::onPointOut`, ON_LEFT), and A sends nothing
  (`GUIManager::update` sends ON_TRIG only to a pointed component,
  0x814461F0). Back on a button it plays Focus-IN with SE 4 (ON_POINT:
  0x81415B44 QWERTY, 0x8141B718 phone pad). The Menu's keyboard is given
  KPAD's projection of the last point while the remote sees nothing
  (`Revolution::getDpdProjectionPos` has no validity test), so it likely
  keeps the key pointed and repeating; kbdui keeps it pointed but stops the
  repeat.
- **Multi-tap** ends at flight == 90 on ON_MOVE (`cellphonetype::
  EventHandler::onTiEvent`, 0x8141B988) or on ON_LEFT (`onKey(1)`,
  0x8141B830; `cellphonetype::Base::onKey` ends the letter, 0x81417AD4).
  B's backward cycle is "the last non-zero entry" (`cellphonetype::Base::
  onKey`).

### The appear and the disappear

`memo::AppearMemoState` and `DisappearMemoState`
(`fade_in_out_2026-12-06.md`) are code, not animation files: 30 frames, at
time t the shown fraction `v = s(t / 500 ms)`, `s(u) = 3u² - 2u³` (the
Menu's `hermiteInterporation` with both slopes 0), `1 - s` while it goes.
Each part is posed with lytgx's `lg_shift`:

| Part | Moved (y up in the file) | Alpha |
|---|---|---|
| text box or big box, QWERTY, phone pad, strip | `-200 (1 - v)` | `int(255 v) / 255` |
| toolbar `N_DOWN` (the buttons and their back plates) | a third of that, down | the same |
| toolbar `N_UP` (the mask at the top) | a third, up | its own |
| background | none | the same |

The pane animations run while it appears (Appear runs every part's `calc`)
and stop while it disappears (Disappear runs only the text box's), so OK
stays in the pose it was pressed in. The first Focus-IN is in the update
that turns VISIBLE. A close while it appears (the Menu's appear takes no
OK) starts the disappear from the pose reached. The letters' paper rises
from 0 to 145 units (memo) or 151 (photo letter) without fading.

### Limits in the Menu

`inputform::LayoutByNW4R::onCommand` (0x81426d9c-0x81426f0c) calls
`setLength(limit)` after the insert; for rows, `isOverRowLimit` (0x8142706C)
then `setLength` (0x81426f10-0x81426fd4). The rule lives in one place,
sdk/kbd's `kbd_text_replace`; under rule 1 the row limit is kbd's `over`
hook. The Console Nickname (limit 10) gives the "dolphzinab" example.

### The text box in the Menu

`fs_VK_textBox_a`'s `T_2l_TextBox` is 488 units wide, two rows of 37 (the
font 32 x 37). kbdui lays the rows out as the Menu's input form does while
it draws (`doBeforeDrawProcess` 0x8141FAB0, `doWordWrap` 0x8141F690,
`isOverLine` 0x8141F9E4; `word_wrap_2026-12-07.md`) in `ku_wrap.c`, measuring
with `lg_text_advance`; the pen starts each row one unit in
(`SetCursor(getScale().x, mfScrollY)`, lytgx's `lg_text_offset`). `isOverLine`
runs with word wrap off too. A word with `http://` or `https://` at its start
never moves (`findURL`); a secret field lays out its mask.

The window (`inputform::Base`, `textbox_window_2026-12-07.md` and its
addendum): the rows that reach into it are drawn moved up by the scroll and
clipped to the pane (the Menu's scissor), the caret cut the same way.
`autoScroll` (0x81420CA8) scrolls by the fewest whole rows that bring the
caret row's middle inside, over 15 frames of the same smoothstep
(`util::Animation`). Up and Down are `moveCursorUp/Down` (0x814226C8,
0x81422828) with `calcCursorPos` (0x81420618). The arrows `P_txtScrll_UP` and
`_DOWN` show at rest by `LayoutByNW4R::calc` (0x814261A0) with their
Fade_IN (11 frames) and Fade_OUT (10, then Off); A on one is command 0x18 to
`doScroll` (0x81420B90) and does nothing while a scroll runs (`isInScroll`).
The D-pad never focuses an arrow, so a pad scrolls by moving the caret.

The big box (`fs_VK_textBox_b`) draws at the file's 47 x 57: the Menu's
fields' limits make the text fit (`big_text_frames_2026-12-06.md`: 16 digits
are 469.3 of the line's 472 units, an IP address 396, ten W 412; wbf1 gives
470.0, 396.6, 411.2), and the separator bars, 117.5 units apart, fall
between groups of four digits. Its title group (the hint) is at alpha 0 in
the file with no animation, so kbdui draws it faded in.

The letter boxes (`letter_boxes_2026-12-07.md`): `my_Memo_a`
(`configLetter`) and `my_LetterL` (`configPhotoLetter`), posed at `_MailIn`'s
last frame, the Message Board's own panes hidden (`N_TopBtn`, the sender's
Mii and name, the header, `N_Pic`). The ruled body is drawn once per row, at
least 4 (`memo::InputForm::draw`'s `mnLine`, `drawBody`, `drawFooter`;
lytgx's `lg_repeat`). The text is `wbf2.brfna` (Utrillo) at 29.24 x 32,
rows 42 apart, colour 0x141414 (`memo::init`). The band of two rows stays on
the screen while the paper moves under it; `T_TouchLetter` shows the hint
until the first edit (`mbEdited`). kbdui's guesses: the arrows' place on the
memo (y 3; the photo letter's is the Menu's y -6), and the hint only over an
empty paper.

### Parts, drawing and buttons

Each part is one file: its logic is plain C on lytgx's tree and kbd, and it
describes what to draw as a list of steps (`ku_op`); only `ku_gx.c` touches
GX, so everything but the pixels runs on a PC.

| Part | Layout | File |
|---|---|---|
| background | `fs_VK_bg_a` | `ku_bg.c` |
| text box | `fs_VK_textBox_a` | `ku_textbox.c` |
| QWERTY board | `fs_VK_ascii_keytop_a` | `ku_qwerty.c` |
| phone pad, number pad | `fs_VK_cellPhone_a` | `ku_phone.c` |
| symbols window (modal) | `fs_signWindow_a` | `ku_symbols.c` |
| candidate strip | `fs_VK_predictInput_a` | `ku_strip.c` |
| toolbar | `fs_VK_toolbar_a` | `ku_toolbar.c` |
| dictionary dialog (modal) | `fs_prdicSelWidw_a` | `ku_dict.c` |
| big box | `fs_VK_textBox_b` | `ku_bigbox.c` |
| letter, photo letter | `my_Memo_a`, `my_LetterL` | `ku_letter.c` |

- **The number pad** has no layout of its own (none in `sofkeybd.ash`): it
  is the big box over the phone pad's plates, `W_CPkey_00-08` as 1-9,
  `W_CPkey_10` the 0, `W_CPkey_11` the '.' (`doNumericWithDotMode`), Enter,
  the tabs, Eng and More hidden.
- **Widescreen.** At 16:9 the panes the files flag keep their width on the
  TV (lytgx's `lg_set_aspect`, NW4R's location adjust): in the plane they
  are 608 / 832 (0.731) of the file's width (the 16:9 recording measured
  0.724 to 0.733, `ku_place.h`); the keys keep the file's width.
- **The refresh pass.** Each update that changes something clears the
  overrides, then each shown part in a fixed order sets its own and adds its
  buttons; the focus is found again by name. The buttons' order (board,
  symbols, strip, toolbar) gives the fallback focus (the first) and the
  pointer's order (last to first). A modal part keeps only its own buttons.
- **Drawing order:** background, text box and caret, toolbar, board, strip,
  symbols window. The toolbar's back panes reach up behind the keys, so it
  goes before the board, as on the Wii. Inside a part the pane the focus
  comes to is drawn last (`lg_draw_last`, the Menu's five-pane `PaneFifo`).
- **Buttons** are the layout's `B_` hit panes paired with their visual by
  the first letter (`B_key_00` with `P_key_00`, `B_CPkey_00` with
  `W_CPkey_00`). The pointer tests the `B_` pane; the D-pad and the status
  use the visual's centre. A pointer-only button (the text box arrows) is
  never a D-pad target.

**The dictionary dialog** (`tiPredictLang`; the US Menu recorded 2026-11-27)
fades in (`PRDC_FADE-IN`, 18 frames) with the toggle in use lit and
focused; A picks, B closes with nothing changed, then `PRDC_FADE-OUT` (13
frames). It shows `N_PRDCkey_US` or `N_PRDCkey_EU` by the console's region.
The Menu keeps its choice as one byte in iplsave.bin (default 0xFA) whose
encoding is not known, so `KBDUI_DICT_*` is kbdui's own numbering.

**The candidate strip** is `textinput::candidatebox` (`tiCandidateBox.cpp`);
the words are kbd's prediction where the Wii's come from eZiText. The words
stand on one line in `N_prdcTextArea` (390 units), each as wide as its text
times `widthScale` (608 / the screen's width), a margin apart (20 at 4:3, 10
at 16:9: `GetMargin_`, `CalcPaneLocate_` :983-1106). The arrows page by
measured widths (`GetNextPageIdx_`, `GetPrevPageIdx_` :1194-1240), show only
when there is more (`updateDisplay`), and slide the line in 15 frames
(`StartScrollToIdx` :1264-1305) on the smoothstep (`util::Animation::
getValue`, 0x8141F30C). A held on an arrow presses again every frame but
each 20th (`UIButton`'s hold, :1576-1585). A word is a button only inside
the area (`UITextArea::onGUIEvent` :1406-1466), and the pointed word is
clipped only on the right (`UITextArea::Draw`). A candidate's leading space
shows as the font's U+E057 (`Candidates::updateCandidate` :187-195).

### Animations: one state machine for every pane

Every pane is in one of the Menu's states (`ku_state`): NORMAL, FOCUS_IN,
FOCUS_OUT, ROLL_OVER, PUSHED, TOGGLE_ON, TOGGLE_OFF; for Shift and Caps also
ON_FOCUS_IN, ON_FOCUS_OUT, ON_NORMAL, ON_PUSHED and ON_FOCUS_OUT_OFF; for the
text box arrows FADE_IN, FADE_OUT and OFF. The inputs (`ku_input`) are the
Menu's pane events: PRESS, POINT_IN, POINT_OUT, FINISHED, CLOSE (OK or
Cancel, `cancelStateFocusIn`), ON, OFF and RELEASE for Shift and Caps, SHOW
and HIDE for the arrows. One table, `ku_next` in `ku_anim.c`, gives the next
state per machine, after `NormalButtonAnmPane`, `ToggleButtonAnmPane`,
pctype's `ShiftCapsAnmPane` (0x81415f58) and inputform's
`NormalButtonAnmPane` (0x81427B64):

- **a button:** pointed, Focus-IN then Roll-over; left, Focus-OUT then
  Normal; a press is Pushed from any state, ending in Roll-over;
- **a toggle** (the phone tabs, the dictionary plates): a press counts only
  when it is neither lit nor Pushed, and Pushed ends lit; only its part
  turns it off;
- **Shift and Caps** (`shift_caps_toggle_2026-12-06.md`): a press does
  nothing; the QWERTY part sends ON when kbd turns one on, OFF when its own
  key turns it off, RELEASE when anything else does (a letter used Shift up,
  B let go, the other of the two: they turn each other off, `onKey`
  0x8141342c). ON is Pushed when pointed (the white's blue 255 to 32 over 20
  frames) ending lit, else toggleON_Focus-OUT ending at the lit rest;
  RELEASE during toggleON_Focus-OUT only changes the state
  (ON_FOCUS_OUT_OFF), as the Menu's state 9 with its lit flag cleared;
- **the text box arrows** (`fs_VK_textBox_a_*`, animations 0-7): SHOW takes
  Off to Fade_IN, ending Normal; HIDE takes any other state to Fade_OUT,
  ending Off. The files animate `P_txtScrll_UP` only; the kind's family
  plays it on `_DOWN` too;
- **CLOSE** takes whatever is pointed or pressed to Focus-OUT, so the
  keyboard closes with no key left grown.

A *kind* (a letter key, a phone key, a tab, ...) is one row of `ku_kinds`:
its machine, the file each state plays, and the pane whose entries stand
for the family (the files animate `P_key_00` for every letter key). A
state's file plays once at 60 frames a second and ends at frame frames-1
(`AnmPane::calc`, 0x814371bc); the part animations (a dialog's fade) keep
frame `frames`. A state with no file for the kind finishes at once; a
focused pane whose kind has no Focus-IN gets a flat focus tint.

### Open questions

- No 4:3 picture of the Menu's keyboard is recorded: the 4:3 widths are the
  rule's, not measured.
- The T9 `-` moving the choice off the strip's line: the Menu's
  `ScrollToSelectedText` is called only on the Japanese path (0x81422afc,
  0x81422b84).
- The pointed word as a provisional choice (`changeSelect`,
  tiCandidateBox.cpp:513, command 0x16): what the text box shows is not
  recorded.
- No host test of a leading U+3000: Windows' argv cannot carry it to
  `kbdui_host`.
- A field without prediction hides the strip and the Eng buttons by kbdui's
  choice: no recording shows the Menu's look there.
- The memo's prediction default (on) and its dictionary numbers are
  kbdui's; the Menu's `MemoSetting` byte (0xFA) is not decoded.
- No Dolphin frame of a three-row field or of the letter boxes being typed
  (the band's place, the memo's arrows, the colours, who plays
  `_TouchLetter`). At scroll 0 with three rows or more a caret on the third
  row shows a 2-unit sliver, as the Menu's scissor would; not confirmed.
- The remote turned away while A is held on Backspace: whether KPAD keeps
  the last point, and so whether the Menu's repeat runs on.
- B on a phone key in T9, and Right while a letter or T9 word is being
  formed (`onHKBCtrlCode(32)`), are not traced.
- The strip's arrows fade in the Menu (`CandidateScrollAnmPane`, pane events
  6 and 7); kbdui shows and hides them at once.
- The photo letter's photo, header and sender's Mii stay hidden.
- The Menu draws U+E056, its return mark, at each line feed (grey,
  `textdrawer::Base::draw`, 0x81435408); kbdui draws nothing there.
- Not modelled: the Menu's incremental draw; a secret field is laid out as
  its mask where the Menu scans the real text.
- Whether the Menu keeps Caps across opens (`changeCapsLock`); kbdui starts
  with it off.
- Part animations keep frame `frames`, not frames-1.
- The initial text is not cut to the row limit.
- The Menu buzzes for a cut only after some commands (0x81426ec8); kbdui
  gives REFUSED for every cut. A non-digit refused in a number field has no
  Menu sound to copy.

## Versions

| Version | HBC | Changes |
|---|---|---|
| 0.29.3 | 1.16.13 | `kbdui.h` says who frees what (`kbdui_free` NULL-safe, `kbdui_art_free`, `kbdui_lexicon_free`), how long `kbdui_text` holds, and that a keyboard is for one thread; a dictionary folder of up to `KBD_PATH_MAX` bytes (it was cut at 160); the quick start compiles. |
| 0.29.2 | 1.16.7 | A board change leaves the text box's arrows fading. |
| 0.9.0 - 0.29.1 | 1.16.4 | The Wii Menu's timers, held-A repeat, feedback and rumble, the limit's cut, Shift and Caps, the appear and disappear, the text box's rows, scrolling and arrows, the letter boxes; the clean-up (structure, draw time, docs); `kbdui_app.h`. |
| 0.1.0 - 0.8.0 | 1.16.2 | The keyboard from the Menu's art: QWERTY, phone pad, symbols, the candidate strip, the dictionary dialog, hint, suspend, memo, field rules, presets, two bases and feedback events. |

## Licence

Public domain: no conditions. Copy, change and ship it in anything.
