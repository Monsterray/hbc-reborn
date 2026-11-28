// The keyboard test: HOME > HBC > Keyboard test. sdk/kbd's core (kbd.h) to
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
// in memo-<id>.bin, as an app keeps them for its next keyboard.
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
// counted in the status ("feedback", by kind, and "rumbles"): the focus coming
// to a button gives HBC's rumble pulse, as the Wii Menu's does, when the
// console's rumble setting allows it ("rumble"). HBC plays no sounds.

#include <stdio.h>
#include <string.h>
#include <stdlib.h>

#include <ogcsys.h>
#include <ogc/machine/processor.h>
#include <ogc/lwp_watchdog.h>

#include "../config.h"
#include "../../../sdk/kbdui/kbdui.h"
#include "controls.h"
#include "gfx.h"
#include "view.h"
#include "loader.h"
#include "title.h"
#include "kbdtest.h"
#include "kbdtest_widgets.h"

#define ASH_PATH "sd:/wiimenu/keyboard/sofkeybd.ash"
#define FONT_PATH "sd:/wiimenu/font/wbf1.brfna"
#define DICT_DIR "sd:/wiimenu/keyboard/dict"
// This Wii's files (%08lx: its console ID), and the learned words of HBCs
// before them, shared by every Wii that used the card.
#define LEARNED_FMT "sd:/wiimenu/keyboard/learned-%08lx.txt"
#define MEMO_FMT "sd:/wiimenu/keyboard/memo-%08lx.bin"
#define LEARNED_SHARED "sd:/wiimenu/keyboard/learned.txt"

// The status (kbdtest_status_json) is asked for on the network thread. The
// main thread writes it once a frame, after the input; the network thread
// only copies it, so it never reads the keyboard while the main thread
// changes or draws it.
#define STATUS_MAX 3072

// The fields the test opens in turn, each a preset (the rules a Wii Menu
// caller gives it) with its hint. HBCB k while the test is open closes the
// keyboard and opens the next; the status's "preset" names the one open.
typedef struct {
	kbdui_preset preset;
	const char *hint;
} kbdtest_field;

static const kbdtest_field fields[] = {
	{ KBDUI_PRESET_TEXT, "Type here" },
	{ KBDUI_PRESET_WII_NUMBER, "Wii Number" },
	{ KBDUI_PRESET_PIN, "Enter the PIN" },
	{ KBDUI_PRESET_MII_NAME, "Mii name" },
};
#define FIELDS ((int) (sizeof(fields) / sizeof(fields[0])))

// What the test reads and runs, kept for as long as it is open.
static struct {
	kbdui_lexicon lex;      // the dictionaries of the console's group (lex.set)
	kbd_learned learned;
	u32 learned_clock;      // learned.clock as loaded: the words are saved when it moved
	bool learned_moved;     // the words came from the shared file: saved to this Wii's at the close
	kbdui_memo memo;        // the "wii" look's memo: the card's, then each keyboard's (kbdui_memo_get)
	u8 memo_saved[KBDUI_MEMO_BYTES];   // the memo as on the card (packed): saved when it changed
	char learned_path[64], memo_path[64];
	kbdui_art art;
	kbdui *ui;              // the "wii" look; NULL for the widgets
	int field;              // the "wii" look's field: an index in fields
	kbdui_controls controls;   // the "wii" look's controls (HBCB c switches them)
	char again[512];        // the text a field opens again with (HBCB c), "" for a new field
	unsigned fb_count[KBDUI_FB_KINDS];   // the "wii" look's feedback since the test opened, by kind
	unsigned rumbles;       // the pulses that feedback started
	kbd k;                  // the widgets' keyboard
	char text[512];
	gfx_entity ent;         // the keyboard, drawn under HBC's view
	gfx_queue_entry qe;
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

static u32 now_ms(void) {
	return (u32) ticks_to_millisecs(gettime());
}

// ---- Status for the PC ----

// Dictionary d's name ("ENAM") when it has a word list on the card, else "".
static const char *dict_name(int d) {
	return d >= 0 && d < KBDUI_DICTS && kt->lex.set.lex[d] && kt->lex.set.lex[d]->dict ? kbdui_dict_name(d) : "";
}

// s as a JSON string's contents (quotes, backslashes and controls escaped).
static int json_str(char *buf, int size, const char *s) {
	int n = 0;

	for (; *s && n + 7 < size; ++s) {
		u8 c = (u8) *s;

		if (c == '"' || c == '\\')
			n += snprintf(buf + n, size - n, "\\%c", c);
		else if (c < 0x20)
			n += snprintf(buf + n, size - n, "\\u%04x", c);
		else
			buf[n++] = c;
	}
	buf[n < size ? n : size - 1] = 0;
	return n;
}

// The status's "type": the field's kbdui_type ("normal" for the letters).
static const char *type_name(kbdui_preset p) {
	kbdui_setting s = { 0 };

	kbdui_preset_set(&s, p);
	return s.type == KBDUI_NUMERIC ? "numeric" : s.type == KBDUI_PIN ? "pin" : "normal";
}

// The Wii look's own members: the field's preset, controls and hint,
// suspended, the memo (the one the keyboard opened with, until it closes) and
// its file.
static int status_wii_json(char *buf, int size) {
	kbdui_preset p = fields[kt->field].preset;
	kbdui_memo m;
	int n, i;

	kbdui_memo_get(kt->ui, &m);
	n = snprintf(buf, size, ",\"preset\":\"%s\",\"controls\":\"%s\",\"suspended\":%d,\"hint\":\"", kbdui_preset_name(p),
				 kt->controls == KBDUI_CONTROLS_MENU ? "menu" : "kbdui", kbdui_suspended(kt->ui));
	if (n < size)
		n += json_str(buf + n, size - n, kbdui_hint(kt->ui));
	if (n < size)
		n += snprintf(buf + n, size - n,
					  "\",\"memo\":{\"dictionary\":%d,\"predict\":%d,\"page\":%d,\"board\":%d,\"mode\":%d},"
					  "\"memo_file\":\"%s\",\"feedback\":{",
					  m.dictionary, m.predict, m.page, m.board, m.mode, kt->memo_path);
	// The feedback counted by kind since the test opened, the pulses it started, and the console's setting.
	for (i = 0; i < KBDUI_FB_KINDS && n < size; ++i)
		n += snprintf(buf + n, size - n, "%s\"%s\":%u", i ? "," : "", kbdui_feedback_name((kbdui_fb_kind) i),
					  kt->fb_count[i]);
	if (n < size)
		n += snprintf(buf + n, size - n, "},\"rumbles\":%u,\"rumble\":%s", kt->rumbles,
					  view_rumble_enabled() ? "true" : "false");
	return n < size ? n : size - 1;
}

// The keyboard's state as HBCS's "keyboard" member.
static int status_json(char *buf, int size) {
	const kbd *k = kt->ui ? kbdui_kbd(kt->ui) : &kt->k;
	int n, i, run = 0, done = 0;

	n = snprintf(buf, size, ",\"keyboard\":{\"open\":true,\"board\":%d,\"shift\":%d,\"caps\":%d,\"mode\":%d,\"page\":%d,"
				 "\"predict\":%d,\"dictionary\":\"%s\",\"learned\":%d,\"learned_file\":\"%s\",\"cursor\":%u,\"text\":\"",
				 k->board, k->shift, k->caps, k->mode, k->page,
				 k->predict, dict_name(kt->ui ? kbdui_dictionary(kt->ui) : kt->lex.set.first),
				 kt->learned.count, kt->learned_path, (unsigned) k->text.cursor);
	if (n < size)
		n += json_str(buf + n, size - n, k->text.buf);
	if (n < size)
		n += snprintf(buf + n, size - n, "\",\"candidates\":[");
	for (i = 0; i < k->cands && n < size; ++i) {
		n += snprintf(buf + n, size - n, "%s\"", i ? "," : "");
		if (n < size)
			n += json_str(buf + n, size - n, k->cand[i].word);
		if (n < size)
			n += snprintf(buf + n, size - n, "\"");
	}
	if (kt->ui)
		kbdui_anims(kt->ui, &run, &done);
	if (n < size)
		n += snprintf(buf + n, size - n,
					  "],\"look\":\"%s\",\"type\":\"%s\",\"anims\":%d,\"anims_done\":%d,\"modal\":%d,\"aspect\":\"%s\"",
					  kt->ui ? "wii" : "widgets", kt->ui ? type_name(fields[kt->field].preset) : "normal", run, done,
					  kt->ui ? kbdui_modal(kt->ui) : -1,
					  // the aspect the layouts were opened at (kbdui_art_load reads the console's)
					  (kt->ui ? kt->art.aspect : lg_console_aspect()) == LG_ASPECT_16X9 ? "16:9" : "4:3");
	if (kt->ui && n < size)
		n += status_wii_json(buf + n, size - n);
	if (kt->ui && n < size) {
		kbdui_strip_info s;

		// The candidate strip's line: the first and last candidates on it, the arrows, a scroll running.
		if (!kbdui_strip(kt->ui, &s))
			n += snprintf(buf + n, size - n,
						  ",\"strip\":{\"count\":%d,\"first\":%d,\"last\":%d,\"whole\":%d,\"left\":%d,\"right\":%d,"
						  "\"scrolling\":%d}", s.count, s.first, s.last, s.whole, s.left, s.right, s.scrolling);
	}
	if (kt->ui && n < size) {
		kbdui_focus_info f;

		if (!kbdui_focus(kt->ui, &f)) {
			n += snprintf(buf + n, size - n, ",\"focus\":{\"name\":\"%s\",\"x\":%d,\"y\":%d,\"ch\":\"", f.name,
						  (int) f.x, (int) f.y);
			if (n < size)
				n += json_str(buf + n, size - n, f.ch);
			if (n < size)
				n += snprintf(buf + n, size - n, "\"}");
		}
	}
	if (n < size)
		n += snprintf(buf + n, size - n, "}");
	return n < size ? n : size - 1;
}

// The status as the network thread will read it.
static void status_set(const char *s, int n) {
	u32 level;

	_CPU_ISR_Disable(level);
	memcpy(status, s, n);
	status[n] = 0;
	_CPU_ISR_Restore(level);
}

static void status_take(void) {
	static char s[STATUS_MAX];

	status_set(s, status_json(s, sizeof(s)));
}

int kbdtest_status_json(char *buf, int size) {
	u32 level;
	int n;

	if (size <= 0)
		return 0;
	_CPU_ISR_Disable(level);
	n = strlen(status);
	if (n >= size)
		n = size - 1;
	memcpy(buf, status, n);
	buf[n] = 0;
	_CPU_ISR_Restore(level);
	return n;
}

// ---- The Wii Menu's look ----

// The keyboard, drawn in HBC's frame in the rectangle of the entity: the
// layouts' plane stretched over the whole picture, as the Wii Menu does.
static void draw(void *ctx, const gfx_rect *r) {
	lg_view v;

	(void) ctx;
	if (!kt || !kt->ui)
		return;
	v.x = r->x;
	v.y = r->y;
	v.w = r->w;
	v.h = r->h;
	v.z = r->z_far;
	v.win_w = KBDUI_W;
	v.win_h = KBDUI_H;
	kbdui_draw(kt->ui, &v);
	gfx_depth_fill(r);
}

// The pads as kbdui's buttons; 1 is the caller's (it closes the keyboard).
static u32 buttons(u32 bd) {
	static const struct {
		u32 pad, in;
	} map[] = { { PADS_A, KBDUI_IN_A }, { PADS_B, KBDUI_IN_B }, { PADS_PLUS, KBDUI_IN_PLUS },
				{ PADS_MINUS, KBDUI_IN_MINUS }, { PADS_2, KBDUI_IN_TWO }, { PADS_UP, KBDUI_IN_UP },
				{ PADS_DOWN, KBDUI_IN_DOWN }, { PADS_LEFT, KBDUI_IN_LEFT }, { PADS_RIGHT, KBDUI_IN_RIGHT } };
	u32 in = 0;
	size_t i;

	for (i = 0; i < sizeof(map) / sizeof(map[0]); ++i)
		if (bd & map[i].pad)
			in |= map[i].in;
	return in;
}

// What the keyboard reported since the last call (kbdui_feedback_next),
// after a start, an update and a close: counted for the status, and HBC's own
// pulse where the Wii Menu rumbles (the focus coming to a button), which keeps
// to the console's rumble setting as HBC's buttons do. HBC has no sound
// effects; an app plays the Wii Menu's sound for each kind here (sdk/kbdui's
// README.md, Feedback).
static void feedback(void) {
	kbdui_feedback fb;

	while (kbdui_feedback_next(kt->ui, &fb)) {
		if ((unsigned) fb.kind < KBDUI_FB_KINDS)
			kt->fb_count[fb.kind]++;
		if (kbdui_feedback_rumbles(&fb) && view_rumble())
			kt->rumbles++;
	}
}

// How a field's keyboard went: closed by the user, or by the PC to open the
// next field (HBCB k) or this one again under the other controls (HBCB c).
typedef enum { FIELD_DONE, FIELD_NEXT, FIELD_AGAIN } field_end;

// The keyboard of the current field until it has gone. For FIELD_AGAIN the
// controls are switched and kt->again holds the text it had.
static field_end run_type(view *v) {
	field_end end = FIELD_DONE;

	while (kbdui_state(kt->ui) != KBDUI_HIDDEN_AFTER_DISAPPEAR) {
		kbdui_input in = { 0 };
		u32 bd, bh, bu;
		s32 px, py;
		f32 roll;

		view_plot(v, 0, &bd, &bh, &bu);
		loader_signal_threads();
		if (main_exit_asked() || loader_handshaked()) {
			end = FIELD_DONE;   // HBC is going: no keyboard after this one
			break;
		}
		if (bd & PADS_1)
			kbdui_close(kt->ui, 0);
		if (kbdtest_asked()) {
			end = FIELD_NEXT;
			kbdui_close(kt->ui, 0);
		}
		if (controls_asked()) {
			end = FIELD_AGAIN;
			kbdui_close(kt->ui, 0);
		}
		// As an app does while it shows a dialog of its own over the keyboard.
		if (suspend_asked()) {
			if (kbdui_suspended(kt->ui))
				kbdui_resume(kt->ui);
			else
				kbdui_suspend(kt->ui, 1);
		}
		in.down = buttons(bd);
		in.held = buttons(bh);   // A held on a strip arrow scrolls on
		// The pointer in the layouts' units: the plane fills the picture.
		if (controls_ir(&px, &py, &roll)) {
			in.pointer = 1;
			in.x = (px - view_width / 2.0f) * (KBDUI_W / view_width);
			in.y = (py - view_height / 2.0f) * (KBDUI_H / 480.0f);
		}
		kbdui_update(kt->ui, &in, now_ms());
		feedback();   // the update's, and a close's above
		status_take();
	}
	if (end == FIELD_AGAIN) {
		snprintf(kt->again, sizeof(kt->again), "%s", kbdui_text(kt->ui));
		kt->controls = kt->controls == KBDUI_CONTROLS_MENU ? KBDUI_CONTROLS_KBDUI : KBDUI_CONTROLS_MENU;
	}
	kbdui_stop(kt->ui);
	return end;
}

// The keyboard, a field at a time, until it has gone; false if it does not start.
static bool run_wii(void) {
	view *v = NULL;
	field_end end = FIELD_NEXT;

	while (end != FIELD_DONE) {
		kbdui_setting s = { .controls = kt->controls, .initial = kt->again, .hint = fields[kt->field].hint,
							.dicts = &kt->lex.set, .memo = &kt->memo, .learned = &kt->learned };

		kbdui_preset_set(&s, fields[kt->field].preset);
		suspend_asked();   // an s sent while no keyboard was open does not suspend this one
		if (kbdui_start(kt->ui, &s, now_ms()) != KBDUI_OK)
			break;
		feedback();   // its OPEN
		if (!v) {
			v = view_new(1, NULL, 0, 0, TEX_LAYER_DIALOGS, 0);   // HBC's frame: the keyboard is drawn under it
			kt->ent.type = GFXE_DRAW;
			kt->ent.draw.fn = draw;
			kt->ent.draw.ctx = NULL;
			kt->ent.w = view_width;
			kt->ent.h = view_height;
			gfx_qe_entity(&kt->qe, &kt->ent, 0, 0, -2, COL_DEFAULT);
			view_set_under(&kt->qe);
		}
		status_take();
		end = run_type(v);
		kbdui_memo_get(kt->ui, &kt->memo);   // what the user left, for the next keyboard (saved when the test closes)
		if (end == FIELD_NEXT) {
			kt->field = (kt->field + 1) % FIELDS;
			kt->again[0] = 0;
		}
	}
	if (!v)
		return false;
	view_set_under(NULL);
	view_free(v);
	return true;
}

static void drop_wii(void) {
	if (kt->ui) {
		kbdui_free(kt->ui);
		kbdui_art_free(&kt->art);
		kt->ui = NULL;
	}
}

// ---- This Wii's files ----

// The memo's bytes from the card (at most KBDUI_MEMO_BYTES; 0 without a
// file). A save cut off between its two steps left only "<memo>.part": that
// is read instead.
static size_t memo_read(u8 *b) {
	char part[sizeof(kt->memo_path) + 5];
	FILE *f = fopen(kt->memo_path, "rb");
	size_t n = 0;

	snprintf(part, sizeof(part), "%s.part", kt->memo_path);
	if (!f)
		f = fopen(part, "rb");
	if (f) {
		n = fread(b, 1, KBDUI_MEMO_BYTES, f);
		fclose(f);
	}
	return n;
}

// Written whole to the .part, then put in place, so a power cut leaves the
// old memo or the new one (or, between the two steps, only the .part).
static void memo_write(const u8 *b) {
	char part[sizeof(kt->memo_path) + 5];
	FILE *f;
	bool ok;

	snprintf(part, sizeof(part), "%s.part", kt->memo_path);
	if (!(f = fopen(part, "wb")))
		return;
	ok = fwrite(b, 1, KBDUI_MEMO_BYTES, f) == KBDUI_MEMO_BYTES;
	ok = !fclose(f) && ok;
	if (!ok) {
		remove(part);
		return;
	}
	remove(kt->memo_path);   // FAT's rename does not replace a file
	rename(part, kt->memo_path);
}

// The learned words and the memo, from this Wii's files. Without a learned
// file of its own, the shared one older HBCs wrote: its words go to this
// Wii's file at the close (once; the shared file stays for the other Wiis).
static void files_load(void) {
	unsigned long id = title_get_device_id();
	u8 b[KBDUI_MEMO_BYTES];
	size_t n;

	snprintf(kt->learned_path, sizeof(kt->learned_path), LEARNED_FMT, id);
	snprintf(kt->memo_path, sizeof(kt->memo_path), MEMO_FMT, id);
	if (kbd_learned_load_file(&kt->learned, kt->learned_path) != KBD_OK)
		kt->learned_moved = kbd_learned_load_file(&kt->learned, LEARNED_SHARED) == KBD_OK && kt->learned.count;
	kt->learned_clock = kt->learned.clock;
	n = memo_read(b);
	kbdui_memo_unpack(&kt->memo, b, n);   // the defaults without a file, or for one it cannot read
	memcpy(kt->memo_saved, b, n);
}

// What changed, back to the card: the learned words when a word was learned
// (or they came from the shared file), the memo when it is not the card's.
// Both are written whole beside the file, then put in its place.
static void files_save(void) {
	u8 b[KBDUI_MEMO_BYTES];

	if (kt->learned_moved || kt->learned.clock != kt->learned_clock)
		kbd_learned_save_file(&kt->learned, kt->learned_path);
	kbdui_memo_pack(&kt->memo, b);
	if (memcmp(b, kt->memo_saved, sizeof(b)))
		memo_write(b);
}

// ---- The test ----

void show_keyboard_test(void) {
	static const char closed[] = ",\"keyboard\":{\"open\":false}";

	kt = calloc(1, sizeof(*kt));
	if (!kt)
		return;
	files_load();
	kbdui_lexicon_load(&kt->lex, DICT_DIR, &kt->learned);
	if (kbdui_art_load(&kt->art, ASH_PATH, FONT_PATH) == KBDUI_OK && !(kt->ui = kbdui_new(&kt->art)))
		kbdui_art_free(&kt->art);   // the art loaded, a layout did not open

	view_show_logo(false);
	view_show_avatar(false);
	if (!kt->ui || !run_wii()) {
		drop_wii();   // no art, or it did not start: HBC's own look
		// The widgets have no dictionary dialog: the console's language's.
		kbd_init(&kt->k, kt->text, sizeof(kt->text), "", kt->lex.set.lex[kt->lex.set.first]);
		kt->k.learned = &kt->learned;
		status_take();
		kbdtest_widgets_run(&kt->k, dict_name(kt->lex.set.first), &kt->learned, status_take);
	}
	status_set(closed, sizeof(closed) - 1);
	view_show_logo(true);
	view_show_avatar(true);

	files_save();
	drop_wii();
	kbdui_lexicon_free(&kt->lex);
	free(kt);
	kt = NULL;
}
