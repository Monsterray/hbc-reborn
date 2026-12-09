// The keyboard playground: HOME > HBC > Keyboard playground. The Wii Menu's
// text fields as a list like Wii Settings': each field a white title over a
// box with its text in grey. A on a box opens the Wii Menu's keyboard that
// field has (sdk/kbdui, one of its presets, with the field's limits and the
// Menu's hint inside the keyboard); OK keeps the text typed, Cancel (and 1)
// the text it had. A secret field (the PIN, the wireless key, the secret
// answer) shows "****" once it holds text and opens empty; only the PIN is
// masked inside the keyboard, as in the Menu.
//
// The tabs along the bottom (Names, Text, Numbers) each have a page or more
// of boxes; the arrows beside them, or Left and Right on a box, turn the
// page. Up and Down go along the boxes and the tabs. B, or 1, goes back to
// the app list. The texts last while the playground is open; the keyboard's
// own files (this Wii's learned words and memo) are kept as the keyboard
// test keeps them (kbdhost.c); a secret field teaches them nothing.
//
// The status (HBCS "kbdplay") never holds a secret field's text, and of its
// open keyboard's focus never the key's character; the key itself only
// while the PC alone has driven that keyboard (kp_focus_show), so a PC that
// reads the status cannot follow someone typing a PIN or a key at the Wii.
//
// The fields are a table (kbdplay_fields.c): a field is one row there.

#include <stdio.h>
#include <string.h>
#include <stdlib.h>

#include <ogcsys.h>

#include "../config.h"
#include "controls.h"
#include "theme.h"
#include "font.h"
#include "widgets.h"
#include "view.h"
#include "dialogs.h"
#include "loader.h"
#include "panic.h"
#include "i18n.h"
#include "kbdhost.h"
#include "../../../sdk/kbdui/kbdui_debug.h"
#include "kbdplay_fields.h"
#include "kbdplay.h"

#define KP_PAGE_MAX 6           // boxes on a page, at most
#define KP_TOP 52               // the first title's top
#define KP_TITLE_H 24           // a title, over its box
#define KP_ROW_GAP 12           // under a box
#define KP_BOTTOM 20            // under the tabs
#define KP_GAP 8
#define KP_BOX_PAD 16           // a box's text, in from its sides
#define KP_TEXT_RGBA 0xB4B4B4FF // a box's text: grey, as Wii Settings shows a field's
#define KP_STATUS_MAX 6144
#define KP_STATUS_SHOWN 200     // of a box's text, in the status (its length is whole)

// The view's widgets.
#define W_HINT 0
#define W_PAGE 1
#define W_TAB 2
#define W_PREV (W_TAB + KP_TABS)
#define W_NEXT (W_PREV + 1)
#define W_TITLE (W_NEXT + 1)
#define W_BOX (W_TITLE + KP_PAGE_MAX)
#define W_COUNT (W_BOX + KP_PAGE_MAX)

// What the playground keeps while it is open.
static struct {
	kbdhost h;              // the keyboard, its art, and this Wii's keyboard files
	kp_texts texts;         // each field's text
	kp_nav nav;             // the tab and page shown, the focus
	view *v;                // the list
	view *kv;               // the keyboard's frame: the keyboard is drawn under it
	int field;              // the field whose keyboard is open, -1 for none
	bool local;             // someone at the Wii has used that keyboard (controls_local): kp_focus_show
	bool leaving;           // HBC is going: no more keyboards
} *kp;

static char status[KP_STATUS_MAX] = ",\"kbdplay\":{\"open\":false}";
static volatile bool ask;

void kbdplay_ask(void) {
	ask = true;
}

bool kbdplay_asked(void) {
	bool r = ask;

	ask = false;
	return r;
}

// ---- Status for the PC ----

static int box_json(char *buf, int size, int f) {
	const kp_field *k = &kp_fields[f];
	const char *shown = kp_shown(&kp->texts, f);
	int n;

	n = snprintf(buf, size, "%s{\"title\":\"%s\",\"tab\":\"%s\",\"preset\":\"%s\",\"secret\":%s,\"length\":%d,\"shown\":\"",
				 f ? "," : "", k->title, kp_tab_names[k->tab], kbdui_preset_name(k->preset),
				 k->secret ? "true" : "false", kp_length(kp->texts.text[f]));
	if (n < size)
		n += kbdhost_json_str(buf + n, size - n < KP_STATUS_SHOWN ? size - n : KP_STATUS_SHOWN, shown);
	if (n < size)
		n += snprintf(buf + n, size - n, "\"}");
	return n < size ? n : size - 1;
}

// The keyboard open: its field, preset and kind, its text (a secret
// field's only by its length) and focus (a secret field's as kp_focus_show
// lets it: never its character, and nothing once someone at the Wii has
// used the keyboard).
static int keyboard_json(char *buf, int size) {
	const kp_field *k;
	const char *text;
	kp_focus_shown fs;
	int n;

	if (kp->field < 0)
		return snprintf(buf, size, ",\"keyboard\":{\"open\":false}");
	k = &kp_fields[kp->field];
	text = kbdui_text(kp->h.app.ui);
	fs = kp_focus_show(kp->field, kp->local);
	n = snprintf(buf, size, ",\"keyboard\":{\"open\":true,\"state\":\"%s\",\"field\":\"%s\",\"preset\":\"%s\","
				 "\"type\":\"%s\",\"secret\":%s,\"board\":%d,\"length\":%d,\"text\":\"", kbdhost_state_name(&kp->h),
				 k->title, kbdui_preset_name(k->preset), kbdhost_type_name(&kp->h), k->secret ? "true" : "false",
				 kbdui_kbd(kp->h.app.ui)->board, kp_length(text));
	if (n < size && !k->secret)
		n += kbdhost_json_str(buf + n, size - n, text);
	if (n < size)
		n += snprintf(buf + n, size - n, "\",\"hint\":\"");
	if (n < size)
		n += kbdhost_json_str(buf + n, size - n, kbdui_hint(kp->h.app.ui));
	if (n < size)
		n += snprintf(buf + n, size - n, "\"");
	if (n < size && fs != KP_FOCUS_NONE)
		n += kbdhost_focus_json(&kp->h, buf + n, size - n, fs == KP_FOCUS_ALL);
	else if (n < size)
		n += snprintf(buf + n, size - n, ",\"focus\":{\"hidden\":true}");
	if (n < size)
		n += snprintf(buf + n, size - n, "}");
	return n < size ? n : size - 1;
}

static int status_json(char *buf, int size) {
	const kp_nav *nv = &kp->nav;
	int f = kp_nav_field(nv), n, i;

	n = snprintf(buf, size, ",\"kbdplay\":{\"open\":true,\"tab\":\"%s\",\"page\":%d,\"pages\":%d,\"per_page\":%d,"
				 "\"focus\":{\"on\":\"%s\",\"name\":\"%s\"},\"fields\":[",
				 kp_tab_names[nv->tab], nv->page, kp_pages(nv->tab, nv->per_page), nv->per_page,
				 nv->on_tabs ? "tab" : "box", nv->on_tabs ? kp_tab_names[nv->at] : f >= 0 ? kp_fields[f].title : "");
	for (i = 0; i < kp_field_count && n < size; ++i)
		n += box_json(buf + n, size - n, i);
	if (n < size)
		n += snprintf(buf + n, size - n, "]");
	if (n < size)
		n += keyboard_json(buf + n, size - n);
	if (n < size)
		n += snprintf(buf + n, size - n, "}");
	return n < size ? n : size - 1;
}

static void status_take(void) {
	static char s[KP_STATUS_MAX];

	kbdhost_status_put(status, sizeof(status), s, status_json(s, sizeof(s)));
}

int kbdplay_status_json(char *buf, int size) {
	return kbdhost_status_get(status, buf, size);
}

// ---- The list ----

// A field's box: the theme's button with the field's text in grey, from its
// left, as much as fits.
static void box(widget *w, s16 x, s16 y, const char *text) {
	widget_layer *l;
	int c, i;

	widget_button(w, x, y, 1, BTN_NORMAL, NULL);
	l = &w->layers[3];
	c = font_get_char_count(FONT_BUTTON_DESEL, text, w->width - 2 * KP_BOX_PAD);
	if (c <= 0)
		return;
	l->gfx_entry_count = c;
	l->gfx_entries = (gfx_queue_entry *) pmalloc(c * sizeof(gfx_queue_entry));
	font_plot_string(&l->gfx_entries[0], c, FONT_BUTTON_DESEL, text, KP_BOX_PAD, w->height / 2, 1,
					 w->width - 2 * KP_BOX_PAD, FA_LEFT, FA_EM_CENTERED);
	for (i = 0; i < c; ++i)
		l->gfx_entries[i].entity.color = KP_TEXT_RGBA;
}

static s16 tabs_y(void) {
	return view_height - KP_BOTTOM - theme_gfx[THEME_BUTTON_TINY]->h;
}

// The page shown: its titles and boxes, the tabs (the one shown in the bold
// font), where it is, and the arrows when there is more than one page.
static void show(void) {
	view *v = kp->v;
	const kp_nav *nv = &kp->nav;
	u16 tw = theme_gfx[THEME_BUTTON_TINY]->w, bw = theme_gfx[THEME_BUTTON]->w;
	s16 bx = (view_width - bw) / 2;
	int i, pages = kp_pages(nv->tab, nv->per_page);
	char label[32];

	for (i = 0; i < KP_TABS; ++i) {
		widget *w = &v->widgets[W_TAB + i];

		widget_free(w);
		widget_button(w, (view_width - KP_TABS * tw - (KP_TABS - 1) * KP_GAP) / 2 + i * (tw + KP_GAP), tabs_y(), 1,
					  BTN_TINY, NULL);
		widget_button_set_caption(w, i == nv->tab ? FONT_BUTTON : FONT_BUTTON_DESEL, _(kp_tab_names[i]));
	}
	widget_free(&v->widgets[W_PAGE]);
	snprintf(label, sizeof(label), _("Page %d of %d"), nv->page + 1, pages);
	widget_label(&v->widgets[W_PAGE], view_width - 24 - 160, 20, 1, label, 160, FA_RIGHT, FA_ASCENDER, FONT_HINT);
	widget_set_flag(&v->widgets[W_PAGE], WF_VISIBLE, pages > 1);
	for (i = 0; i < KP_PAGE_MAX; ++i) {
		s16 y = KP_TOP + i * (KP_TITLE_H + theme_gfx[THEME_BUTTON]->h + KP_ROW_GAP);
		int f = kp_nav_slot_field(nv, i);

		widget_free(&v->widgets[W_TITLE + i]);
		widget_free(&v->widgets[W_BOX + i]);
		if (f < 0)
			continue;
		widget_label(&v->widgets[W_TITLE + i], bx + 4, y, 1, _(kp_fields[f].title), bw - 8, FA_LEFT, FA_ASCENDER,
					 FONT_LABEL);
		box(&v->widgets[W_BOX + i], bx, y + KP_TITLE_H, kp_shown(&kp->texts, f));
	}
	widget_set_flag(&v->widgets[W_PREV], WF_VISIBLE, pages > 1);
	widget_set_flag(&v->widgets[W_NEXT], WF_VISIBLE, pages > 1);
	view_set_focus(v, nv->on_tabs ? W_TAB + nv->at : W_BOX + nv->at);
}

// The focus the pointer gave a box or a tab, to the D-pad's.
static void focus_from_view(void) {
	s8 at = kp->v->focus;

	if (at >= W_BOX && at < W_BOX + kp_nav_boxes(&kp->nav)) {
		kp->nav.on_tabs = false;
		kp->nav.at = at - W_BOX;
	} else if (at >= W_TAB && at < W_TAB + KP_TABS) {
		kp->nav.on_tabs = true;
		kp->nav.at = at - W_TAB;
	}
}

// ---- A field's keyboard ----

// Field f's keyboard until it has gone: OK keeps its text, Cancel (or 1)
// the old one.
static void edit(int f) {
	kbdui *ui = kp->h.app.ui;
	kbdui_setting s = kbdui_app_setting(&kp->h.app, KBDUI_PRESET_DEFAULT);   // the field's preset: kp_setting

	if (kp_setting(&kp->texts, f, &s) != KBDUI_OK || kbdui_app_start(&kp->h.app, &s) != KBDUI_OK)
		return;
	kp->field = f;
	kp->local = controls_local();   // the frame whose A opened it: at the Wii, or the PC's
	kbdhost_feedback(&kp->h);   // its OPEN
	kbdhost_under(&kp->h, true);
	status_take();
	while (kbdui_state(ui) != KBDUI_HIDDEN_AFTER_DISAPPEAR) {
		kbdui_input in;
		u32 bd, bh, bu;

		view_plot(kp->kv, 0, &bd, &bh, &bu);
		kp->local |= controls_local();   // before this frame's status
		loader_signal_threads();
		kbdplay_asked();   // the PC's y while the playground is open: dropped
		if (main_exit_asked() || loader_handshaked()) {
			kp->leaving = true;
			break;
		}
		if (bd & PADS_1)
			kbdui_close(ui, 0);
		kbdhost_input(&in, bd, bh);
		kbdui_update(ui, &in, kbdui_app_ms());
		kbdhost_feedback(&kp->h);   // the update's, and a close's above
		status_take();
	}
	if (kbdui_pressed_ok(ui))
		kp_store(&kp->texts, f, kbdui_text(ui));
	kbdui_memo_get(ui, &kp->h.app.user.memo);   // what the user left, for the next keyboard (saved at the end)
	kbdui_stop(ui);
	kbdhost_under(&kp->h, false);
	kp->field = -1;
}

// ---- The playground ----

// The list until the user goes back.
static void run(void) {
	view *v = kp->v;

	while (!kp->leaving) {
		u32 bd, bh, bu;
		kp_nav was;
		s8 at, focus_was;

		view_plot(v, 0, &bd, &bh, &bu);
		loader_signal_threads();
		kbdplay_asked();   // the PC's y while the playground is open: dropped
		if ((bd & (PADS_B | PADS_1)) || main_exit_asked() || loader_handshaked())
			break;
		focus_from_view();
		was = kp->nav;
		focus_was = v->focus;
		if (bd & PADS_UP)
			kp_nav_step(&kp->nav, KP_UP);
		if (bd & PADS_DOWN)
			kp_nav_step(&kp->nav, KP_DOWN);
		if (bd & PADS_LEFT)
			kp_nav_step(&kp->nav, KP_LEFT);
		if (bd & PADS_RIGHT)
			kp_nav_step(&kp->nav, KP_RIGHT);
		// A presses what has the focus; the arrows are pictures, which take
		// no focus: the pointer's on them.
		if (bd & PADS_A) {
			at = v->focus >= 0 ? v->focus : view_widget_at_ir(v);
			if (at == W_PREV || at == W_NEXT) {
				kp_nav_page(&kp->nav, at == W_NEXT ? 1 : -1);
			} else if (at >= W_TAB && at < W_TAB + KP_TABS) {
				if (at - W_TAB != kp->nav.tab)
					kp_nav_open(&kp->nav, at - W_TAB);
				kp->nav.on_tabs = true;   // still on the tab pressed, as on the Mii playground's
				kp->nav.at = at - W_TAB;
			} else if (at >= W_BOX && at < W_BOX + kp_nav_boxes(&kp->nav)) {
				edit(kp_nav_slot_field(&kp->nav, at - W_BOX));
				show();   // its text, as OK left it
			}
		}
		if (kp->nav.tab != was.tab || kp->nav.page != was.page) {
			show();
			focus_was = -1;   // another page: the same widget holds another field
		} else if (kp->nav.on_tabs != was.on_tabs || kp->nav.at != was.at) {
			view_set_focus(v, kp->nav.on_tabs ? W_TAB + kp->nav.at : W_BOX + kp->nav.at);
		}
		// The pulse of the controller whose D-pad moved the focus, as on HBC's other views.
		if ((bd & PADS_DPAD) && !(bd & PADS_A))
			view_dpad_focused(v, focus_was);
		status_take();
	}
}

bool show_keyboard_playground(const view *sub_view) {
	static const char closed[] = ",\"kbdplay\":{\"open\":false}";
	gfx_entity *al = theme_gfx[THEME_ARROW_LEFT], *ar = theme_gfx[THEME_ARROW_RIGHT];
	s16 ay;
	int per_page;

	kp = calloc(1, sizeof(*kp));
	if (!kp)
		return false;
	kbdhost_load(&kp->h);
	if (!kp->h.app.ui) {
		kbdhost_free(&kp->h);
		free(kp);
		kp = NULL;
		show_message_timed(sub_view, DLGMT_INFO, DLGB_OK,
						   _("The keyboard playground needs the Wii Menu's keyboard on the SD card: "
							 "HOME > HBC > Save Wii Menu art puts it there."), 0, NET_POPUP_TIMEOUT_S);
		return false;
	}
	kp_texts_init(&kp->texts);
	kp->field = -1;
	// As many rows as fit between the top and the tabs.
	per_page = (tabs_y() - KP_GAP - KP_TOP) / (KP_TITLE_H + theme_gfx[THEME_BUTTON]->h + KP_ROW_GAP);
	kp->nav.per_page = per_page < 1 ? 1 : per_page > KP_PAGE_MAX ? KP_PAGE_MAX : per_page;
	kp_nav_open(&kp->nav, KP_TAB_NAMES);

	kp->v = view_new(W_COUNT, NULL, 0, 0, TEX_LAYER_DIALOGS, 0);
	kp->kv = view_new(1, NULL, 0, 0, TEX_LAYER_DIALOGS, 0);
	widget_label(&kp->v->widgets[W_HINT], 24, 20, 1, _("A: edit   B: back"), view_width - 48 - 160, FA_LEFT,
				 FA_ASCENDER, FONT_HINT);
	ay = tabs_y() + (theme_gfx[THEME_BUTTON_TINY]->h - al->h) / 2;
	widget_image(&kp->v->widgets[W_PREV], 16, ay, 1, al, NULL, true, theme_gfx[THEME_ARROW_LEFT_FOCUS]);
	widget_image(&kp->v->widgets[W_NEXT], view_width - 16 - ar->w, ay, 1, ar, NULL, true,
				 theme_gfx[THEME_ARROW_RIGHT_FOCUS]);
	kbdplay_asked();   // a y sent before it opened has done its work
	view_show_logo(false);
	view_show_avatar(false);
	show();
	dialog_fade(kp->v, true);
	status_take();

	run();

	dialog_fade(kp->v, false);
	view_show_logo(true);
	view_show_avatar(true);
	view_free(kp->kv);
	view_free(kp->v);
	kbdhost_free(&kp->h);   // what changed to the card: a word learned, the memo
	kbdplay_asked();   // one sent while it was open ends with it
	// Last: the PC sees it closed once the keyboard's files are on the card.
	kbdhost_status_put(status, sizeof(status), closed, sizeof(closed) - 1);
	free(kp);
	kp = NULL;
	return true;
}
