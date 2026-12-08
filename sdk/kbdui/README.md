# kbdui: the Wii Menu's software keyboard as a library

kbdui is the on-screen keyboard of the Wii Menu, built from the Menu's own
layouts (`sofkeybd.ash`, drawn by [lytgx](../lytgx/README.md)) on the
keyboard logic of [kbd](../kbd/kbd.h): the QWERTY board, the phone pad with
its Abc/abc/ABC/123 tabs, the symbols window, the prediction strip and the
toolbar. An app asks for a text the way the Wii Menu's own scenes do: it
starts the keyboard with a setting, polls its state each frame, and reads
the text and "pressed OK" when it has gone.

Public domain, like the other SDK libraries. The art and the font belong to
Nintendo: the library reads the user's own copies (HBC's "Save Wii Menu art"
puts them in `sd:/wiimenu`), never ship them.

The design follows the Wii Menu's own keyboard (`textinput`, read from the
wii-ipl decomp; see `system_menu_keyboard.md` in the keyboard research
notes): one part per layout, each with its logic apart from its drawing, a
caller contract of a setting, a five-state poll and a result, and one
animation state machine for every pane.

## Use

The short way is `kbdui_app.h` (`ku_app.c`): it loads the art, the
dictionaries and the user's files from a folder, reads the Wii Remotes (with
a Classic Controller) and the GameCube controllers, rumbles as the Wii Menu
does, and draws the keyboard over the whole picture. `examples/minimal` is a
whole app on it (`make -C sdk/kbdui/examples/minimal`): it asks for one line
and shows it, or says on a text console that the art is missing.

```c
static kbdui_app app;                   // large: not on the stack
kbdui_app_open(&app, "sd:/wiimenu", NULL, NULL, NULL);   // KBDUI_E_FILE (app.ui NULL) without the art
kbdui_setting s = kbdui_app_setting(&app, KBDUI_PRESET_NORMAL);
kbdui_app_start(&app, &s);
while (kbdui_app_frame(&app, mode->fbWidth, mode->efbHeight))   // the pads, the update, the rumble, the draw
	;   // then GX_CopyDisp and the next framebuffer, as each frame
if (kbdui_pressed_ok(app.ui))
	use(kbdui_text(app.ui));
kbdui_app_close(&app);                  // the user's files saved (with paths given), all freed
```

The whole API underneath, for an app with its own input, files or drawing:

```c
kbdui_art art;                          // sofkeybd.ash and the system font, from the SD card
kbdui_lexicon lex;                      // the console's group of dictionaries (any may be missing)
static kbd_learned learned;             // the user's words (kbd.h), kbd_learned_load_file
kbdui_art_load(&art, "sd:/wiimenu/keyboard/sofkeybd.ash", "sd:/wiimenu/font/wbf1.brfna");
kbdui_art_load_font2(&art, "sd:/wiimenu/font/wbf2.brfna");   // the letters' font; optional (The letter boxes)
kbdui_lexicon_load(&lex, "sd:/wiimenu/keyboard/dict", &learned);

kbdui_memo memo;                        // the user's keyboard settings, from your save
kbdui_memo_unpack(&memo, saved_bytes, saved_len);   // the defaults for what it cannot read (none saved: 0 bytes)

kbdui *ui = kbdui_new(&art);
kbdui_setting s = { .initial = "", .hint = "Type here", .dicts = &lex.set, .memo = &memo,
                    .learned = &learned };
kbdui_preset_set(&s, KBDUI_PRESET_PREDICT);   // a base and its options, as the Wii Menu has them
s.opt.limit = 40;                       // then change any option (Bases, options and presets)
kbdui_start(ui, &s, now_ms);
while (kbdui_state(ui) != KBDUI_HIDDEN_AFTER_DISAPPEAR) {
	kbdui_input in = { .down = my_buttons_down_as_KBDUI_IN(), .held = my_buttons_held_as_KBDUI_IN(),
	                   .pointer = ir_ok, .x = lx, .y = ly };
	if (my_dialog_opens)
		kbdui_suspend(ui, 1);           // hidden, no input; kbdui_resume(ui) when it closes
	kbdui_update(ui, &in, now_ms);
	play_feedback(ui);                  // its sounds and rumble: see Feedback (after kbdui_start and kbdui_close too)
	// in the frame's draw: kbdui_draw(ui, &view), then put your GX state back
}
if (kbdui_pressed_ok(ui))
	use(kbdui_text(ui));
kbdui_memo_get(ui, &memo);              // what the user left (OK or Cancel), for the next keyboard
kbdui_memo_pack(&memo, saved_bytes);    // KBDUI_MEMO_BYTES to keep where you like
kbdui_stop(ui);                         // back to KBDUI_HIDDEN
kbdui_free(ui);
```

The keyboard reads no file but the art and the dictionaries: the learned
words and the memo's bytes are the app's to keep. `kbdui_user` (`ku_user.c`,
plain stdio) keeps both in two files the app names, if it likes:

```c
static kbdui_user user;                 // 27,180 bytes: not on the stack
kbdui_user_load(&user, "sd:/myapp/learned.txt", "sd:/myapp/memo.bin", NULL);
// setting: .learned = &user.learned, .memo = &user.memo; after each keyboard:
kbdui_memo_get(ui, &user.memo);
kbdui_user_save(&user);                 // writes only what changed
```

A file is written only when it changed (a word learned, a memo that packs
to other bytes than the one loaded), whole beside it and then put in its
place (sdk/kbd's `kbd_file_write`), so a power cut leaves the old file or the
new one; a `.part` a cut-off save left is read and put in place. The last
argument names a file to take the words from while the user has none of
their own: HBC (its keyboard test and keyboard playground) keeps both files
per Wii, named by the console ID, and starts from the `learned.txt` older
HBCs shared between Wiis (`channel/channelapp/source/kbdhost.c`).

The pointer is given in layout units (`KBDUI_W` x `KBDUI_H`, origin in the
middle, y down); the caller maps its screen to them, since only it knows how
the layout is placed on its picture. The plane is the same at 4:3 and 16:9:
the Menu stretches it over the whole picture either way, so the pointer, the
focus's centre, the scene and the view's window (`kbdui_draw`) stay in these
units and the caller's mapping does not change with the TV. A point off the
plane (outside `KBDUI_W` x `KBDUI_H`) counts as no pointer.

`down` holds the buttons that went down this frame, `held` those held down
(those that went down too). What the buttons do is the setting's `controls`
([Controls](#controls)). `held` serves what goes on while a button stays
down: as in the Menu, A on a strip arrow scrolls on and A on Backspace or
Space repeats it (with kbdui's own `repeat_typing` option, any key that
types), and under the Menu's controls the D-pad and - repeat and B
is Shift. A caller that leaves it 0 loses only those. A pointer that is lost
(`pointer` 0 after one was seen) or off the plane leaves the held key: its
repeats stop until the pointer is back on it.

`art.aspect` is the console's TV shape (`lg_console_aspect`, read by
`kbdui_art_load`; a PC test sets its own). At 16:9 every layout follows the
Wii Menu's widescreen rule (lytgx's `lg_set_aspect`): the panes the files
flag (labels, captions, titles, the big box, the toolbar's plates) keep
their width on the TV, so in the plane they are 608 / 832 (0.731) of the
file's width, while the keys keep the file's width.

## The caller contract

| Wii Menu (`ipl::keyboard`) | kbdui |
|---|---|
| `KeyboardSetting` { type, initial text, stringLimit, rowLimit } | `kbdui_setting` { opt (base, options, limit, rows), initial } plus the word sources |
| `start(chan, setting)` | `kbdui_start` |
| `getState()`: HIDDEN, APPEARING, VISIBLE, DISAPPEARING, HIDDEN_AFTER_DISAPPEAR | `kbdui_state` |
| `State.pressOK`, the result string | `kbdui_pressed_ok`, `kbdui_text` |
| the Wii Remote's buttons down and held, the pointer | `kbdui_input` { down, held, pointer, x, y } to `kbdui_update` |
| what the buttons do (the D-pad moves the caret, - is backspace, B held is Shift) | `kbdui_setting.controls`: `KBDUI_CONTROLS_MENU`, or kbdui's own (0) |
| the title text a caller sets while the text is empty (the parental PIN's) | `kbdui_setting.hint`; `kbdui_hint` says what shows |
| `deactivate` and `sendRelease` while the caller shows its own dialog | `kbdui_suspend` (shown or hidden), `kbdui_resume`, `kbdui_suspended` |
| `MemoSetting` (8 bytes in iplsave.bin: the dictionary, prediction, the sign page, the input modes), saved by `doSave` at OK and Cancel | `kbdui_memo` in `kbdui_setting.memo`, `kbdui_memo_get` after the close; `kbdui_memo_pack`/`unpack` for the app's file |
| 14 `KeyboardType`s, each a config: a combination of a few independent settings (`memo::Manager::config*`) | two bases (`kbdui_base`) and `kbdui_options`; a preset (`KBDUI_PRESET_*`) for each config, `kbdui_preset_set` |
| `setSecretInputMode`, the settings a caller adds (the parental PIN, a Mii's name) | the options `secret`, `limit`, `rows`; kbdui's own presets `KBDUI_PRESET_MII_NAME`, `KBDUI_PRESET_PIN` |
| `textinput::EventObserver::onSE`: the keyboard's sound events; the Menu's observer plays them and rumbles | `kbdui_feedback_next` after each start, update and close; `kbdui_feedback_rumbles` ([Feedback](#feedback-sounds-and-rumble)) |

No callbacks: like the Menu's callers, the app polls. `kbdui_update` returns
what the frame did as bits (`KBDUI_EV_*`); what happened, one event at a
time, is the feedback.

### Feedback: sounds and rumble

The Menu's keyboard reports each thing the user does to one observer
(`textinput::EventObserver::onSE`, with an `SE` id), and the Menu's own
observer (`ipl::keyboard::EventObserver::onSE`) plays the sound for it and,
for the focus, rumbles the Wii Remote. kbdui plays nothing and ships no
sounds (the Menu's are Nintendo's): it keeps the same events in a queue,
and the app takes them out after each `kbdui_start`, `kbdui_update` and
`kbdui_close` and plays its own:

```c
static void play_feedback(kbdui *ui) {
	kbdui_feedback fb;

	while (kbdui_feedback_next(ui, &fb)) {
		play(my_sounds[fb.kind]);       // fb.arg says more: the way a scroll went, prediction on or off
		if (kbdui_feedback_rumbles(&fb) && console_rumble_on && !my_pulse_running)
			my_pulse(fb.arg);           // the Menu's: 58 ms on, at most one per 300 ms, on the
			                            // pointing remote (arg 1) or the D-pad's controller (0)
	}
}
```

A queue rather than a callback in the setting: the API is polled, a
callback could close or start the keyboard from inside its own update, and a
PC test just prints the list (`kbdui_host`'s `fb`). It holds
`KBDUI_FEEDBACK_MAX` (16) events, the oldest going when it is full; one
update makes a few at most. `kbdui_start` empties it before its OPEN.
`kbdui_feedback_name` names each kind for logs and status reports.

The events come from one place: each command of the controls tables
(`ku_controls.c`) takes a snapshot of what the user can see change (the
text, the caret, the board, the Shift layer, the phone pad's tab, the
symbols page, prediction, the strip's scroll, the dictionary dialog), runs,
and `ku_feedback_after` reads what changed in the light of what the command
asked for: a backspace that deleted is DELETE, one that changed nothing
REFUSED. So a key, a toolbar button, the D-pad and B held give the same
event for the same thing, and the parts report nothing themselves. The
focus, the start and the close push theirs directly. A held on Backspace or
Space (Controls) repeats the key's press, and each repeat reports what that
press does: DELETE, REFUSED (`KBDUI_REFUSED_DELETE`, the Menu's SE 8, every 9
frames on an empty text) or TYPE, and no rumble, as in the Menu, where a
repeat calls the same `onKey` as a press.

| Kind (`KBDUI_FB_*`) | arg | When | The Wii Menu's SE (id): its sound (`WIPL_SE_*`) |
|---|---|---|---|
| OPEN | 0 | `kbdui_start` | `Manager::start` plays `SK_OPEN` |
| FOCUS | 1 by the pointer, 0 by the D-pad | the focus moves to a button, or the pointer comes back onto a button after leaving for none ([Controls](#controls)) | `SE_SELECT` (4): `CHAR_FOCUS`, and the rumble (the D-pad's is ours: below) |
| TYPE | 0 | a key that types: the text took a character (a symbol key's too), a space, a line feed, or a phone key's next letter; or it did not, and REFUSED follows | `SE_CHAR_INPUT` (10): `CHAR_INPUT` |
| DELETE | 0 | a backspace deleted | `SE_CHAR_DELETE` (7): `CHAR_DELETE` |
| REFUSED | `KBDUI_REFUSED_DELETE` (0) | a backspace with nothing before the caret | `SE_CHAR_DELETE_ERROR` (8): `CHAR_DELETE_ERROR` |
| REFUSED | `KBDUI_REFUSED_INPUT` (1) | a key the text did not take (the limit, the row limit, a non-digit), or one that went in mid-text and made the limit cut the text's end ([Limits](#limits)); after that key's TYPE (WORD for a candidate) | SE 8 too: the Menu's key past the limit plays `SE_CHAR_INPUT` (10), then `SE_CHAR_DELETE_ERROR` (8) |
| CARET | 0 | the caret moved | `SE_CHAR_CURSOR` (5): `CHAR_CURSOR` |
| CARET_EDGE | 0 | the caret was asked to move and could not | `SE_CHAR_CURSOR_FIX` (6): `CHAR_CURSOR_FIX` |
| SHIFT | the QWERTY layer now (`KBD_LAYER_*` bits; 0 off) | Shift or Caps on or off, B held and let go | `SE_KETAI_MODE_SWITCHING` (13): `SK_SWITCHING_02`; nothing when B is let go |
| MODE | the tab now (`KBD_MODE_*`) | a phone pad tab pressed, the lit one too; kbdui's + on the phone pad | `SE_KETAI_MODE_SWITCHING` (13): `SK_SWITCHING_02`, on every tab press |
| BOARD | the `kbd_board` now | QWERTY and the phone pad switched | `SE_SWITCH_TO_KEYBOARD` (22): `SK_SWITCHING_01`; `SE_SWITCH_TO_KETAI` (23): `SK_SWITCH_TO_KETAI` |
| WINDOW_OPEN | `KBDUI_PART_SYMBOLS` or `KBDUI_PART_DICT` | the symbols window or the dictionary dialog opens | `SE_SYMBOL_PAGE_OPEN` (14), `SE_LANGUAGE_PAGE_OPEN` (19): both `SYMBOL_PAGE_OPEN` |
| WINDOW_CLOSE | its part | it closes with nothing picked | the symbols window's Close key: `SE_CHAR_DECIDE` (9): `CHAR_DECIDE`; the dictionary dialog: none found |
| PAGE | the page now | the symbols window's arrows | SE 15: `WSD_SELECT` |
| SCROLL | -1 left, 1 right; the text box: -1 up, 1 down | the candidate strip scrolls a page; the text box scrolls its rows to the caret, or a row by its arrows ([The text box](#the-text-box)) | `SE_LINE_SCROLL` (11): `LINE_SCROLL` (the box's `autoScroll` and `doScroll` play it too) |
| WORD | 0 | a candidate taken (picked, or T9's next) | `SE_CHAR_DECIDE` (9): `CHAR_DECIDE` |
| PREDICT | 1 on, 0 off | prediction switched | `SE_PREDICT_ON` (16) / `OFF` (17): `SK_PREDICT_ON` / `OFF` |
| DICT | the `KBDUI_DICT_*` now in use | a dictionary picked in its dialog, which closes | `SE_LANGUAGE_SWITCHING` (3): `SK_SWITCHING_02` |
| OK | 0 | closing as OK (`kbdui_close` too) | `SE_CHAR_DECIDE` (9), then `SK_DECIDE_CLOSE` |
| CANCEL | 0 | closing as Cancel (`kbdui_close` too) | `SE_CHAR_DECIDE` (9), then `SK_CANCEL_CLOSE` |

Where the last column repeats a sound (SHIFT and DICT; WORD, OK and
CANCEL), an app that wants the Menu's feel can share one too. The rumble: the Menu rumbles only for `SE_SELECT` (and a pointer
targeting event that is not the keyboard's), through `Manager::doRumble` and
`controller::Base::rumble`: only when the console's rumble setting is on
(`WPADIsMotorEnabled`) and no pulse runs, the motor on for 7/120 s (58 ms),
then off until 0.3 s have passed, so one pulse per 300 ms at most; A pressed
during a pulse stops it. `kbdui_feedback_rumbles` is true for every FOCUS,
the pointer's (arg 1) and the D-pad's (arg 0); the setting, the pacing and
which controller to pulse are the app's. HBC's keyboard test gives HBC's own
pulse, timed as the Menu's (`view_rumble` with `VIEW_RUMBLE_KEYBOARD_MS`: the
motor on from the next frame until 7/120 s from the request, one pulse per
300 ms at most, A stops it), and counts the events in its status.

**The D-pad's focus is kbdui's choice, not the Menu's, and so is its
rumble.** The Menu's keyboard has no D-pad focus: only the pointer moves it
(`GUIManager::update` is the only source of its point-in), so there is no
Menu sound or rumble to copy. kbdui moves the focus with the D-pad under its
own controls, in a dialog and in the symbols window, which is the only way
to reach a button with a GameCube pad or a Classic Controller (no pointer).
Each step is FOCUS with arg 0: an app plays the focus sound (SE 4) so the
user hears where they are, and `kbdui_feedback_rumbles` says rumble, as for
the pointer (our rule, Monty's decision: the controller that moved the focus
rumbles). kbdui does not know which controller that was; the app does. HBC
pulses the remote pointing at the screen for the pointer's FOCUS, and for
the D-pad's the controller whose D-pad is down or held that frame: the Wii
Remote (a Classic Controller's D-pad pulses the remote it is plugged into),
or a GameCube controller when HOME > Controller settings > GameCube rumble is
on. A pad that did not move the focus never buzzes; the USB keyboard's
arrows and a press from the PC move no controller and pulse nothing.

The table comes from the 4.3U Wii Menu's code: each part's call to its
observer (`onSE`, the observer's vtable slot 0x14), and the observer's
switch from `SE` id to sound (`ipl::keyboard::EventObserver::onSE`).

### Controls

`kbdui_setting.controls` picks what the Wii Remote's buttons do; the pointer
and A are the same under both. Each is a table of rows (button, when it
acts, command) in `ku_controls.c`, run in order each frame.

| Button | kbdui's own (`KBDUI_CONTROLS_KBDUI`, 0) | The Wii Menu's (`KBDUI_CONTROLS_MENU`) |
|---|---|---|
| Pointer | the focus; over no button nothing is pointed (below) | the same (with no window open, the only way to move the focus) |
| A | press the focused button (nothing with the pointer over no button); held on Backspace or Space, it presses again; held on a strip arrow or a text box arrow, it scrolls on | the same |
| D-pad | the focus, to the nearest button that way | the caret, repeating while held; Up and Down a row of the text box as it shows it (the Menu's `moveCursorUp/Down`: [The text box](#the-text-box); a line of the text where the box cannot measure its rows); Right at the end of a letter (`KBDUI_LETTER`'s `space_by_right`, with nothing being formed) types a space |
| - | T9: the next candidate | backspace, repeating while held, the symbols window open too |
| B | backspace | held on QWERTY: Shift while held (the Shift key lit), off when let go; on a phone pad key: its characters backward |
| + | Shift; on the phone pad Abc, abc, ABC in turn | nothing |
| 2 | prediction on or off | nothing |

The pointer leaving a button, as the Menu's (research note
`pointer_and_multitap_2026-12-07.md`): over no button, or off the picture
(the Menu sends a point outside its projection rect as none), the pointed
pane plays its Focus-OUT with no feedback (`GUIComponent::onPointOut`,
ON_LEFT), nothing is pointed or lit, and A or B presses nothing (the Menu's
`GUIManager::update` sends ON_TRIG only to a pointed component, 4.3U
0x814461F0). Back on a button, that one plays Focus-IN with FOCUS 1 (SE 4 and
the rumble, the Menu's ON_POINT: 4.3U 0x81415B44 QWERTY, 0x8141B718 phone
pad), the button it left too. kbdui keeps the focus meanwhile, for the
D-pad: **ours, not the Menu's** (it has no D-pad focus), the first D-pad step
under kbdui's controls shows the focus where it was (Focus-IN, FOCUS 0)
without moving it, and the next ones move it; A then presses it. A GameCube
pad, a Classic Controller or a remote held sideways with no pointer ever
seen always has a focused key, lit. Under the Menu's controls the D-pad
moves the caret, so the focus stays unshown until the pointer comes back,
as on the Menu. **The pointer lost** (the remote turned away, `pointer` 0)
is kbdui's choice too: the focused key stays pointed and lit and A presses
it, as on the Menu, whose keyboard is given KPAD's projection of the
remote's last point while it sees nothing (`Revolution::getDpdProjectionPos`
has no validity test; that KPAD keeps the last point is the SDK's rule, not
checked in the Menu); but A held does not repeat, and back on the key the
repeat's wait starts again, so a held Backspace never runs on with no
pointer on the screen.

A repeat acts when the button goes down, again 29 frames later (483 ms),
then every 9 frames (150 ms), as the Menu's `updateRepeatInput`. A button
counts as held only while it stays down from a press the same table took:
one held when a dialog opens or closes acts again only after it is let go.

A held on a key repeats by another rule, the Menu's keyboards' own
(`pctype::EventHandler::onTiEvent` and `cellphonetype::EventHandler::
onTiEvent`, 4.3U 0x81415c38 and 0x8141b8e0; `KU_KEY_REPEAT_*`), under both
controls:

- Only Backspace and Space repeat (without kbdui's `repeat_typing`,
  below): QWERTY's `P_key_DELETE` and `P_key_SPACE`, and the phone pad's and the number pad's `W_CPkey_DELETE`.
  Letters, digits, symbols, Enter, Shift, Caps, the toolbar and the phone
  pad's letter keys press once however long A is held.
- The key is pressed again on each frame its pointed time is at least 30
  frames and a multiple of 9: 36 frames after A went down on it (600 ms),
  then every 9 (150 ms). Its pointed time is the Menu's flight
  (`GUIComponent`'s, `pt_since` here): it starts when A goes down on the key.
- Only the key A went down on repeats (the Menu's `mbDragging`), until A is
  let go. The pointer off it (onto another key, over no button, or off the
  picture) or lost stops the repeats; back on it with A still held, they
  start again 36 frames later. The pointer sliding onto another key with A
  held presses nothing there.
- Each repeat is a fresh press: the same command and the same feedback
  (DELETE, or REFUSED with nothing to delete, so an empty text gives a
  REFUSED every 9 frames; Space a TYPE), no rumble, and the key's Pushed
  starts again from its frame 0 (Pushed is 20 frames long, so while the
  repeats run the key shows its first 9 frames again and again).

**kbdui's addition, not the Menu's:** the `repeat_typing` option (0 in
every preset, so a preset keeps the Menu's rule) makes every key that types
repeat by the same rule, with the same per-repeat Pushed and feedback:
letters, digits and symbols (QWERTY, the symbols window, the number pad, a
phone key on the 123 tab), Space, Backspace, and Enter where it types a line
feed. One predicate decides (`ku_controls.c`'s `repeats_held`). Keys that
change a state rather than the text never repeat: Shift, Caps, the board
switches and More, the toolbar's OK and Back/Quit, Eng, the phone tabs, a
strip word, a dictionary. Nor do the phone pad's letter keys (the Abc, abc
and ABC tabs): a press there steps the key on to its next letter (multi-tap)
or adds a key to the T9 word, so a repeat would cycle the letter every 9
frames, not type more; on the 123 tab the same keys type digits and repeat.
Shift is one-shot as for any press: a capital first, then small letters.
The repeat follows the focus, not the pointer, so it works the same with a
GameCube pad or a Classic Controller, whose D-pad moves the focus under
kbdui's controls: A held on the focused key repeats it, and the D-pad taking
the focus off and back restarts the 36-frame wait.

A dialog's table has no key repeat; under the Menu's controls the symbols
window's table repeats a symbol key with `repeat_typing`.
The strip's arrows keep their own (The candidate strip, Hold).

A held on the text box's scroll arrows repeats by a third rule of the
Menu's (`inputform::EventHandler::onTiEvent`, 4.3U 0x814274B0;
`KU_ARROW_REPEAT_*`, `ku_controls.c`'s `arrow_repeats_now`), under both
controls: the pointed arrow scrolls again on each frame its pointed time is
over 59 frames and a multiple of 20, so 60 frames after A went down on it
(1 s), then every 20 (333 ms), until no rows are left that way. The pointer
off it stops the repeats; back on it with A held they start again 60 frames
on. Unlike a key's, A need not have gone down on the arrow (the Menu checks
no `mbDragging` there). Each repeat is a press: Pushed again and SCROLL.

The PC tests (`test_kbdui.py`) check the key repeat
with `kbdui_host`'s `down:a` held across `wait`s; it is not checked on a Wii
yet, since `hbc.py key` presses a button for one frame only.

B on a phone key starts, on a new key, at the last entry of its cycle, which
includes the digit: key 2 ("ABC2") gives 2, then C, then B; on the key it is
on, it steps back one, wrapping to the last. This is the Menu's rule ("the
last non-zero entry", `cellphonetype::Base::onKey`); A steps forward from the
first.

A phone key's letter (multi-tap) ends, and the key's next press starts a new
one, as the Menu's: 90 frames (1.5 s, kbd's `KBD_TAP_MS`) after the key's
last press, A or B, while the pointer stays on it (the Menu's flight == 90 on
ON_MOVE, `cellphonetype::EventHandler::onTiEvent`, 4.3U 0x8141B988), or at
once when the pointer leaves the key, for another button or none (ON_LEFT
sends `onKey(1)`, 0x8141B830, and `cellphonetype::Base::onKey` ends the
letter of the key left, 0x81417AD4; `kbd_tap_end`). Ours: the D-pad's focus
counts as the pointer, so it times out on the key the same way and ends at
once when a step takes the focus off the key; a lost pointer leaves the key
pointed, so the letter goes on until its 90 frames.

A dialog (the dictionary dialog) takes its own table under both controls:
the D-pad moves its focus, A presses, B is its cancel, and nothing repeats;
under the Menu's controls - does nothing there, as in the Menu. Under the
Menu's controls the symbols window takes a table of its own, after the
Menu's `EditMemoState::updateInput` (4.3U 0x8143f8a0): with the dictionary
dialog open the Menu takes only the dialog's input, but it runs
`updateInputCommon` (- is backspace, repeating) before it checks for the
symbols window, which then takes only the pointer. So - deletes with the
window open, and the D-pad never moves the caret. The D-pad moves the
window's focus (kbdui's addition: the Menu's D-pad does nothing there, and a
pad without a pointer needs it), A presses (repeating a symbol key with
`repeat_typing`), and B does nothing. A suspend lets go of every held button
and of B's Shift.

The Menu's controls come from the 4.3U Menu's code: `inputform::
LayoutByNW4R::updateInput` and `updateInputCommon` (the D-pad, Minus),
`Base::enableSpaceByRight` (set by `configLetter`, cleared by the other
configs), `pctype::LayoutByNW4R::updateInput` (B held) and
`cellphonetype::EventHandler::onTiEvent` (B on a phone key). Its Classic
Controller adds only A, the D-pad and Minus, so a caller maps those the same.

### States

```
HIDDEN --start--> APPEARING --500 ms--> VISIBLE
APPEARING / VISIBLE --OK / Cancel / kbdui_close--> DISAPPEARING --500 ms--> HIDDEN_AFTER_DISAPPEAR
HIDDEN_AFTER_DISAPPEAR --stop--> HIDDEN
```

Input is read only while VISIBLE. APPEARING and DISAPPEARING are the 4.3U
Menu's `memo::AppearMemoState` and `DisappearMemoState` (research note
`fade_in_out_2026-12-06.md`): code, not animation files. Each lasts 30
frames (500 ms on kbdui's clock); at time t the shown fraction is the
smoothstep `v = s(t / 500 ms)`, `s(u) = 3u² - 2u³` (the Menu's
`hermiteInterporation` with both slopes 0), `1 - s` while it disappears.
Each part is posed with `lg_shift`:

| Part | Moved (y up in the file) | Alpha |
|---|---|---|
| text box or big box, QWERTY board, phone pad, strip (their roots) | `-200 (1 - v)`: 200 units down at the start | `int(255 v) / 255` |
| toolbar `N_DOWN` (Back, OK, the board switch, the back plates) | a third of that, down | the same |
| toolbar `N_UP` (the mask at the top) | a third, up | its own |
| background | none | the same |

The caret moves with the box and takes the same alpha. Neither state takes
input or points a focus: the first Focus-IN is in the update that turns
VISIBLE, which reads input as usual (the Menu's first focus is the frame
after t = 30). The pane animations go on while it appears (the Menu's
Appear runs every part's `calc`) and stop where they are while it
disappears (its Disappear runs only the text box's): OK stays in the pose
it was pressed in as the keyboard goes. Neither draws the symbols window or
the dictionary dialog. A close while it appears (kbdui's own case: the
Menu's appear takes no OK) starts the disappear from the pose the appear
reached, so it takes as long to go as it had run.

### Bases, options and presets

The Wii Menu has 14 keyboard configs, and each is one combination of a few
independent settings (the keyboard research's
`big_text_and_configs_2026-11-30.md`, section 3: every member each config
sets). kbdui names those settings: a keyboard is one of two **bases**, styled
by **options** (`kbdui_options`), and a **preset** is a ready-made set of
options, one for each Menu config and a few of kbdui's own. Start from a
preset and change what you like:

```c
kbdui_preset_set(&s, KBDUI_PRESET_NUMERIC_DOT);   // s.opt: an IP address, as Wii Settings has it
s.opt.limit = 15;                                 // the field's own limit, as the Menu's callers give it
```

| Base | What it is |
|---|---|
| `KBDUI_BASE_TEXT` | the text keyboard: the QWERTY board and the phone pad, the symbols window, the prediction strip, the dictionary dialog |
| `KBDUI_BASE_NUMBER` | the number pad: the phone pad's plates held to the digits (the Menu's `doNumericMode`), backspace, and a '.' key if asked for |

| Option | Values | For | Menu member |
|---|---|---|---|
| `box` | `KBDUI_BOX_NORMAL` (`fs_VK_textBox_a`, two lines), `KBDUI_BOX_BIG` (`fs_VK_textBox_b`, one big line), `KBDUI_BOX_LETTER`, `KBDUI_BOX_PHOTO_LETTER` | both | the input form (mgr+0x1C) |
| `first` | `KBD_QWERTY`, `KBD_PHONE`, or `KBDUI_FIRST_SAVED` (the board the user left, from the memo) | text | toolbar `setQwerty`; the letters' `reflectSaveData` |
| `board_switch` | 0/1: the toolbar's QWERTY / phone pad switch | text | `enableKeytopChange` |
| `linefeed` | 0/1: the Enter keys (0 hides them) | text | `setLineFeedButton` |
| `predict` | 0/1: the prediction strip | text | `candidatebox::setActive` |
| `dictionary` | 0/1: the Eng buttons (the dictionary dialog); needs `predict` | text | `setPredictLanguageButton` |
| `symbols` | 0/1: the More buttons (the symbols window) | text | `setSignWindowButton` |
| `learn` | 0/1: the words typed are learned; needs `predict` | text | kbdui's (an address or a name learns nothing) |
| `dot` | 0/1: the '.' key right of the 0 | number | `doNumericWithDotMode` |
| `separators` | 0/1: the three bars that split the big box in four | big box | `visibleSeparator` |
| `wrap` | 0/1: word wrap in the normal box; a row limit of 1 turns it off; without it rows break at the character ([The text box](#the-text-box)) | both | `doWordWrap` |
| `space_by_right` | 0/1: Right at the end of the text types a space (the Menu's controls) | both | `enableSpaceByRight` |
| `repeat_typing` | 0/1: A held repeats every key that types, not only Backspace and Space ([Controls](#controls)); 0 in every preset | both | kbdui's (the Menu has none) |
| `refuse_past_limit` | 0/1: a key typed into a full field, or a change that takes the text past the row limit; 0, the Menu's rule, puts it in and cuts the text's end back to the limit (for rows, where the next row would start), 1 refuses it whole ([Limits](#limits)); 0 in every preset | both | kbdui's (0 is the Menu's `setLength` after the insert, and after `isOverRowLimit` for rows) |
| `secret` | 0/1: a '*' for each character, nothing predicted or learned | both | `setSecretInputMode` (the caller's) |
| `cancel` | the toolbar's cancel caption; NULL is "Quit"; copied at the start (63 bytes), as the hint is | both | `setCancelButtonCaption` |
| `limit`, `rows` | characters and lines, 0 for none | both | `limitStringLength`, `limitRowNum` |

An option that means nothing for the base or the box is ignored, and a few
follow from others; `kbdui_options_effective` gives what kbdui uses and
`kbdui_options_get` what a started keyboard uses. The number pad has no other
board, no Enter and no prediction; the dot is only the number pad's; the bars
only the big box's; `dictionary` and `learn` need `predict`; `secret` turns
`predict` off, and with it `dictionary` and `learn`; `rows` 1 turns `wrap` off; `KBDUI_FIRST_SAVED` needs the board
switch. A base or a box out of range is refused (`KBDUI_E_UNSUPPORTED`).
Only the parts the options need are opened and drawn.

The presets mirror the Menu's configs, named after its `KeyboardType`
(`kbdui_preset_menu` gives that name in the Menu's own spelling);
`tests/host/test_kbdui.py` checks each against its row of the research's
table. Options a config does not set are 0, the limits too: only the
letters' configs set any (256 / 16). Every other field's limits are its
caller's (the Menu's `KeyboardSetting` gives them through `ipl start`), so a
caller sets `limit` and `rows` itself, even the Wii Number's 16 / 2, which
the Address Book, the config's one caller, gives (not the config). kbdui's
own presets stand for one field each and carry that field's limits.

| Preset | Menu config | Base, box | First, switch | Enter | Strip, Eng, More | Other |
|---|---|---|---|---|---|---|
| `KBDUI_PRESET_DEFAULT` | 0 `DEFAULT` | text, normal | QWERTY, yes | yes | yes, yes, yes | wrap |
| `KBDUI_PRESET_LETTER` | 1 `LETTER` | text, letter | saved, yes | yes | yes, yes, yes | wrap, Right types a space, "Back", 256 / 16 |
| `KBDUI_PRESET_PHOTO_LETTER` | 2 `PHOTO_LETTER` | text, photo letter | saved, yes | yes | yes, yes, yes | as LETTER |
| `KBDUI_PRESET_NUMERIC` | 3 `NUMERIC` | number, big | digits | no | no | (a port, the Settings' PINs) |
| `KBDUI_PRESET_NORMAL` | 4 `NORMAL_WITHOUT_LINEFEED` | text, normal | QWERTY, yes | no | no, no, no | |
| `KBDUI_PRESET_NORMAL_SIGN` | 5 `NORMAL_WITHOUT_LINEFEED_WITH_SIGN` | text, normal | QWERTY, yes | no | no, no, yes | |
| `KBDUI_PRESET_BIG` | 6 `NORMAL_BIGTEXT_WITHOUT_LINEFEED` | text, big | QWERTY, yes | no | no, no, no | (the console's nickname) |
| `KBDUI_PRESET_ONLY_QWERTY` | 7 `ONLY_QWERTY_WITHOUT_LINEFEED_AND_SIGN` | text, normal | QWERTY, no | no | no, no, no | (a network name, a key, an e-mail address) |
| `KBDUI_PRESET_ONLY_QWERTY_BIG` | 8 `ONLY_QWERTY_BIGTEXT_WITHOUT_LINEFEED_AND_SIGN` | text, big | QWERTY, no | no | no, no, no | |
| `KBDUI_PRESET_NUMERIC_DOT` | 9 `NUMERIC_WITH_DOT` | number, big | digits | no | no | the dot |
| `KBDUI_PRESET_NUMERIC_DOT_BIG` | 10 `NUMERIC_BIGTEXT_WITH_DOT` | number, big | digits | no | no | as 9 (an IP address) |
| `KBDUI_PRESET_BIG_SIGN` | 11 `NORMAL_BIGTEXT_WITHOUT_LINEFEED_WITH_SIGN` | text, big | QWERTY, yes | no | no, no, yes | (the Address Book's nickname) |
| `KBDUI_PRESET_WII_NUMBER` | 12 `NUMERIC_WITH_SEPERATOR` | number, big | digits | no | no | the bars (the Address Book's Wii Number, which gives 16 / 2) |
| `KBDUI_PRESET_PREDICT` | 13 `PREDICT_WITHOUT_LINEFEED` | text, normal | QWERTY, yes | no | yes, yes, yes | wrap (kbdui 0.7's `TEXT`) |
| `KBDUI_PRESET_MII_NAME` | kbdui's | text, normal | QWERTY, yes | no | no, no, yes | 10 characters, one row |
| `KBDUI_PRESET_PIN` | kbdui's | number, big | digits | no | no | secret, 4 digits, one row (`iplParentalDialog`) |

Every number config uses the big box, as the Menu's `configNumeric` does;
`NUMERIC_BIGTEXT_WITH_DOT` differs from `NUMERIC_WITH_DOT` only in the
Menu's bookkeeping. A Mii's name is 10 UTF-16 characters (sdk/mii's
`MII_NAME_MAX`); kbdui's limit counts code points, so a character outside the
BMP takes two of the Mii's ten but one of the limit. Which config the Mii
Channel picks is not traced; the Wii's manual has predictive text only in the
Message Board, hence no strip.

A digits field takes only the digits 0-9 (and '.' with `dot`): `kbd_text`
refuses anything else at the text itself, so the caller's initial text keeps
only those, and shift and caps do nothing. The initial text is also cut to
the limit.

### Limits

`limit` counts characters (code points, as `kbd_text.max_chars`), and the
keyboard's buffer (`KU_TEXT_BYTES`, 512 bytes of UTF-8) limits too. What a key
typed into a full field does is the `refuse_past_limit` option; the rule
lives in one place, sdk/kbd's `kbd_text_replace`, which every kind of typing
goes through.

- **0, the Menu's rule (every preset).** The character goes in, then the text
  is cut back to the limit at its end, a whole character at a time (never half
  of a UTF-8 sequence): the Menu's `inputform::LayoutByNW4R::onCommand` (4.3U
  0x81426d9c-0x81426f0c) calls `setLength(limit)` after the insert. At the end
  of the text the new character is the one cut, so the text stays as it was.
  Typed mid-text the new character stays, the caret after it, and the last
  character falls off: the Console Nickname (limit 10) holding "dolphinabc",
  caret after "dolph", `z` gives "dolphzinab".
- **1, kbdui's own rule.** The key's character is refused, mid-text too: the
  text and the caret stay as they were, and nothing the user typed is ever
  cut. The key still does the rest: it uses up Shift and settles a multi-tap
  letter or T9 word being formed.

Either way the key gives TYPE then REFUSED `KBDUI_REFUSED_INPUT` (the Menu's
SE 10, then SE 8), mid-text as at the end; under the Menu's rule the TYPE is
for the character that went in and the REFUSED for the cut.

What goes in more than one character at a time follows the same rule: a
candidate taken from the strip, or a T9 word, is cut where it reaches the
limit at the end of the text, and each phone key pressed in a T9 word
typed mid-text cuts one more character off the end (a backspace in the word
does not bring it back). A multi-tap letter's first press is one character
typed; its next presses change that letter in place and cut nothing. A
number field and the PIN take the same rule (the digits filter comes first:
a non-digit is refused, whatever the option).

The row limit (`rows`) counts the rows the text box lays the text out in
([The text box](#the-text-box): after word wrap and the box's edge; the
text's lines where the box cannot measure its rows) and follows the same
option, after every command that changed the text, Enter or any other key:

- **0, the Menu's rule.** The change goes in, then the text is cut where row
  `rows` + 1 would start (`onCommand` at 4.3U 0x81426f10: `isOverRowLimit`,
  then `setLength`): at a line feed, the line feed and all after it; at a
  character over the box's edge, that character on; at a word moved by word
  wrap, the part of the word that no longer fits the last row. Typed
  mid-text, the text's end falls off, as under the character limit.
- **1, kbdui's own rule.** A change that takes the text past the limit, or
  further past it (more rows than before), is refused whole: the text and the
  caret stay as they were (sdk/kbd's `kbd_text.over`, as for the character
  limit). A candidate whose word fits but whose space does not goes in
  without the space; a T9 key whose longer word does not fit is not kept.

Either way the key gives its own event, then REFUSED `KBDUI_REFUSED_INPUT`.
The caller's initial text is not cut to the row limit (To do). Under rule 1
a prefilled text over it takes every change that leaves it no more rows,
uncut, so Backspace deletes it back under the limit, and refuses one that
adds a row; under rule 0 the first change cuts it.

### The text box

`fs_VK_textBox_a`'s text pane, `T_2l_TextBox`, is 488 units wide and holds two
rows (76 units high, the font 32 x 37). kbdui lays the text out into rows as
the Menu's input form does while it draws (4.3U `doBeforeDrawProcess`
0x8141FAB0, `doWordWrap` 0x8141F690, `isOverLine` 0x8141F9E4; the research
note `word_wrap_2026-12-07.md`), in `ku_wrap.c`, measuring each character with
the art's `advance` (lytgx's `lg_text_advance` in the system font: the pen's
advance with the pane's spacing). The pen starts each row one unit in, as
the Menu's (`SetCursor(getScale().x, mfScrollY)`): lytgx's `lg_text_offset`
moves the pane's text one unit right.

- A line feed ends its row (the Menu draws its return mark there, To do).
- A character whose advance would take the pen to the box's edge or past it
  starts a new row (`isOverLine`). This runs with word wrap off too, so a
  field without `wrap` breaks its rows at the character, as the Menu's do.
- With `wrap`, at the start of each word (a run up to a space or a line
  feed) the word goes to a new row when it does not fit what is left of its
  row; the space before it stays at the end of the row before. A word as
  wide as the box or wider stays and breaks at the character. A word with a
  hyphen after its first character breaks after the hyphen instead of
  moving, and a part after a hyphen moves even when it is wider than the box.
  A word with `http://` or `https://` (any case) at its start or after a
  character that is no ASCII letter or digit never moves (`findURL`).
- A secret field lays out its mask, one asterisk a character.

The box is a window two rows high (37 units a row, the Menu's
`getLineHeight`) on all the rows, as the Menu's `inputform::Base` (research
note `textbox_window_2026-12-07.md`, with its addendum):

- **Drawing.** kbdui puts into the pane the rows that reach into the window
  (the two it holds, and a third partly shown while it scrolls), moves the
  text up by the scroll with `lg_text_offset`, and clips the pane by its own
  rectangle (`lg_clip`), as the Menu draws every row moved up by its scroll
  inside a scissor at the pane. The caret is cut to the pane top and bottom
  the same way, so a caret on a row scrolling out shows only its part in
  the box.
- **Following the caret.** After an edit or a caret move (a command that
  types, deletes, moves the caret or takes a word, whether it changed
  anything or not, and any change of the text or the caret), the window
  scrolls by the fewest whole rows that bring the caret row's middle inside
  the box (`autoScroll`, 4.3U 0x81420CA8). The scroll runs 15 frames on a
  smoothstep (`util::Animation`, a Hermite curve with both slopes 0) and
  gives SCROLL (-1 up, 1 down; the Menu's SE 11). A caret move while it runs
  waits for its end. The caller's initial text opens at the top, the caret
  hidden below when the text is longer (the Menu's `init`).
- **Up and Down** (the Menu's controls) move the caret a row as the box
  shows it (`moveCursorUp/Down`, 0x814226C8, 0x81422828): to the character
  under the caret's x on the row above or below, after it when x is past
  its middle (`calcCursorPos`, 0x81420618); past a row's end, before the
  space a word wrap left there, at the end of a row broken at the edge. Up
  from a caret scrolled out above the window goes to the row just above the
  window. Up on the first row goes to the text's start, Down on the last to
  its end (CARET_EDGE when the caret is there already).
- **The scroll arrows** `P_txtScrll_UP` and `P_txtScrll_DOWN` (in
  `N_txt_scrl`, at the box's right). At rest (`LayoutByNW4R::calc`, 4.3U
  0x814261A0) up shows while rows lie above the window, down while rows lie
  below the two it holds; each change fades the arrow in (`Fade_IN`, 11
  frames) or out (`Fade_OUT`, 10 frames, then `Off`) ([Animations](#animations-one-state-machine-for-every-pane)).
  Both start Off. A shown arrow is a button for the pointer only: pointed,
  it grows (Focus-IN) with FOCUS (the Menu's SE 4 and its rumble); A on it
  scrolls the window one row its way over the same 15 frames, with SCROLL
  (command 0x18 to `doScroll`, 0x81420B90, SE 11) and its Pushed, and leaves
  the caret where it is, even outside the window, until the next edit or
  caret move brings the window back. A does nothing while a scroll runs (the
  Menu's `isInScroll`); held, it repeats ([Controls](#controls)). The D-pad
  never focuses an arrow, under either controls: a GameCube pad or a Classic
  Controller scrolls the box by moving the caret. An arrow that hides while
  pointed keeps the focus, taking no press, until the pointer leaves it, so A
  there never lands on a key the pointer is not on.
- **`kbdui_textbox()`** reports the window: the rows, the first one drawn,
  the caret's row, the scroll, whether a scroll runs, and whether rows lie
  above or below (the arrows' `up` and `down`, at rest).

An art with no `advance`
(an app's own) gets plain rows: the whole text, a row at each line feed, and
Up and Down go by the text's lines. The big box is never broken into rows;
a line wider than its pane shows the end that fits, measured back from the
end with the `advance` (without one, the whole line). The letters put the 32
rows around their band in the text pane.

### The big box

`fs_VK_textBox_b` draws one line at the file's 47 x 57 size. The Menu never
shrinks, scrolls or spaces it: its fields' limits make the text fit (frames
of the 4.3U Menu, `big_text_frames_2026-12-06.md`: 16 digits are 469.3 of the
line's 472 units, an IP address 396, ten W 412), and the separator bars,
117.5 units apart, fall between groups of four digits by themselves. The
system font gives the same widths (wbf1 at 47: 470.0, 396.6, 411.2;
`test_real_font_fits_the_menus_limits` with `WIIFMT_FONT`), so kbdui draws at
the file's size too. A big text field started with no limit, or a longer one
than the Menu's, can grow past the line: the box then shows the line's end
that fits, as the normal box shows a long text's end.

### The letter boxes

`KBDUI_BOX_LETTER` and `KBDUI_BOX_PHOTO_LETTER` (the presets `LETTER` and
`PHOTO_LETTER`) show the Message Board's paper as the 4.3U Menu does while
its keyboard is up (research note `letter_boxes_2026-12-07.md`): `my_Memo_a`
(the Menu's `configLetter`) and `my_LetterL` (`configPhotoLetter`), both in
`sofkeybd.ash`, in `ku_letter.c`. It is the text box's model ([The text
box](#the-text-box): the same rows, auto scroll, arrows, Up and Down) with
the paper's look:

- The paper is posed at `_MailIn`'s last frame (the files' rest pose is
  hidden: alpha 0, `my_LetterL`'s `N_MemoRoot` at scale 0). The Message
  Board's own panes are hidden: its left and right arrows (`N_TopBtn`), the
  sender's Mii and name, the header's text, the photo (`N_Pic`) and the send
  animation's panes.
- The ruled body is drawn once per row of the text, at least 4
  (`memo::InputForm::draw`'s `mnLine`): the memo's `N_Body` (one row, 42
  high) per row, the photo letter's (168: four rows) per 4 rows, with the
  footer under the last (`drawBody`, `drawFooter`; lytgx's `lg_repeat`).
- The text is in the letter font, `wbf2.brfna` (WiiBitmapFontType2: the
  Utrillo face the layouts name), at the file's 29.24 x 32 with a line space
  of 10 (rows 42 apart), coloured 0x141414 (`memo::init`). Without
  `kbdui_art_load_font2` (a card HBC saved the art to before kbdui 0.21.0
  has no `wbf2.brfna`) the letters draw and measure in the system font.
  Every row shows on the paper.
- The window is a band of two rows: the auto scroll keeps the caret's row in
  it by whole rows (15 frames, `KBDUI_FB_SCROLL`), and the whole paper moves
  up by the scroll under it (`N_Memo`'s y), the band and the arrows staying
  on the screen. The arrows are the paper's own `P_txtScrll_UP` and `_DOWN`
  with its files' fades.
- `T_TouchLetter`, the grey hint, shows the setting's hint over an empty
  paper until the text is first edited (the Menu's `mbEdited`).
- As the keyboard appears the paper's root rises from 0 to 145 units (memo)
  or 151 (photo letter) as a smoothstep over 30 frames, never faded
  (`AppearMemoState`); the disappear takes it back down. The other parts
  drop and fade as for any field.

Art without these layouts (an app's own) shows the normal box for both.
kbdui's choices where the Menu was not traced: the arrows' place on the memo
(the photo letter's is the Menu's y -6; the memo's is put the same distance
from its band, y 3), and the hint only over an empty paper.

### The hint

`kbdui_setting.hint` shows greyed in the box (the text box's or the big
box's `T_title_text`, where the Menu puts a title: top left, smaller than the
text, in both boxes as the Menu's frames show) while the text is empty,
and goes with the first character, as the parental PIN's "no PIN" line does
(`iplParentalDialog.cpp`, `stt_wait_input`). The big box's title group is
at alpha 0 in its file with no animation for it (the Menu shows it in code),
so kbdui draws that layout as faded in. The Menu's IP address field opens
empty with its hint; its Wii Number field has none (the caller passes none).

### Suspend

While the app shows something of its own over the keyboard (a dialog, the
HOME menu), `kbdui_suspend(ui, hidden)` stops input as the Menu's
`deactivate` and `sendRelease` do: what was pointed or pressed goes back to
rest, and with `hidden` nothing is drawn. The text, caret, board, page,
dictionary and strip stay; the state machine and the animations go on.
`kbdui_resume` takes input again and points the focus again; the first
update with the pointer on the picture gives the focus to what it points at,
moved or not (`sendRelease` is an update with no point, so the Menu's next
frame meets the pointer anew; elsewhere the pointer moves the focus only when
it moves, so the D-pad can take it). Only an open
keyboard (APPEARING or VISIBLE) is suspended; start, close and stop end it.

### The memo

`kbdui_memo` is the Menu's `MemoSetting`: the dictionary, prediction on or
off, the symbols page, the board a letter field opens on and the phone pad's
tab. The start opens with it (values out of range read as the defaults);
OK and Cancel alike take what the user left (`ku_memo_take`), and
`kbdui_memo_get` gives it for the next start. A field takes only what it lets
the user change: the number entry changes nothing, a field without
prediction keeps the dictionary and prediction, one without the board switch
keeps the board. The dictionary changes only when the user picks another in
the dialog, so `KBDUI_DICT_DEFAULT` goes on following the console's language
until then; prediction counts only where the dictionary has a word list
(without one kbd starts with prediction off, and the user's choice is kept).

The Menu saves its memo only for its letter configs (`iplKeyboard.cpp`,
:465-485, in the decomp); kbdui saves only what the field allows, which for
the number entry is nothing, as in the Menu, and for any letter field is
what that field let the user change.

`kbdui_memo_pack` writes 8 bytes: the format's revision (1), the dictionary
(0xFF for the console's), prediction, the page, the board, the mode and two
zeros. `kbdui_memo_unpack` gives -1 for a short blob, another revision, a
value out of range or a non-zero pad, with the defaults for what it could not
read, so an app can write the 8 bytes in place: a write cut off reads back as
the defaults.

## Parts

Each part is one file: its logic (what it shows: overrides on its layout,
the buttons it adds, its animations) is pure C on lytgx's tree and kbd, and
it describes what to draw as a list of drawing steps (`ku_op`). Only
`ku_gx.c` touches GX, and it only carries out those steps. So everything
but the pixels runs on a PC.

| Part | Layout | File | Shows when |
|---|---|---|---|
| background | `fs_VK_bg_a` | `ku_bg.c` | always |
| text box | `fs_VK_textBox_a` | `ku_textbox.c` | always |
| QWERTY board | `fs_VK_ascii_keytop_a` | `ku_qwerty.c` | the board under is QWERTY |
| phone board | `fs_VK_cellPhone_a` | `ku_phone.c` | the board under is the phone pad or the digits |
| symbols window | `fs_signWindow_a` | `ku_symbols.c` | the symbols board is open (modal) |
| candidate strip | `fs_VK_predictInput_a` | `ku_strip.c` | always |
| toolbar | `fs_VK_toolbar_a` | `ku_toolbar.c` | always |
| dictionary dialog | `fs_prdicSelWidw_a` | `ku_dict.c` | the Eng button; modal |
| big box | `fs_VK_textBox_b` | `ku_bigbox.c` | the big box option (every number field) |
| letter, photo letter | `my_Memo_a`, `my_LetterL` | `ku_letter.c` | the letter boxes (optional layouts: [The letter boxes](#the-letter-boxes)) |

The number pad has no layout of its own (no ten-key layout is in
`sofkeybd.ash`; recording of 2026-11-27): it is the big box over the
phone pad's plates. The phone part shows one *face* per board: on
`KBD_DIGITS` the keys `W_CPkey_00-08` are 1-9, `W_CPkey_10` the 0,
`W_CPkey_DELETE` backspace and, with the dot, `W_CPkey_11` labelled "." (the
Menu's `doNumericWithDotMode`), and Enter, the tabs, Eng and More are hidden; on
`KBD_PHONE` the pad as before. The toolbar hides its board switch and its
tray. At 16:9 the big box is narrower than its file by the widescreen
rule (its panes are location adjusted, 0.731; the 16:9 recording measured
0.724 to 0.733, see `ku_place.h`), while the keys keep the file's width; at
4:3 it has the file's width.

The symbols window is modal: while it is open, only its own buttons can be
focused or pointed at (`ku_button_add` drops the others' buttons). The
dictionary dialog is modal the same way (`kbdui_modal` names the one open).

### The dictionary dialog

The QWERTY board's Eng button (`W_USEU_prdc_lang`, `KBD_LANGUAGE`) opens
"Dictionary", the Wii Menu's `fs_prdicSelWidw_a`, with the Menu's sequence
(`tiPredictLang`; the US Menu recorded 2026-11-27):

1. The window fades in (`PRDC_FADE-IN`, 18 frames: it grows from 0.75 and
   its alpha goes 0 to 255); the toggle of the dictionary in use settles on
   (lime) and has the focus.
2. The user picks a toggle with A, or closes the dialog with B, which changes
   nothing. +, 2 and - do nothing while it is open.
3. The window fades out (`PRDC_FADE-OUT`, 13 frames), the keyboard predicts
   from the pick, and the Eng button reads the pick's label ("Fra").

The dialog shows the console's region's group: the US group (`N_PRDCkey_US`)
or the EU group (`N_PRDCkey_EU`); the other is hidden. A dictionary of the
group whose word list was not on the card still shows, greyed, and cannot be
focused or picked: a dictionary is more than prediction (its multi-tap
letters and the Eng label are the language's too), so picking one without
its words would change the label and nothing else. If the dictionary in use
has no word list, the Eng button reads "---".

`kbdui_dictionary` gives the dictionary in use as a `KBDUI_DICT_*` number;
the memo keeps the user's pick for the next keyboard (`kbdui_memo.dictionary`,
`KBDUI_DICT_DEFAULT`, -1, for the console's language's). The Menu keeps its
choice as one byte in iplsave.bin whose encoding is not known, so the numbers
are kbdui's own, in the file's order:

| Group | 0 | 1 | 2 | 3 | 4 | 5 | 6 | 7 | 8 |
|---|---|---|---|---|---|---|---|---|---|
| US | ENAM | FRCA | ESSA | | | | | | |
| EU | | | | ENUK | DE | FREU | ESEU | IT | NL |

Each update that changes something runs one refresh pass: overrides are
cleared, then each shown part, in a fixed order, sets its overrides and adds
its buttons; then the focus is found again by name. The order of the buttons
is the order of the parts (board, symbols, strip, toolbar): the first is the
fallback focus, and the pointer tries them last to first.

The drawing order is separate: background, text box (and its caret),
toolbar, board, strip, symbols window. The toolbar's back panes (612 x 342,
alpha 180) reach up behind the keys, so the toolbar is drawn before the
board, as on the Wii.

Inside a part, the pane the focus comes to (POINT_IN) is drawn on top
(lytgx's `lg_draw_last`, the Menu's five-pane `PaneFifo`): a key that grows
covers its neighbours, and the keys pointed before stay over the rest while
they shrink, until five newer ones have been pointed. Start and close empty
the list. The strip draws its words inside the text area across
(`N_prdcTextArea`, lytgx's `lg_clip`, set by the strip each refresh) and the
pointed word inside only the area's right edge, as the Menu's
`UITextArea::Draw` does: it grows over the window to its left, never under
the arrows. While the line scrolls every word stays inside the area.

### The candidate strip

The strip is the Menu's candidate box (`textinput::candidatebox`,
`tiCandidateBox.cpp` in the decomp); the words are kbd's prediction, where
the Wii's come from eZiText.

- **The line.** The words stand on one line in the text area
  (`N_prdcTextArea`, 390 units), each as wide as its text, a margin apart (20
  at 4:3, 10 at 16:9: `GetMargin_`). A word's width is measured by the
  font's own caret and times the Menu's `widthScale` (608 / the screen's
  width), so it keeps its width on the TV while the area's frame stretches at
  16:9 (`CalcPaneLocate_`, :983-1106; `ku_strip_lay`). The file's 20 word
  panes hold the whole list, pane i candidate i.
- **Pages.** The arrows page by measured widths (`GetNextPageIdx_`,
  `GetPrevPageIdx_`, :1194-1240): the word the area cuts on the right is the
  first of the next page, a word wider than the area is a page of its own,
  and the page before ends where this one starts.
- **The arrows** show only when there is more that way: left when a word is
  before the first, right when one is after the last whole one
  (`updateDisplay`). They change only at rest. A focused arrow that goes
  gives the focus to the word beside it.
- **The scroll.** A press slides the line to the page in 15 frames
  (`StartScrollToIdx`, :1264-1305) and the first word changes at its end.
  It eases as the text box's scroll does: `util::Animation::getValue` (4.3U
  0x8141F30C) calls `hermiteInterporation` with both slopes 0, a smoothstep
  (`ku_ease`). While it runs the strip's buttons
  take no press and prediction cannot be turned on or off (`isInScroll`).
- **Hold.** A held on an arrow scrolls on: after each scroll, every frame of
  the arrow's pointed time but each 20th presses again (`UIButton`'s hold,
  :1576-1585). The pointed time starts when the arrow is pointed and again
  when A goes down on it.
- **The area rule.** A word is a button only where it lies in the text area:
  the pointer takes it and the D-pad sees it only inside `N_prdcTextArea`
  (`UITextArea::onGUIEvent`, :1406-1466), so a word the area cuts is pointed
  only by its part inside (`ku_button.within`).
- **The space mark.** A candidate's leading space (U+0020 or U+3000) is
  written as the font's space mark, U+E057, and only that one
  (`Candidates::updateCandidate`, :187-195).

`kbdui_strip` reports the line: the candidates, the first and last on it,
the last whole one, the arrows shown and whether a scroll runs.

## Buttons and hit panes

A button is a pane the user can focus and press: a key, a tab, a candidate
word, a toolbar button. As in the Menu, hit areas are the layout's `B_`
panes, each paired with its visual by swapping the first letter (`B_key_00`
with `P_key_00`, `B_CPkey_00` with `W_CPkey_00`). A button is added by its
visual's name; the pointer tests its `B_` pane when the layout has one, the
D-pad and the status use the visual's centre, and the animations play on the
visual. A button marked pointer-only (`ku_button.pointer_only`: the text
box's scroll arrows) is never a D-pad target, nor the focus a refresh falls
back to.

## Animations: one state machine for every pane

Every pane is in one of the Menu's states (`ku_state`): NORMAL, FOCUS_IN,
FOCUS_OUT, ROLL_OVER, PUSHED, TOGGLE_ON and TOGGLE_OFF, and for Shift and
Caps also ON_FOCUS_IN, ON_FOCUS_OUT, ON_NORMAL and ON_PUSHED (and
ON_FOCUS_OUT_OFF, below), and for the text box's scroll arrows FADE_IN,
FADE_OUT and OFF. Its inputs (`ku_input`) are the Menu's pane events:
PRESS (A on it), POINT_IN and POINT_OUT (the focus comes and goes), FINISHED
(its state's animation has ended), CLOSE (OK or Cancel, the Menu's
`cancelStateFocusIn`), for Shift and Caps ON, OFF and RELEASE, and for the
arrows SHOW and HIDE. One
transition table, `ku_next` in `ku_anim.c`, gives the next state for each
*machine*, after the Menu's `NormalButtonAnmPane`, `ToggleButtonAnmPane`,
pctype's `ShiftCapsAnmPane` (4.3U 0x81415f58) and inputform's
`NormalButtonAnmPane` (0x81427B64):

- a button: pointed it goes Focus-IN, then Roll-over (the kind's one-frame
  `*_Roll_over`, holding the Focus-IN pose); left it goes Focus-OUT, then
  Normal; a press is Pushed from any state, and Pushed ends in Roll-over;
- a toggle (the phone pad's tabs, the dictionary plates): a press counts only
  when it is neither lit nor Pushed, and Pushed ends lit (TOGGLE_ON); nothing
  moves a lit toggle but its part, which turns it off (TOGGLE_OFF, then
  Normal, or Focus-IN when pointed);
- Shift and Caps (the QWERTY board's `P_key_SHIFT` and `P_key_CAPS`, kind
  `qwerty_toggle`): a press does nothing; the QWERTY part sends ON when kbd
  turns one on (its key, B going down: again when Shift is lit already),
  OFF when its own key turns it off, and RELEASE when anything else does (a
  letter used Shift up, B let go, kbdui's +, the other of the two: Shift
  and Caps turn each other off, as the Menu's keys). ON is Pushed when pointed
  (the white's blue 255 to 32 over 20 frames), ending in toggle-ON (lit,
  grown); not pointed, toggleON_Focus-OUT, ending in normal_toggle-ON (lit at
  rest: blue 32, scale 1). A lit one pointed and left plays
  toggleON_Focus-IN and toggleON_Focus-OUT. OFF is toggleON_Pushed when
  pointed (blue back to 255), else Focus-OUT. RELEASE plays toggle-OFF from
  the lit rest and Roll-over when pointed; while toggleON_Focus-OUT plays it
  only changes the state (ON_FOCUS_OUT_OFF, a `KU_KEEP` cell): that
  animation goes on and ends at rest, as the Menu's state 9 with its lit
  flag cleared. A new board (the symbols window closed, say) settles a lit
  one at ON_NORMAL. The same for the pointer and the D-pad's focus;
- the text box's arrows (`P_txtScrll_UP` and `_DOWN`, kind `box_arrow`, the
  files `fs_VK_textBox_a_*`: its animations 0 to 7, normal, Foucus_IN,
  Focus-OUT, Roll_over, Pushed, Fade_IN, Fade_OUT, Off): a button that SHOW
  (event 6, rows came to lie its way) takes from Off to Fade_IN, which ends
  at rest (Normal), and HIDE (event 7) from any other state to Fade_OUT,
  which ends Off. Pointed while it fades in it goes Focus-IN; fading out or
  Off it cannot be pointed. A press is Pushed from any state, as the Menu's
  table has it; the press path sends none to an arrow with no rows its way.
  The files animate `P_txtScrll_UP` only (its pane and its material): the
  kind's family plays those entries on `P_txtScrll_DOWN` too, its own
  material included. A new board settles each arrow at Normal or Off by its
  `up` and `down`. CLOSE is the button's (ours: the Menu's `sendRelease` ends
  the hover);
- CLOSE takes whatever is pointed or pressed to Focus-OUT (a pressed toggle
  to lit, a lit Shift or Caps to toggleON_Focus-OUT), so the keyboard closes
  with no key left grown.

`ku_pane_input(pane, kind, input)` moves a pane through the table;
`ku_pane_set` puts it in a state whatever it was (the Menu's
`changeAnimation`), optionally settled at its file's last frame (a rest pose,
a toggle lit as a board appears). A *kind* (a letter key, a phone key, a tab,
a toolbar button, ...) is one row of `ku_kinds`: its machine, the file each
state plays, and the pane whose entries stand for the whole family (the files
animate `P_key_00` for every letter key). A state's file plays once on the
caller's clock (60 frames a second, frame 0 at once) and its end is the
pane's FINISHED; it shows frames 0 to frames-1, and a finished or settled
one keeps frame frames-1 (the Menu's `AnmPane::calc`, 4.3U 0x814371bc: a
one-frame file such as normal_toggle-ON is its frame 0, the lit rest, where
its frame 1 is the unlit pointed look). The part animations (a dialog's
fade, the strip's) keep frame `frames`; the appear and the disappear are
no file (States). A state with no file
for the kind counts as finished at once (a candidate word has no Pushed). A
focused pane whose kind has no Focus-IN animation gets a flat focus tint
instead. Roll-over starts in the update that ends Focus-IN, so a focused
pane's animations end one update after its Focus-IN's last frame.

## Status for tests

`kbdui_focus` (the focused button's name, centre and character) and
`kbdui_modal` (the window or dialog open) are in `kbdui.h`, for an app's
status report. What tests read is in `kbdui_debug.h`: `kbdui_kbd` (the
keyboard's state: board, shift, mode, page, text, candidates), `kbdui_anims`
(running and finished animations), `kbdui_strip` (the candidate strip's line)
and `kbdui_textbox` (the text box's window on its rows:
[The text box](#the-text-box)). HBC's HBCS status is built from both.

`kbdui_scene` (`kbdui_debug.h`) lists what a frame draws, in drawing order:
each visible pane with its rectangle, clip, alpha, colours and text, and the
extra steps (the background fill, the caret). A PC test can then check the
look against reference values without a Wii.

## Files

| File | What | Runs on a PC |
|---|---|---|
| `kbdui.h` | the app's API | |
| `kbdui_debug.h` | the queries tests and status reports read (`kbdui_kbd`, `kbdui_anims`, `kbdui_strip`, `kbdui_textbox`, `kbdui_scene`) | |
| `ku_int.h` | the parts, buttons, animation kinds and the keyboard's state, shared by the files below | |
| `ku_core.c` | start, update, the state machine, the refresh pass, presses, the draw list, the queries and the scene | yes |
| `ku_config.c` | the options' rules (`kbdui_options_effective`), the config the parts read, the presets | yes |
| `ku_memo.c` | the memo: its defaults, checks and bytes, what a close takes | yes |
| `ku_anim.c` | the animation player and the per-pane state machine with its kinds | yes |
| `ku_focus.c` | buttons, B_ pairing, focus, the D-pad and the pointer | yes |
| `ku_controls.c` | what the buttons do: kbdui's, the Menu's and a dialog's tables, repeat and held | yes |
| `ku_feedback.c` | the feedback: its queue and names, what a command asked for, the events from what it changed | yes |
| `ku_user.c` | the user's files (`kbdui_user`): the learned words and the memo, written back when they changed | yes (stdio) |
| `ku_place.c`, `ku_place.h` | where the panes the files lay out for another region or off the picture go (the phone pad's tabs, the toolbar's Cancel plate) and the strip's text area; the widescreen rule itself is lytgx's | yes |
| `ku_bg.c`, `ku_textbox.c`, `ku_letter.c`, `ku_bigbox.c`, `ku_qwerty.c`, `ku_phone.c`, `ku_symbols.c`, `ku_strip.c`, `ku_toolbar.c`, `ku_dict.c` | the parts | yes |
| `ku_wrap.c` | the text box's rows: the Menu's word wrap and break at the box's edge, the caret's x on its row, the character under an x, and where the row limit cuts (The text box, Limits) | yes |
| `ku_gx.c` | carries out the draw list with GX; the font's text metrics | no (libogc) |
| `ku_files.c` | loads sofkeybd.ash, the font and the dictionaries from the SD card | no (libogc) |
| `kbdui_app.h`, `ku_app.c` | the keyboard in an app in a few calls: the files from one folder, the pads and the pointer, the clock, the Wii Menu's rumble (HBC's `kbdhost.c` uses its files, buttons, pointer and clock) | on stand-in headers (`tests/host/test_kbdui_app.py`) |
| `examples/minimal` | the smallest app: one line of text, shown on a text console | |
| `Makefile` | `libkbdui.a` (with liblytgx, libkbd and libwiifmt); HBC builds the files into its own link instead | |

Tests: `tests/host/test_kbdui.py` (with `tests/host/kbdui_host/main.c`):
the presets against the Menu's configs, the options' rules, the state machine, which animation each event plays, the focus
moves, the parts' placement, a scene of each board, the feedback, the
user's files and the text box's rows (word wrap, in the Wii's font too with
`WIIFMT_FONT`), its window, scroll, Up and Down and row limit, the letter
boxes' paper, window and appear (and their rows in `wbf2.brfna`, found next
to `WIIFMT_FONT` or named by `WIIFMT_FONT2`); the real
layouts when
`LYTGX_MENU_U8` names the unpacked `sofkeybd.ash`. The look itself is
checked on a Wii with `tests/wii/wii_kbdtest.py`.

## To do

- [x] Number entry (`KBDUI_NUMERIC`, `KBDUI_PIN`): the number box part on
      `fs_VK_textBox_b` (`N_separateBarAll`, `P_sprtBar_00..02`), the phone
      part's keys `W_CPkey_00-08`, `10` and `DELETE` on the `KBD_DIGITS`
      board, the toolbar without the board switch, "Quit" and "OK".
- [x] Secret text for `KBDUI_PIN`: an asterisk a digit (`KU_SECRET_CHAR`).
- [x] The Menu's widescreen rule as one rule: lytgx's `lg_set_aspect`
      (NW4R's location adjust) from `art.aspect`. On the 16:9 recording the
      number box (0.73) and the toolbar's Back/Quit and OK plates (about
      0.7 of the file's width) are drawn narrower about their centres, the
      keys are not; both now follow from the files' flags.
- [ ] A 4:3 picture of the Menu's keyboard is not recorded: the 4:3 widths
      (the file's) are the rule's, not measured.
- [x] Dictionary dialog (`fs_prdicSelWidw_a`): a modal part opened by the
      Eng button (`KBD_LANGUAGE`), one `P_PRDC_*` toggle per dictionary,
      `PRDC_FADE-IN`/`FADE-OUT`.
- [x] D-pad focus by the buttons' rectangles (`ku_focus_step`, after vbagx's
      GuiNavigate): a button in line first, rows wrapping inside a part, the
      same moves at 4:3 and 16:9; every board reachable, modal parts kept.
- [x] The Menu's per-pane state machine with Roll-over: one transition table
      (`ku_next`) for buttons and toggles, every kind's `*_Roll_over`, the
      phone tabs and dictionary plates as toggles, CLOSE as
      `cancelStateFocusIn`.
- [x] Grey specks above the candidate words: wiifmt's `wf_font_cell` gave
      the glyph's block, not its cell one texel in (NW4R's gap), so
      GX_LINEAR drew the bottom row of the cell above (a 'p' descender over
      't').
- [x] Draw on top: the pointed pane drawn last (lytgx's `lg_draw_last`, the
      Menu's `PaneFifo` of five), and the strip's words clipped to the text
      area (`lg_clip`, the pointed one only on the right), in place of
      lytgx's old "raised" pass for panes an animation lifted.
- [x] The strip as the Menu's candidate box: one line of words as wide as
      their text, pages by measured widths, arrows only when there is more,
      the 15-frame scroll, A held on an arrow, words pointed only inside the
      text area, U+E057 for a leading space only, and `kbdui_strip` for
      tests.
- [x] The strip's scroll eases by the Menu's smoothstep (kbdui 0.20.0):
      `util::Animation::getValue` (4.3U 0x8141F30C) calls
      `hermiteInterporation` with both slopes 0, the text box scroll's curve;
      0.19.0 and before slid it linearly, by a wrong inference.
- [ ] Scroll the strip to the chosen word when the T9 `-` moves the choice
      off the line. The Menu's `ScrollToSelectedText` is called only by
      `onPressUp`/`onPressDown` on the Japanese (ATOK) path (4.3U 0x81422afc,
      0x81422b84), so what the Menu does for the US boards is not known yet.
- [ ] The pointed word as a provisional choice: the Menu's `changeSelect`
      (tiCandidateBox.cpp:513) sets the input form's cursor-select flag and
      sends it the word (command 0x16); what the text box then shows is not
      recorded yet.
- [ ] A host test of a leading U+3000: Windows' argv cannot carry it to
      `kbdui_host`.
- [x] The caller's settings (kbdui 0.5.0): the hint, suspend and resume, the
      memo with its 8-byte format, a field's boards and rules, the presets.
- [ ] A field without prediction hides the strip and the Eng buttons (the
      QWERTY board's and the phone pad's) by kbdui's own choice: no
      recording of the Menu shows a Mii's name or another field without
      prediction, so the Menu's look there is not known.
- [ ] The memo's prediction defaults to on and counts only where the
      dictionary has a word list; the Menu's default byte (0xFA) is not
      decoded, so whether the Menu starts with prediction on is not known.
- [ ] The memo's dictionary numbers are kbdui's own; the Menu's
      `MemoSetting` byte encoding would let an app share the Menu's choice.
- [x] The Wii Menu's controls (kbdui 0.6.0, `kbdui_setting.controls`): the
      D-pad moves the caret, - is backspace, both repeating; B held is Shift
      on QWERTY, B on a phone key goes backward; Right at a letter's end
      types a space.
- [x] Up and Down move the caret by the rows the box shows (kbdui 0.18.0;
      the Menu's `moveCursorUp/Down` and `calcCursorPos`, The text box); by
      the text's lines only where the box cannot measure its rows.
- [x] The text box scrolls as the Menu's (kbdui 0.18.0; research note
      `textbox_window_2026-12-07.md` and its addendum): a two-row window
      that follows the caret by whole rows, 15 frames of a smoothstep, SCROLL
      feedback, the rows clipped to the pane, `kbdui_textbox` for tests.
      Host tests only; not tried on a Wii yet.
- [x] The text box's scroll arrows (kbdui 0.19.0; `P_txtScrll_UP`/`_DOWN`,
      the addendum of `textbox_window_2026-12-07.md`): shown by the window's
      `up` and `down` with their Fade_IN/Fade_OUT/Off machine
      (`inputform::NormalButtonAnmPane`, 4.3U 0x81427B64), pointer-only
      buttons that scroll a row (`doScroll`, the caret unmoved), their held
      repeat (below). Host tests, the Wii's files included; not tried on a
      Wii or against a Dolphin frame yet.
- [ ] No Dolphin frame of a three-row field yet: the window, the scroll and
      the partly shown row are checked against the decompiled Menu and host
      tests only.
- [ ] At scroll 0 with three rows or more, the third row's top 2 units
      (74 to 76 of the 76-unit pane) lie inside the clip, so a caret there
      shows a 2-unit sliver. The Menu's scissor at the pane would show the
      same; not confirmed on a frame.
- [x] A held on a key repeats as the Menu's (kbdui 0.9.0): Backspace and
      Space only (QWERTY), Backspace (phone pad, number pad), 36 frames
      after A went down on the key, then every 9, each repeat a fresh press
      with its Pushed from frame 0; only the key A went down on, and the
      wait starting over when the pointer comes back to it
      (the research note `held_a_repeat_2026-12-06.md`: the Menu's phone
      letter keys do not repeat, as the old note here had it). Host tests
      only.
- [x] kbdui's own addition on top of the Menu's rule (kbdui 0.10.0): the
      `repeat_typing` option, off in every preset, repeats every key that
      types (not the phone pad's letter keys, nor Shift, Caps, the board
      switches or the toolbar), with the pointer or the D-pad's focus alike.
      HBC's keyboard playground has it on in its "Every key repeats" field.
      Host tests only; not tried on a Wii yet.
- [x] The text box's scroll arrows repeat by the Menu's third rule (kbdui
      0.19.0; `inputform::EventHandler::onTiEvent`, 4.3U 0x814274B0): A held
      on the pointed arrow, its pointed time over 59 frames and a multiple
      of 20, while the box can scroll (Controls). Host tests only; not
      checked in Dolphin.
- [x] The phone pad's multi-tap letter as the Menu's (kbdui 0.22.0;
      Controls): it ends 90 frames (1.5 s, `KBD_TAP_MS`) after the last
      press on the key, or at once when the pointer leaves the key (ON_LEFT,
      4.3U 0x8141B830 and 0x81417AD4, `kbd_tap_end`); the D-pad's focus
      counts as the pointer (ours). Host tests only; not compared with a
      Dolphin frame of the pointer leaving.
- [x] The pointer leaving a key and coming back as the Menu's (kbdui
      0.22.0; Controls): Focus-OUT over no button or off the picture, A
      presses nothing there, Focus-IN with FOCUS back on it; the focus kept
      for the D-pad, whose first step shows it (ours). Host tests only.
- [x] A held key's repeat with the pointer lost (remote turned away): the
      Menu's keyboard is given KPAD's projection of the last point (no
      validity test in `Revolution::getDpdProjectionPos`), so it likely
      keeps the key pointed and repeating; kbdui keeps the key pointed but
      stops the repeat (ours, Controls).
- [x] Phase 1 of the clean-up (kbdui 0.23.0, lytgx 0.7.0, kbd 0.2.0; kbd.h
      said 0.1.0 since the first release, never bumped, so 0.2.0 is the
      honest next number): `lg_repeat` places its subtree again after the
      copies (L-B1); `lg_find` with a NULL name and `lg_text` with a NULL
      text are refused (L-B5); QWERTY starts without Shift from any board
      (L-B2, quick fix); a hidden control is one test, `ku_hidden` (C-B1);
      EV_CHANGED is reported while a part appears or disappears (C-B2);
      repeat counts are 32-bit and do not wrap (C-B3); the press action is
      an explicit case (C-B4); the letters' draw window is 32 rows (P-B1);
      the letters draw and measure with `kbdui_art.font2` alone, no second
      `caret_ctx2` (P-B2); the big box fits backward by the art's advance
      (P-B3); the 70-byte tail of the text box is gone (Q35). Host tests
      only.
- [x] Phase 2 of the clean-up (lytgx 0.8.0): measured first, on lrwii
      (kbdtest's status `cost.lg`): `kbdui_draw` was 10.1 ms a frame, 9.5 of
      it window frames looking their textures up in the archive every frame.
      `lg_tex` looks each up once (L-P3): 0.82 ms a frame on the QWERTY walk,
      0.2 to 0.5 ms on the other fields; `kbdui_update` 0.08 to 0.13 ms.
- [x] Phase 3 of the clean-up, part a (kbdui 0.24.0, lytgx 0.9.0):
      `lg_anim_bind` looks each animation file up in the archive once per
      layout (issue 35: every focus move's two binds walked the archive);
      the pointer's state is one enum (`KU_PT_ON`, `AWAY`, `OUT`) with one
      helper that clears the pointed pane (C-S1); one repeat rule,
      `repeat_due` on a `ku_repeat` clock, for the D-pad's, the keys' and
      the text box arrows' repeats (C-S2); one `ku_tween` for the text box's
      and the strip's scrolls (P-S4); the transition table lists only real
      transitions, read through `ku_next()`, with a host test that every
      cell is as before (C-S4), and the dead KU_KEEP fallback gone (C-S5).
      Behaviour unchanged; host tests only.
- [x] Phase 3 of the clean-up, part b (kbdui 0.25.0, kbd 0.3.0): the parts'
      sync, draw and busy hooks take the part, so the text box and both
      letters share one of each and eleven one-line wrappers are gone, a part
      whose animation scales it sets `.relayout` (P-S3); one writer of the
      text box's rows, `box_layout`, which lays a text out again only when
      the text or the part changed: a key wraps once, not twice, a focus move
      or scroll never, and under a row limit with `refuse_past_limit` a
      D-pad step no longer wraps 3.4 times (P-S1, P-S2, P-P5); a command's
      change and the box's calc share one refresh, 1.9 to 1.0 a key (C-P1,
      P-P1, part); `ku_own_buttons` for the boards' own buttons, key labels
      from `kbd_key_label`, one `KU_COUNT`, small items (P-S5, P-S6, P-S8).
      One fix: `kbd_key_label` takes the board, so the phone pad keeps its
      labels under the symbols window (it showed the window's symbols).
      Host tests only (`test_cost_per_frame` prints and checks the counts).
- [x] Phase 3 of the clean-up, part c (kbdui 0.26.0, kbd 0.4.0, lytgx
      0.10.0): one text layout in lytgx, `lg_text_layout`, so a text has no
      32-line or 512-character cap any more (L-S1, L-B3); `relayout_from`
      lays out only the subtree that moved (L-S7); kbd's QWERTY Shift apart
      from the phone pad's case (L-B2); `kbd_init` takes a `kbd_field`, and
      the initial text goes in through the field's own limits (L-S4); the row
      limit under `refuse_past_limit` is kbd's `over` hook, refused per
      change, in place of a copy of the whole keyboard each command (L-S5,
      C-S3), and a T9 key the limit refuses is no longer kept. Host tests
      only.
- [x] The phase 3 audit (kbdui 0.26.1, lytgx 0.10.1): the button rectangles,
      the pointer's hit test and the strip's new list lay a layout out again
      only when an animation changed it (lytgx's `dirty`; its setters lay
      out their subtree at once), so a D-pad step on the Wii's files lays
      out 1.3 times, not 63.6; host tests pin what a key refused under
      `refuse_past_limit` still does (it uses up Shift, settles a letter or
      word being formed). Host tests only.
- [x] Phase 4 of the clean-up, API and docs (kbdui 0.27.0, kbd 0.5.0, lytgx
      0.11.0): the tests' queries in `kbdui_debug.h`; one name length,
      `KBDUI_NAME`; `KBDUI_EV_*` apart from kbd's `KBD_EV_*` (bits 4-7);
      `kbd_type` and `kbd_do` without the unused clock; `kbd_cut` counts
      `limit_hits`; one UTF-8 rule (kbd strict, any Unicode character, 4-byte
      ones typed too; lytgx draws bad bytes as U+FFFD, its codec private); a
      letter typed through `kbd_type` that is refused uses up Shift as a key
      does (issue 37). Host tests only.
- [x] kbdui 0.28.0: `kbdui_app.h` (`ku_app.c`), the keyboard in an app in a
      few calls (open, setting, start, frame, close), and `examples/minimal`
      on it; HBC's `kbdhost.c` takes its files, buttons, pointer and clock.
      libwiifmt.a gets `wf_anim.c`, which lytgx's animations need. Host tests
      (`test_kbdui_app.py`); the example showed the keyboard on lrwii.
- [ ] Record the Menu with the remote turned away while A is held on
      Backspace (Dolphin's emulated IR, or the bench capture card): whether
      KPAD keeps the last point there, and so whether the repeat runs on.
- [ ] B on a phone key in T9 is not traced in the Menu: kbdui takes the
      key as A does (T9 has no cycle to step back through).
- [ ] Right while a phone key's letter or a T9 word is being formed goes to
      the Menu's `onHKBCtrlCode(32)`, not traced; kbdui settles the letter
      or word.
- [x] The appear and the disappear (kbdui 0.15.0; research note
      `fade_in_out_2026-12-06.md`): the Menu's memo Appear and Disappear
      states, 30 frames of a smoothstep slide (200 units) and fade in code,
      with lytgx's `lg_shift`; no input or focus during either, pane
      animations frozen while it disappears, the symbols window and the
      dictionary dialog not drawn. The unused appear and disappear lists of
      the config are gone.
- [ ] The strip's scroll arrows fading in and out: the files'
      `Fade_IN`/`Fade_OUT` (`fs_VK_predictInput_a`'s arrows, OnBtn, OffBtn
      and words) are played by the Menu's `CandidateScrollAnmPane` (pane
      events 6 and 7) as there is more to scroll, not at the open or close.
      kbdui shows and hides the strip's arrows at once. (The text box's
      arrows fade, kbdui 0.19.0: The text box.)
- [x] Two bases, options and presets (kbdui 0.8.0): the Menu's 14 configs
      as presets over `kbdui_options`, with kbdui's Mii name and PIN; the
      number pad's dot key, the big box's separator bars, Enter hidden
      without line feed, the board the user left only where asked
      (`KBDUI_FIRST_SAVED`: the Menu's DEFAULT and PREDICT open QWERTY);
      the big box at the file's size, as the Menu's frames show; the normal
      box's text blue as the Menu draws it. Replaces 0.7's `kbdui_type`,
      `kbdui_config` and the `boards` and `rules` of a setting.
- [x] The letter boxes (kbdui 0.21.0; research note
      `letter_boxes_2026-12-07.md`): `my_Memo_a` and `my_LetterL` as the
      Menu draws them while typing, in the letter font (HBC saves
      `wbf2.brfna` with the art since then). [The letter
      boxes](#the-letter-boxes).
- [ ] The photo letter's photo: `N_Pic` stays hidden; an option giving a
      picture (`mbPhotoDraw`) would show it. Also the header's text and the
      sender's Mii (`T_Header`, `Nigaoe`, `T_Nigaoe`), which the Message
      Board fills in.
- [ ] The letter boxes against the Menu's own frames: no Dolphin frames of a
      memo or a photo letter being typed were taken (the band's place, the
      arrows' place on the memo, the colours, whether rows outside the band
      show). Also who plays `_TouchLetter` (the hint's fade-out, not played
      by kbdui: the hint just goes).
- [x] Word wrap (kbdui 0.17.0; research note `word_wrap_2026-12-07.md`): the
      text box's rows as the Menu lays them out (`ku_wrap.c`), at words with
      `wrap` and at the character without it (`isOverLine` runs either way),
      measured with the art's `advance` (lytgx 0.4.0's `lg_text_advance`); the
      box shows the last two rows (The text box).
- [ ] The Menu draws U+E056, its return mark, in grey (200,200,200) at each
      line feed (`textdrawer::Base::draw`, 4.3U 0x81435408); kbdui draws
      nothing there. Whether the mark's own width can push a full row's line
      feed to the next row (its `isOverLine` measures the character) is not
      checked.
- [ ] Not modelled in the rows: the Menu's incremental draw (word counter
      against `getDrawCacheStartPos`); a secret field is laid out as its mask
      where the Menu scans the real text (its secret fields have one row).
- [x] The pen one unit in, as the Menu's (kbdui 0.18.0): lytgx 0.5.0's
      `lg_text_offset` moves the text box's text, in place of a row at the
      pane's left edge.
- [ ] The Menu's "only QWERTY" (pctype+0x3C) matters only for the Japanese,
      Chinese and Korean boards, which kbdui does not have: it is not an
      option.
- [x] Shift and Caps lit by the file's toggle animations instead of a tint
      (kbdui 0.14.0; research note `shift_caps_toggle_2026-12-06.md`): their
      own kind and machine after pctype's `ShiftCapsAnmPane`, ON, OFF and
      RELEASE from the QWERTY part (Animations); `KU_LIT_TINT` is gone. A
      pane state's animation now ends at frame frames-1 as the Menu's.
- [x] Shift and Caps turn each other off as the Menu's keys do (kbdui
      0.16.0; `onKey`, 4.3U 0x8141342c: each key sends the other a quiet
      off first): sdk/kbd's `KBD_SHIFT` and `KBD_CAPS`, and the other key
      plays RELEASE. Only B held plus Caps gives both.
- [ ] Whether the Menu keeps Caps across keyboard opens
      (`changeCapsLock` in LayoutGather) is not checked; kbdui starts with
      Caps off.
- [ ] Only pane-state animations end at frames-1; the part animations
      (the dictionary dialog's fade, the symbols window)
      still keep frame `frames`, which differs a little from the Menu's
      last frame where a file's last two keys differ.
- [x] Sounds and rumble through one observer (kbdui 0.7.0): the Menu's `onSE`
      events as `kbdui_feedback_next`'s queue, the strip's scroll and the
      symbols window's arrows too; HBC's keyboard test rumbles for the focus.
- [x] The feedback checked against the 4.3U Menu (kbdui 0.11.0; research
      note `feedback_diffs_2026-12-06.md`): a key past the field's limit is
      TYPE then REFUSED(INPUT), the Menu's SE 10 then SE 8 (the key that
      reaches the limit SE 10 only; the SE 8 at 0x81426d68 is a Korean-only
      branch, the US/EU one is at 0x81426df8); the symbols window's Close is
      WINDOW_CLOSE with the Menu's SE 9 (`signwindow::LayoutByNW4R::onKey`,
      0x81431414), its symbol keys TYPE (SE 10); every phone tab press is
      MODE (SE 13), the lit tab's too, and kbdui's + the same (the Menu's SE
      20/21 belong to `B_smlCptChngeBT`, a key the US/EU pad does not show);
      a D-pad focus no longer rumbles (kbdui's choice, Feedback; reversed in
      0.13.0). Under the Menu's controls - deletes with the symbols window
      open (#31).
- [x] The Menu's text at the limit (kbdui 0.12.0, Monty's decision: an
      option, the Menu's rule by default): a key typed into a full field
      goes in and the text's end is cut back to the limit
      (`inputform::LayoutByNW4R::onCommand`, 4.3U 0x81426d9c-0x81426f0c), so
      mid-text the last character falls off ("dolphinabc", limit 10, caret
      left 5, `z`: "dolphzinab"); `refuse_past_limit` keeps kbdui's old rule
      (the key refused whole). One place: sdk/kbd's `kbd_text_replace`. Host
      tests only; not tried on a Wii yet.
- [x] The D-pad's focus rumbles too (kbdui 0.13.0, Monty's decision: the
      controller that moved the focus rumbles): `kbdui_feedback_rumbles` is
      true for every FOCUS, and the app picks the controller (Feedback). A
      dialog's table lost its unused A-held key repeat.
- [x] The row limit's cut (kbdui 0.18.0; 4.3U 0x81426f10-0x81426fd4:
      `isOverRowLimit` 0x8142706C, then `setLength`): rows counted as the box
      lays them out, checked after every command that changed the text, the
      text cut where the next row would start under the Menu's rule, the
      command undone whole with `refuse_past_limit` (Limits).
- [ ] The caller's initial text is not cut to the row limit (only to the
      character limit): a prefilled text over `rows` opens whole, and the
      first change to the text cuts it (the Menu's check after a command
      would do the same). With `refuse_past_limit` (kbdui 0.20.0) only a
      change that adds a row is refused: one that leaves it no more rows goes
      in uncut, so Backspace deletes it back under the limit (0.18.0 and
      0.19.0 refused every change that left it over, a deletion too).
- [ ] The Menu buzzes (SE 8) for a cut after command 0, 5, 6, 7, 21 or 38
      only (0x81426ec8); a multi-tap letter (command 3) typed mid-text is
      cut silently there by inference (not run). kbdui gives REFUSED for
      every cut.
- [ ] WINDOW_CLOSE of the dictionary dialog has no Menu sound found
      (`tiPredictLang.cpp` plays only SE 19 on open, SE 4 on point, SE 3 on a
      pick).
- [ ] A non-digit refused in a number field gives TYPE then REFUSED by the
      same rule as the limit; the Menu's number pad has no key that types
      one, so its sounds there are not known.
