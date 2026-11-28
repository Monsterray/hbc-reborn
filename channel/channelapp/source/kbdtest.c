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
// (T9), 2 prediction on or off, 1 goes back. The words typed are learned in
// sd:/wiimenu/keyboard/learned.txt.
//
// The Wii look opens the letter keyboard first; the PC's HBCB k while it is
// open goes on to the number entry (KBDUI_NUMERIC, 16 digits), then the PIN
// (KBDUI_PIN, 4 digits, masked), then the letters again (`types`). Its Eng
// button opens the dictionary dialog; the dictionary picked there stays for
// the next keyboard while the test is open (an app would save the byte).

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
#include "kbdtest.h"
#include "kbdtest_widgets.h"

#define ASH_PATH "sd:/wiimenu/keyboard/sofkeybd.ash"
#define FONT_PATH "sd:/wiimenu/font/wbf1.brfna"
#define DICT_DIR "sd:/wiimenu/keyboard/dict"
#define LEARNED_PATH "sd:/wiimenu/keyboard/learned.txt"

// The status (kbdtest_status_json) is asked for on the network thread. The
// main thread writes it once a frame, after the input; the network thread
// only copies it, so it never reads the keyboard while the main thread
// changes or draws it.
#define STATUS_MAX 2048

// The keyboard types the test opens in turn, each with the limit its Wii
// Menu caller gives it. HBCB k while the test is open closes the keyboard
// and opens the next; the status's "type" names the one open.
typedef struct {
	kbdui_type type;
	const char *name;       // the status's "type"
	unsigned limit;         // characters, 0 for none
} kbdtest_type;

static const kbdtest_type types[] = {
	{ KBDUI_NORMAL_WITHOUT_LINEFEED, "normal", 0 },
	{ KBDUI_NUMERIC, "numeric", 16 },   // the Address Book's Wii number: 16 digits
	{ KBDUI_PIN, "pin", 4 },            // the parental PIN (iplParentalDialog: 4)
};
#define TYPES ((int) (sizeof(types) / sizeof(types[0])))

// What the test reads and runs, kept for as long as it is open.
static struct {
	kbdui_lexicon lex;      // the dictionaries of the console's group (lex.set)
	kbd_learned learned;
	kbdui_art art;
	kbdui *ui;              // the "wii" look; NULL for the widgets
	int type;               // the "wii" look's type: an index in types
	int dict;               // the dictionary picked (kbdui_dictionary), KBDUI_DICT_DEFAULT at first
	kbd k;                  // the widgets' keyboard
	char text[512];
	gfx_entity ent;         // the keyboard, drawn under HBC's view
	gfx_queue_entry qe;
} *kt;

static char status[STATUS_MAX] = ",\"keyboard\":{\"open\":false}";
static volatile bool ask;

void kbdtest_ask(void) {
	ask = true;
}

bool kbdtest_asked(void) {
	bool r = ask;

	ask = false;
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

// The keyboard's state as HBCS's "keyboard" member.
static int status_json(char *buf, int size) {
	const kbd *k = kt->ui ? kbdui_kbd(kt->ui) : &kt->k;
	int n, i, run = 0, done = 0;

	n = snprintf(buf, size, ",\"keyboard\":{\"open\":true,\"board\":%d,\"shift\":%d,\"caps\":%d,\"mode\":%d,\"page\":%d,"
				 "\"predict\":%d,\"dictionary\":\"%s\",\"learned\":%d,\"cursor\":%u,\"text\":\"", k->board, k->shift,
				 k->caps, k->mode, k->page,
				 k->predict, dict_name(kt->ui ? kbdui_dictionary(kt->ui) : kt->lex.set.first),
				 kt->learned.count, (unsigned) k->text.cursor);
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
					  kt->ui ? "wii" : "widgets", kt->ui ? types[kt->type].name : "normal", run, done,
					  kt->ui ? kbdui_modal(kt->ui) : -1,
					  // the aspect the layouts were opened at (kbdui_art_load reads the console's)
					  (kt->ui ? kt->art.aspect : lg_console_aspect()) == LG_ASPECT_16X9 ? "16:9" : "4:3");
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

// The keyboard of the current type until it has gone. *next: it was closed
// to open the next type (the PC asked, HBCB k).
static void run_type(view *v, bool *next) {
	*next = false;
	while (kbdui_state(kt->ui) != KBDUI_HIDDEN_AFTER_DISAPPEAR) {
		kbdui_input in = { 0 };
		u32 bd, bh, bu;
		s32 px, py;
		f32 roll;

		view_plot(v, 0, &bd, &bh, &bu);
		loader_signal_threads();
		if (main_exit_asked() || loader_handshaked())
			break;
		if (bd & PADS_1)
			kbdui_close(kt->ui, 0);
		if (kbdtest_asked()) {
			*next = true;
			kbdui_close(kt->ui, 0);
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
		status_take();
	}
	kbdui_stop(kt->ui);
}

// The keyboard, a type at a time, until it has gone; false if it does not start.
static bool run_wii(void) {
	view *v = NULL;
	bool next = true;

	while (next) {
		const kbdtest_type *t = &types[kt->type];
		kbdui_setting s = { .type = t->type, .initial = "", .limit = t->limit, .dicts = &kt->lex.set,
							.dictionary = kt->dict, .learned = &kt->learned };

		if (kbdui_start(kt->ui, &s, now_ms()) != KBDUI_OK)
			break;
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
		run_type(v, &next);
		if (kbdui_dictionary(kt->ui) >= 0)
			kt->dict = kbdui_dictionary(kt->ui);   // the Menu saves this byte; the test keeps it while it is open
		if (next)
			kt->type = (kt->type + 1) % TYPES;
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

// ---- The test ----

void show_keyboard_test(void) {
	static const char closed[] = ",\"keyboard\":{\"open\":false}";

	kt = calloc(1, sizeof(*kt));
	if (!kt)
		return;
	kbd_learned_load_file(&kt->learned, LEARNED_PATH);
	kbdui_lexicon_load(&kt->lex, DICT_DIR, &kt->learned);
	kt->dict = KBDUI_DICT_DEFAULT;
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

	kbd_learned_save_file(&kt->learned, LEARNED_PATH);
	drop_wii();
	kbdui_lexicon_free(&kt->lex);
	free(kt);
	kt = NULL;
}
