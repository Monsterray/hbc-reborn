// sdk/kbdui hosted in HBC (kbdhost.h): what the keyboard test and the
// keyboard playground share.

#include <stdio.h>
#include <string.h>

#include <ogcsys.h>
#include <ogc/machine/processor.h>
#include <ogc/lwp_watchdog.h>

#include "../config.h"
#include "controls.h"
#include "view.h"
#include "title.h"
#include "kbdhost.h"

#define ASH_PATH "sd:/wiimenu/keyboard/sofkeybd.ash"
#define FONT_PATH "sd:/wiimenu/font/wbf1.brfna"
#define FONT2_PATH "sd:/wiimenu/font/wbf2.brfna"
#define DICT_DIR "sd:/wiimenu/keyboard/dict"
// This Wii's files (%08lx: its console ID), and the learned words of HBCs
// before them, shared by every Wii that used the card.
#define LEARNED_FMT "sd:/wiimenu/keyboard/learned-%08lx.txt"
#define MEMO_FMT "sd:/wiimenu/keyboard/memo-%08lx.bin"
#define LEARNED_SHARED "sd:/wiimenu/keyboard/learned.txt"

// This Wii's learned words and memo (kbdui_user: each written back only when
// it changed). Without a learned file of its own, the shared one older HBCs
// wrote: its words go to this Wii's file at the save (once; the shared file
// stays for the other Wiis).
static void files_load(kbdhost *h) {
	unsigned long id = title_get_device_id();
	char learned[64], memo[64];

	snprintf(learned, sizeof(learned), LEARNED_FMT, id);
	snprintf(memo, sizeof(memo), MEMO_FMT, id);
	kbdui_user_load(&h->user, learned, memo, LEARNED_SHARED);
}

void kbdhost_load(kbdhost *h) {
	memset(h, 0, sizeof(*h));
	files_load(h);
	kbdui_lexicon_load(&h->lex, DICT_DIR, &h->user.learned);
	if (kbdui_art_load(&h->art, ASH_PATH, FONT_PATH) != KBDUI_OK)
		return;
	// The letter boxes' font; without it (a card an older HBC saved the art to) they write in the system font.
	kbdui_art_load_font2(&h->art, FONT2_PATH);
	if (!(h->ui = kbdui_new(&h->art)))
		kbdui_art_free(&h->art);   // the art loaded, a layout did not open
}

void kbdhost_drop_ui(kbdhost *h) {
	if (h->ui) {
		kbdui_free(h->ui);
		kbdui_art_free(&h->art);
		h->ui = NULL;
	}
}

void kbdhost_free(kbdhost *h) {
	kbdui_user_save(&h->user);   // what changed: a word learned, the memo a keyboard left
	kbdhost_drop_ui(h);
	kbdui_lexicon_free(&h->lex);
}

// The keyboard, drawn in HBC's frame in the rectangle of the entity: the
// layouts' plane stretched over the whole picture, as the Wii Menu does.
static void draw(void *ctx, const gfx_rect *r) {
	kbdhost *h = ctx;
	lg_view v;
	u64 t0 = gettime();

	if (!h || !h->ui)
		return;
	v.x = r->x;
	v.y = r->y;
	v.w = r->w;
	v.h = r->h;
	v.z = r->z_far;
	v.win_w = KBDUI_W;
	v.win_h = KBDUI_H;
	kbdui_draw(h->ui, &v);
	h->draw_ticks += gettime() - t0;
	++h->draws;
	gfx_depth_fill(r);
}

void kbdhost_under(kbdhost *h, bool on) {
	if (!on) {
		view_set_under(NULL);
		return;
	}
	h->ent.type = GFXE_DRAW;
	h->ent.draw.fn = draw;
	h->ent.draw.ctx = h;
	h->ent.w = view_width;
	h->ent.h = view_height;
	gfx_qe_entity(&h->qe, &h->ent, 0, 0, -2, COL_DEFAULT);
	view_set_under(&h->qe);
}

// The pads as kbdui's buttons.
static u32 buttons(u32 pads) {
	static const struct {
		u32 pad, in;
	} map[] = { { PADS_A, KBDUI_IN_A }, { PADS_B, KBDUI_IN_B }, { PADS_PLUS, KBDUI_IN_PLUS },
				{ PADS_MINUS, KBDUI_IN_MINUS }, { PADS_2, KBDUI_IN_TWO }, { PADS_UP, KBDUI_IN_UP },
				{ PADS_DOWN, KBDUI_IN_DOWN }, { PADS_LEFT, KBDUI_IN_LEFT }, { PADS_RIGHT, KBDUI_IN_RIGHT } };
	u32 in = 0;
	size_t i;

	for (i = 0; i < sizeof(map) / sizeof(map[0]); ++i)
		if (pads & map[i].pad)
			in |= map[i].in;
	return in;
}

void kbdhost_input(kbdui_input *in, u32 down, u32 held) {
	s32 px, py;
	f32 roll;

	memset(in, 0, sizeof(*in));
	in->down = buttons(down);
	in->held = buttons(held);   // A held on a strip arrow scrolls on, on Backspace or Space repeats
	// The pointer in the layouts' units: the plane fills the picture.
	if (controls_ir(&px, &py, &roll)) {
		in->pointer = 1;
		in->x = (px - view_width / 2.0f) * (KBDUI_W / view_width);
		in->y = (py - view_height / 2.0f) * (KBDUI_H / 480.0f);
	}
}

// HBC's own pulse where kbdui says to rumble (kbdui_feedback_rumbles: the
// focus coming to a button), on the controller that moved it: the pointing
// remote for the pointer's (FOCUS arg 1), the one whose D-pad did it for the
// D-pad's (view_rumble, with the Wii Menu keyboard's period). It keeps to the
// console's rumble setting as HBC's buttons do: asked only when that is on,
// counted only when a controller had a motor to start.
// HBC has no sound effects; an app plays the Wii Menu's sound for each kind
// here (sdk/kbdui's README.md, Feedback).
void kbdhost_feedback(kbdhost *h) {
	kbdui_feedback fb;

	while (kbdui_feedback_next(h->ui, &fb)) {
		if ((unsigned) fb.kind < KBDUI_FB_KINDS)
			h->fb_count[fb.kind]++;
		if (!kbdui_feedback_rumbles(&fb) || !view_rumble_enabled())
			continue;
		h->rumble_asks++;
		if (view_rumble(fb.kind == KBDUI_FB_FOCUS && fb.arg == 1, VIEW_RUMBLE_KEYBOARD_MS))
			h->rumbles++;
	}
}

u32 kbdhost_now_ms(void) {
	return (u32) ticks_to_millisecs(gettime());
}

// ---- Status ----

const char *kbdhost_dict_name(const kbdhost *h, int d) {
	return d >= 0 && d < KBDUI_DICTS && h->lex.set.lex[d] && h->lex.set.lex[d]->dict ? kbdui_dict_name(d) : "";
}

const char *kbdhost_type_name(const kbdhost *h) {
	kbdui_options o;

	kbdui_options_get(h->ui, &o);
	return o.base != KBDUI_BASE_NUMBER ? "normal" : o.secret ? "pin" : "numeric";
}

const char *kbdhost_state_name(const kbdhost *h) {
	static const char *const names[] = { "hidden", "appearing", "visible", "disappearing", "hidden_after" };
	unsigned s = h->ui ? (unsigned) kbdui_state(h->ui) : 0;

	return s < sizeof(names) / sizeof(names[0]) ? names[s] : "hidden";
}

int kbdhost_focus_json(const kbdhost *h, char *buf, int size, bool ch) {
	kbdui_focus_info f;
	int n;

	if (size <= 0 || !h->ui || kbdui_focus(h->ui, &f)) {
		if (size > 0)
			buf[0] = 0;
		return 0;
	}
	n = snprintf(buf, size, ",\"focus\":{\"name\":\"%s\",\"x\":%d,\"y\":%d", f.name, (int) f.x, (int) f.y);
	if (ch && n < size)
		n += snprintf(buf + n, size - n, ",\"ch\":\"");
	if (ch && n < size)
		n += kbdhost_json_str(buf + n, size - n, f.ch);
	if (ch && n < size)
		n += snprintf(buf + n, size - n, "\"");
	if (n < size)
		n += snprintf(buf + n, size - n, "}");
	return n < size ? n : size - 1;
}

int kbdhost_json_str(char *buf, int size, const char *s) {
	int n = 0;

	if (size <= 0)
		return 0;
	while (*s) {
		u8 c = (u8) *s;
		// A UTF-8 character goes whole or not at all, so a cut text is still UTF-8.
		int len = c < 0xC0 ? 1 : c < 0xE0 ? 2 : c < 0xF0 ? 3 : 4;

		if (n + len + 7 >= size)
			break;
		if (c == '"' || c == '\\') {
			n += snprintf(buf + n, size - n, "\\%c", c);
			++s;
		} else if (c < 0x20) {
			n += snprintf(buf + n, size - n, "\\u%04x", c);
			++s;
		} else {
			while (len-- && *s)
				buf[n++] = *s++;
		}
	}
	buf[n < size ? n : size - 1] = 0;
	return n;
}

void kbdhost_status_put(char *dst, int dst_size, const char *s, int n) {
	u32 level;

	if (dst_size <= 0)
		return;
	if (n >= dst_size)
		n = dst_size - 1;
	_CPU_ISR_Disable(level);
	memcpy(dst, s, n);
	dst[n] = 0;
	_CPU_ISR_Restore(level);
}

int kbdhost_status_get(const char *src, char *buf, int size) {
	u32 level;
	int n;

	if (size <= 0)
		return 0;
	_CPU_ISR_Disable(level);
	n = strlen(src);
	if (n >= size)
		n = size - 1;
	memcpy(buf, src, n);
	buf[n] = 0;
	_CPU_ISR_Restore(level);
	return n;
}
