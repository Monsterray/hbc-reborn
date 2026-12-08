// The keyboard test, opened from the PC (HBCB k; the bench tests). sdk/kbd's core (kbd.h) to
// try what the keyboard does: the US boards, shift and caps lock, the phone
// pad by multi-tap or T9, and the candidate bar, with the Wii's own
// dictionaries when HOME > HBC > Save Wii Menu art put them on the card.
//
// It is the Wii Menu's own software keyboard (the "wii" look: sdk/kbdui on
// the layouts in sd:/wiimenu/keyboard/sofkeybd.ash, in the system font
// sd:/wiimenu/font/wbf1.brfna) when both files are on the card, else HBC's
// own buttons (the "widgets" look, kbdtest_widgets.c). The status says which.
//
// The pointer and A press a key; the D-pad moves between keys. B is
// backspace, + shift (abc, Abc, ABC on the phone pad), - the next candidate
// (T9), 2 prediction on or off, 1 goes back. Each Wii keeps its own files,
// named by its console ID: the words typed are learned in
// sd:/wiimenu/keyboard/learned-<id>.txt (the first time, from the shared
// learned.txt older HBCs wrote), and the Wii look's memo (kbdui_memo: the
// dictionary, prediction, the symbols page, the board, the phone pad's tab)
// in memo-<id>.bin, as an app keeps them for its next keyboard (kbdui_user:
// each is written at the close, and only when it changed).
//
// The Wii look opens a letter field first; the PC's HBCB k while it is open
// goes on to the next of `fields`, each one of kbdui's presets with its hint:
// a Wii number, the PIN (masked), a Mii's name, then the letters again. HBCB
// s suspends the keyboard (hidden, as under an app's dialog) and resumes it.
// HBCB c opens the same field again, with its text, under the other controls
// (kbdui_setting.controls): kbdui's, above, or the Wii Menu's (the D-pad moves
// the caret, - is backspace, B held is Shift, B steps back on a phone key).
// Its Eng button opens the dictionary dialog.
//
// What the Wii look reports for sounds and rumble (kbdui_feedback_next) is
// counted in the status ("feedback", by kind): the focus coming to a button
// gives HBC's rumble pulse, as the Wii Menu's pointer does, when the
// console's rumble setting allows it ("rumble"; "rumble_asks" counts these),
// on the controller that moved it, when it has a motor to start ("rumbles"
// counts only those): the pointing remote, or the one whose D-pad did it. A press
// from the PC moves no controller, so it asks for a pulse and starts none.
// HBC plays no sounds.
//
// The keyboard's hosting (the files, the drawing, the input, the feedback) is
// kbdhost.c's, shared with the keyboard playground (kbdplay.c).

#include <stdio.h>
#include <string.h>
#include <stdlib.h>

#include <ogcsys.h>
#include <ogc/lwp_watchdog.h>

#include "../config.h"
#include "controls.h"
#include "gfx.h"
#include "view.h"
#include "loader.h"
#include "kbdhost.h"
#include "../../../sdk/kbdui/kbdui_debug.h"
#include "kbdtest.h"
#include "kbdtest_widgets.h"

// The status (kbdtest_status_json) is asked for on the network thread. The
// main thread writes it once a frame, after the input; the network thread
// only copies it (kbdhost_status_put and _get).
#define STATUS_MAX 4096

// The fields the test opens in turn, each a preset (the options of a Wii
// Menu config or caller) with its hint, and the field's limits where the
// preset has none (the Address Book's Wii Number: 16 digits, 2 rows).
// HBCB k while the test is open closes the keyboard and opens the next; the
// status's "preset" names the one open. The text field opens on the board
// the user left (KBDUI_FIRST_SAVED), so the test shows the memo taking the
// board too.
typedef struct {
	kbdui_preset preset;
	const char *hint;
	bool saved_board;
	unsigned limit, rows;   // 0: the preset's
} kbdtest_field;

static const kbdtest_field fields[] = {
	{ KBDUI_PRESET_PREDICT, "Type here", true, 0, 0 },
	{ KBDUI_PRESET_WII_NUMBER, "Wii Number", false, 16, 2 },
	{ KBDUI_PRESET_PIN, "Enter the PIN", false, 0, 0 },
	{ KBDUI_PRESET_MII_NAME, "Mii name", false, 0, 0 },
};
#define FIELDS ((int) (sizeof(fields) / sizeof(fields[0])))

// What the test reads and runs, kept for as long as it is open.
static struct {
	kbdhost h;              // the files, the dictionaries and the "wii" look (h.app.ui; NULL for the widgets)
	int field;              // the "wii" look's field: an index in fields
	kbdui_controls controls;   // the "wii" look's controls (HBCB c switches them)
	char again[512];        // the text a field opens again with (HBCB c), "" for a new field
	kbd k;                  // the widgets' keyboard
	char text[512];
} *kt;

static char status[STATUS_MAX] = ",\"keyboard\":{\"open\":false}";
static volatile bool ask, ask_suspend, ask_controls;

void kbdtest_ask(void) {
	ask = true;
}

bool kbdtest_asked(void) {
	bool r = ask;

	ask = false;
	return r;
}

void kbdtest_ask_suspend(void) {
	ask_suspend = true;
}

static bool suspend_asked(void) {
	bool r = ask_suspend;

	ask_suspend = false;
	return r;
}

void kbdtest_ask_controls(void) {
	ask_controls = true;
}

static bool controls_asked(void) {
	bool r = ask_controls;

	ask_controls = false;
	return r;
}

// The PC's asks (HBCB k, s, c) are for the keyboard open when they come: one
// sent while none was open (before a field's start, to the widgets' look,
// after the test) is dropped, so it never acts on a later keyboard's first
// frame or opens the test again.
static void asks_clear(void) {
	ask = ask_suspend = ask_controls = false;
}

// ---- Status for the PC ----

// The Wii look's own members: the field's preset, controls and hint,
// suspended, the memo (the one the keyboard opened with, until it closes) and
// its file.
static int status_wii_json(char *buf, int size) {
	kbdui_preset p = fields[kt->field].preset;
	kbdui_memo m;
	int n, i;

	kbdui_memo_get(kt->h.app.ui, &m);
	n = snprintf(buf, size, ",\"preset\":\"%s\",\"controls\":\"%s\",\"suspended\":%d,\"hint\":\"", kbdui_preset_name(p),
				 kt->controls == KBDUI_CONTROLS_MENU ? "menu" : "kbdui", kbdui_suspended(kt->h.app.ui));
	if (n < size)
		n += kbdhost_json_str(buf + n, size - n, kbdui_hint(kt->h.app.ui));
	if (n < size)
		n += snprintf(buf + n, size - n,
					  "\",\"memo\":{\"dictionary\":%d,\"predict\":%d,\"page\":%d,\"board\":%d,\"mode\":%d},"
					  "\"memo_file\":\"%s\",\"feedback\":{",
					  m.dictionary, m.predict, m.page, m.board, m.mode, kt->h.app.user.memo_path);
	// The feedback counted by kind since the test opened, the pulses it started, and the console's setting.
	for (i = 0; i < KBDUI_FB_KINDS && n < size; ++i)
		n += snprintf(buf + n, size - n, "%s\"%s\":%u", i ? "," : "", kbdui_feedback_name((kbdui_fb_kind) i),
					  kt->h.fb_count[i]);
	if (n < size)
		n += snprintf(buf + n, size - n, "},\"rumble_asks\":%u,\"rumbles\":%u,\"rumble\":%s", kt->h.rumble_asks,
					  kt->h.rumbles, view_rumble_enabled() ? "true" : "false");
	// The field's CPU time per frame so far (ms): kbdui_update's and kbdui_draw's averages.
	if (n < size)
		n += snprintf(buf + n, size - n, ",\"cost\":{\"updates\":%lu,\"update_ms\":%.3f,\"draws\":%lu,\"draw_ms\":%.3f",
					  (unsigned long) kt->h.updates,
					  kt->h.updates ? ticks_to_microsecs(kt->h.update_ticks / kt->h.updates) / 1000.0 : 0.0,
					  (unsigned long) kt->h.draws,
					  kt->h.draws ? ticks_to_microsecs(kt->h.draw_ticks / kt->h.draws) / 1000.0 : 0.0);
	// And lytgx's counts per draw (lg_count, zeroed with the field's cost; find and relayout count the updates' too).
	if (n < size && kt->h.draws) {
		double d = (double) kt->h.draws;

		n += snprintf(buf + n, size - n,
					  ",\"lg\":{\"find\":%.1f,\"relayout\":%.2f,\"layouts\":%.2f,\"visits\":%.1f,\"panes\":%.1f,"
					  "\"quads\":%.1f,\"glyphs\":%.1f,\"materials\":%.1f,\"tex_finds\":%.2f,\"tex_loads\":%.1f,"
					  "\"sheet_loads\":%.3f,\"pic_ms\":%.3f,\"wnd_ms\":%.3f,\"text_ms\":%.3f}",
					  lg_count.find / d, lg_count.relayout / d, lg_count.layouts / d, lg_count.visits / d,
					  lg_count.panes / d, lg_count.quads / d, lg_count.glyphs / d, lg_count.materials / d,
					  lg_count.tex_finds / d, lg_count.tex_loads / d, lg_count.sheet_loads / d,
					  ticks_to_microsecs(lg_count.ticks_pic / kt->h.draws) / 1000.0,
					  ticks_to_microsecs(lg_count.ticks_wnd / kt->h.draws) / 1000.0,
					  ticks_to_microsecs(lg_count.ticks_text / kt->h.draws) / 1000.0);
	}
	if (n < size)
		n += snprintf(buf + n, size - n, "}");
	return n < size ? n : size - 1;
}

// The keyboard's state as HBCS's "keyboard" member.
static int status_json(char *buf, int size) {
	kbdui *ui = kt->h.app.ui;
	const kbd *k = ui ? kbdui_kbd(ui) : &kt->k;
	int n, i, run = 0, done = 0;

	// "state": the widgets keyboard has no appear or disappear, it is visible while open.
	n = snprintf(buf, size, ",\"keyboard\":{\"open\":true,\"state\":\"%s\",\"board\":%d,\"shift\":%d,\"caps\":%d,"
				 "\"mode\":%d,\"page\":%d,\"predict\":%d,\"dictionary\":\"%s\",\"learned\":%d,\"learned_file\":\"%s\","
				 "\"cursor\":%u,\"text\":\"", ui ? kbdhost_state_name(&kt->h) : "visible", k->board, k->shift, k->caps,
				 k->mode, k->page,
				 k->predict, kbdhost_dict_name(&kt->h, ui ? kbdui_dictionary(ui) : kt->h.app.lex.set.first),
				 kt->h.app.user.learned.count, kt->h.app.user.learned_path, (unsigned) k->text.cursor);
	if (n < size)
		n += kbdhost_json_str(buf + n, size - n, k->text.buf);
	if (n < size)
		n += snprintf(buf + n, size - n, "\",\"candidates\":[");
	for (i = 0; i < k->cands && n < size; ++i) {
		n += snprintf(buf + n, size - n, "%s\"", i ? "," : "");
		if (n < size)
			n += kbdhost_json_str(buf + n, size - n, k->cand[i].word);
		if (n < size)
			n += snprintf(buf + n, size - n, "\"");
	}
	if (ui)
		kbdui_anims(ui, &run, &done);
	if (n < size)
		n += snprintf(buf + n, size - n,
					  "],\"look\":\"%s\",\"type\":\"%s\",\"anims\":%d,\"anims_done\":%d,\"modal\":%d,\"aspect\":\"%s\"",
					  ui ? "wii" : "widgets", ui ? kbdhost_type_name(&kt->h) : "normal", run, done,
					  ui ? kbdui_modal(ui) : -1,
					  // the aspect the layouts were opened at (kbdui_art_load reads the console's)
					  (ui ? kt->h.app.art.aspect : lg_console_aspect()) == LG_ASPECT_16X9 ? "16:9" : "4:3");
	if (ui && n < size)
		n += status_wii_json(buf + n, size - n);
	if (ui && n < size) {
		kbdui_strip_info s;

		// The candidate strip's line: the first and last candidates on it, the arrows, a scroll running.
		if (!kbdui_strip(ui, &s))
			n += snprintf(buf + n, size - n,
						  ",\"strip\":{\"count\":%d,\"first\":%d,\"last\":%d,\"whole\":%d,\"left\":%d,\"right\":%d,"
						  "\"scrolling\":%d}", s.count, s.first, s.last, s.whole, s.left, s.right, s.scrolling);
	}
	if (ui && n < size)
		n += kbdhost_focus_json(&kt->h, buf + n, size - n, true);
	if (n < size)
		n += snprintf(buf + n, size - n, "}");
	return n < size ? n : size - 1;
}

static void status_take(void) {
	static char s[STATUS_MAX];

	kbdhost_status_put(status, sizeof(status), s, status_json(s, sizeof(s)));
}

int kbdtest_status_json(char *buf, int size) {
	return kbdhost_status_get(status, buf, size);
}

// ---- The Wii Menu's look ----

// How a field's keyboard went: closed by the user, or by the PC to open the
// next field (HBCB k) or this one again under the other controls (HBCB c).
typedef enum { FIELD_DONE, FIELD_NEXT, FIELD_AGAIN } field_end;

// The keyboard of the current field until it has gone. For FIELD_AGAIN the
// controls are switched and kt->again holds the text it had.
static field_end run_type(view *v) {
	field_end end = FIELD_DONE;

	while (kbdui_state(kt->h.app.ui) != KBDUI_HIDDEN_AFTER_DISAPPEAR) {
		kbdui_input in;
		u32 bd, bh, bu;
		u64 t0;

		view_plot(v, 0, &bd, &bh, &bu);
		loader_signal_threads();
		if (main_exit_asked() || loader_handshaked()) {
			end = FIELD_DONE;   // HBC is going: no keyboard after this one
			break;
		}
		if (bd & PADS_1)
			kbdui_close(kt->h.app.ui, 0);
		if (kbdtest_asked()) {
			end = FIELD_NEXT;
			kbdui_close(kt->h.app.ui, 0);
		}
		if (controls_asked()) {
			end = FIELD_AGAIN;
			kbdui_close(kt->h.app.ui, 0);
		}
		// As an app does while it shows a dialog of its own over the keyboard.
		if (suspend_asked()) {
			if (kbdui_suspended(kt->h.app.ui))
				kbdui_resume(kt->h.app.ui);
			else
				kbdui_suspend(kt->h.app.ui, 1);
		}
		kbdhost_input(&in, bd, bh);
		t0 = gettime();
		kbdui_update(kt->h.app.ui, &in, kbdui_app_ms());
		kt->h.update_ticks += gettime() - t0;
		++kt->h.updates;
		kbdhost_feedback(&kt->h);   // the update's, and a close's above
		status_take();
	}
	if (end == FIELD_AGAIN) {
		snprintf(kt->again, sizeof(kt->again), "%s", kbdui_text(kt->h.app.ui));
		kt->controls = kt->controls == KBDUI_CONTROLS_MENU ? KBDUI_CONTROLS_KBDUI : KBDUI_CONTROLS_MENU;
	}
	kbdui_stop(kt->h.app.ui);
	return end;
}

// The keyboard, a field at a time, until it has gone; false if it does not start.
static bool run_wii(void) {
	view *v = NULL;
	field_end end = FIELD_NEXT;

	while (end != FIELD_DONE) {
		kbdui_setting s = kbdui_app_setting(&kt->h.app, fields[kt->field].preset);

		s.controls = kt->controls;
		s.initial = kt->again;
		s.hint = fields[kt->field].hint;
		if (fields[kt->field].saved_board)
			s.opt.first = KBDUI_FIRST_SAVED;
		if (fields[kt->field].limit)
			s.opt.limit = fields[kt->field].limit;
		if (fields[kt->field].rows)
			s.opt.rows = fields[kt->field].rows;
		asks_clear();   // a k, s or c sent while no keyboard was open does not act on this one
		if (kbdui_app_start(&kt->h.app, &s) != KBDUI_OK)
			break;
		kt->h.update_ticks = kt->h.draw_ticks = kt->h.updates = kt->h.draws = 0;   // the status's cost is this field's
		memset(&lg_count, 0, sizeof(lg_count));
		kbdhost_feedback(&kt->h);   // its OPEN
		if (!v) {
			v = view_new(1, NULL, 0, 0, TEX_LAYER_DIALOGS, 0);   // HBC's frame: the keyboard is drawn under it
			kbdhost_under(&kt->h, true);
		}
		status_take();
		end = run_type(v);
		kbdui_memo_get(kt->h.app.ui, &kt->h.app.user.memo);   // what the user left, for the next keyboard (saved when the test closes)
		if (end == FIELD_NEXT) {
			kt->field = (kt->field + 1) % FIELDS;
			kt->again[0] = 0;
		}
	}
	if (!v)
		return false;
	kbdhost_under(&kt->h, false);
	view_free(v);
	return true;
}

// ---- The test ----

void show_keyboard_test(void) {
	static const char closed[] = ",\"keyboard\":{\"open\":false}";

	kt = calloc(1, sizeof(*kt));
	if (!kt)
		return;
	kbdhost_load(&kt->h);   // this Wii's files, the dictionaries, and the art when it is on the card

	view_show_logo(false);
	view_show_avatar(false);
	if (!kt->h.app.ui || !run_wii()) {
		kbdhost_drop_ui(&kt->h);   // no art, or it did not start: HBC's own look
		// The widgets have no dictionary dialog: the console's language's.
		kbd_init(&kt->k, kt->text, sizeof(kt->text),
				 &(kbd_field) { .lex = kt->h.app.lex.set.lex[kt->h.app.lex.set.first], .learned = &kt->h.app.user.learned });
		status_take();
		kbdtest_widgets_run(&kt->k, kbdhost_dict_name(&kt->h, kt->h.app.lex.set.first), &kt->h.app.user.learned,
							status_take);
	}
	view_show_logo(true);
	view_show_avatar(true);

	kbdhost_free(&kt->h);   // what changed to the card (a word learned, the memo the Wii look left), then freed
	asks_clear();   // what the PC asked of a keyboard that did not take it ends with the test
	// Last: the PC sees the test closed once its files are on the card, and an HBCB k from then on opens it again.
	kbdhost_status_put(status, sizeof(status), closed, sizeof(closed) - 1);
	free(kt);
	kt = NULL;
}
