// The keyboard playground's fields (kbdplay_fields.h). Plain C: the PC tests
// it (tests/host/test_kbdplay.py).

#include <string.h>

#include "kbdplay_fields.h"

#ifndef N_
#define N_(x) (x)   // as i18n.h: marks the English for the translations
#endif

const char *const kp_tab_names[KP_TABS] = { N_("Names"), N_("Text"), N_("Numbers") };

// The Wii Menu's text fields, one row each: the keyboard config the Menu
// gives the field, and its caller's limits and title text (the keyboard
// research's survey of the Menu's callers). Samples are placeholders. The
// last row of the Names and Text tabs are kbdui's own, not the Menu's: the
// Wii name's keyboard with the refuse_past_limit option, its sample at the
// limit, to compare a key typed mid-text with the Menu's rule (the Wii
// name's own); and a full keyboard with the repeat_typing option, to try
// every key's repeat.
const kp_field kp_fields[] = {
	{ KP_TAB_NAMES, N_("Wii name"), KBDUI_PRESET_BIG, 10, 1, N_("Enter a nickname for your Wii."), "Wii", false,
	  false, false },
	{ KP_TAB_NAMES, N_("Mii name"), KBDUI_PRESET_MII_NAME, 10, 1, NULL, "Mii", false, false, false },
	{ KP_TAB_NAMES, N_("Address Book nickname"), KBDUI_PRESET_BIG_SIGN, 10, 1, N_("Enter a nickname."), "Friend",
	  false, false, false },
	{ KP_TAB_NAMES, N_("Full name refuses keys"), KBDUI_PRESET_BIG, 10, 1, N_("Past 10 letters, a key does nothing."),
	  "Playground", false, false, true },
	{ KP_TAB_TEXT, N_("Message Board letter"), KBDUI_PRESET_LETTER, 256, 16, NULL, "Hello!\nSee you soon.", false,
	  false, false },
	{ KP_TAB_TEXT, N_("Photo letter"), KBDUI_PRESET_PHOTO_LETTER, 256, 16, NULL, "A photo from today.", false, false,
	  false },
	{ KP_TAB_TEXT, N_("E-mail address"), KBDUI_PRESET_ONLY_QWERTY, 99, 5, N_("Enter the mail address."),
	  "name@example.com", false, false, false },
	{ KP_TAB_TEXT, N_("Network name (SSID)"), KBDUI_PRESET_ONLY_QWERTY, 32, 2, N_("Enter your SSID."), "MyNetwork",
	  false, false, false },
	{ KP_TAB_TEXT, N_("Wireless key"), KBDUI_PRESET_ONLY_QWERTY, 64, 4, N_("Enter the key."), NULL, true, false,
	  false },
	{ KP_TAB_TEXT, N_("Proxy server"), KBDUI_PRESET_ONLY_QWERTY, 255, 16, N_("Enter the name of your proxy server."),
	  "proxy.example.com", false, false, false },
	{ KP_TAB_TEXT, N_("Secret answer"), KBDUI_PRESET_NORMAL_SIGN, 32, 2,
	  N_("Enter the answer to your secret question."), NULL, true, false, false },
	{ KP_TAB_TEXT, N_("Every key repeats"), KBDUI_PRESET_DEFAULT, 0, 0, N_("Hold A on a key to repeat it."), NULL,
	  false, true, false },
	{ KP_TAB_NUMBERS, N_("Wii Number"), KBDUI_PRESET_WII_NUMBER, 16, 2, NULL, "1234567890123456", false, false,
	  false },
	{ KP_TAB_NUMBERS, N_("IP address"), KBDUI_PRESET_NUMERIC_DOT_BIG, 15, 1, N_("Enter your IP Address."),
	  "192.168.1.10", false, false, false },
	{ KP_TAB_NUMBERS, N_("Port"), KBDUI_PRESET_NUMERIC, 5, 1, N_("Enter the port number."), "8080", false, false,
	  false },
	{ KP_TAB_NUMBERS, N_("PIN"), KBDUI_PRESET_PIN, 4, 1, N_("Enter your PIN."), NULL, true, false, false },
};
const int kp_field_count = sizeof(kp_fields) / sizeof(kp_fields[0]);

_Static_assert(sizeof(kp_fields) / sizeof(kp_fields[0]) <= KP_FIELDS_MAX, "kp_fields: raise KP_FIELDS_MAX");

static bool field_ok(int f) {
	return f >= 0 && f < kp_field_count;
}

void kp_texts_init(kp_texts *t) {
	int f;

	memset(t, 0, sizeof(*t));
	for (f = 0; f < kp_field_count; ++f)
		kp_store(t, f, kp_fields[f].sample ? kp_fields[f].sample : "");
}

const char *kp_shown(const kp_texts *t, int f) {
	if (!field_ok(f))
		return "";
	return kp_fields[f].secret && t->text[f][0] ? KP_SECRET_SHOWN : t->text[f];
}

int kp_setting(const kp_texts *t, int f, kbdui_setting *s) {
	const kp_field *k;

	if (!field_ok(f))
		return KBDUI_E_UNSUPPORTED;
	k = &kp_fields[f];
	if (kbdui_preset_set(s, k->preset) != KBDUI_OK)
		return KBDUI_E_UNSUPPORTED;
	if (k->limit)
		s->opt.limit = k->limit;
	if (k->rows)
		s->opt.rows = k->rows;
	s->opt.repeat_typing = k->repeat_typing;
	s->opt.refuse_past_limit = k->refuse_past_limit;
	s->hint = k->hint;
	s->initial = k->secret ? "" : t->text[f];
	if (k->secret) {
		// Nothing typed in a secret field is predicted from or taught to this Wii's learned words, whatever
		// the preset says (kbdui's own secret option does the same, but only the PIN has it).
		s->opt.predict = s->opt.dictionary = s->opt.learn = 0;
		s->learned = NULL;
	}
	return KBDUI_OK;
}

kp_focus_shown kp_focus_show(int f, bool local) {
	if (!field_ok(f))
		return KP_FOCUS_NONE;
	if (!kp_fields[f].secret)
		return KP_FOCUS_ALL;
	return local ? KP_FOCUS_NONE : KP_FOCUS_PLACE;
}

void kp_store(kp_texts *t, int f, const char *s) {
	size_t n;

	if (!field_ok(f))
		return;
	n = strlen(s);
	if (n >= KP_TEXT_BYTES) {
		n = KP_TEXT_BYTES - 1;
		while (n && ((unsigned char) s[n] & 0xC0) == 0x80)
			--n;   // s[n], the first byte cut, continues a character: cut before that character
	}
	memcpy(t->text[f], s, n);
	t->text[f][n] = 0;
}

int kp_length(const char *s) {
	int n = 0;

	for (; *s; ++s)
		n += ((unsigned char) *s & 0xC0) != 0x80;
	return n;
}

// ---- Tabs and pages ----

int kp_tab_count(int tab) {
	int f, n = 0;

	for (f = 0; f < kp_field_count; ++f)
		n += kp_fields[f].tab == tab;
	return n;
}

int kp_tab_field(int tab, int i) {
	int f;

	if (i < 0)
		return -1;
	for (f = 0; f < kp_field_count; ++f)
		if (kp_fields[f].tab == tab && !i--)
			return f;
	return -1;
}

int kp_pages(int tab, int per_page) {
	int n = kp_tab_count(tab);

	if (per_page < 1 || n <= per_page)
		return 1;
	return (n + per_page - 1) / per_page;
}

// ---- The focus ----

int kp_nav_slot_field(const kp_nav *n, int slot) {
	if (slot < 0 || slot >= n->per_page)
		return -1;
	return kp_tab_field(n->tab, n->page * n->per_page + slot);
}

int kp_nav_boxes(const kp_nav *n) {
	int left = kp_tab_count(n->tab) - n->page * n->per_page;

	return left < 0 ? 0 : left < n->per_page ? left : n->per_page;
}

int kp_nav_field(const kp_nav *n) {
	return n->on_tabs ? -1 : kp_nav_slot_field(n, n->at);
}

void kp_nav_open(kp_nav *n, int tab) {
	n->tab = tab >= 0 && tab < KP_TABS ? tab : 0;
	n->page = 0;
	n->on_tabs = !kp_nav_boxes(n);
	n->at = n->on_tabs ? n->tab : 0;
}

void kp_nav_page(kp_nav *n, int d) {
	int pages = kp_pages(n->tab, n->per_page), boxes;

	n->page = ((n->page + d) % pages + pages) % pages;
	boxes = kp_nav_boxes(n);
	if (!n->on_tabs && n->at >= boxes)
		n->at = boxes - 1;
}

void kp_nav_step(kp_nav *n, int dir) {
	int boxes = kp_nav_boxes(n);

	if (n->on_tabs) {
		if (dir == KP_LEFT || dir == KP_RIGHT) {
			n->at = (n->at + (dir == KP_RIGHT ? 1 : KP_TABS - 1)) % KP_TABS;
		} else if (boxes) {
			n->on_tabs = false;
			n->at = dir == KP_UP ? boxes - 1 : 0;
		}
		return;
	}
	if (dir == KP_LEFT || dir == KP_RIGHT) {
		kp_nav_page(n, dir == KP_RIGHT ? 1 : -1);
	} else if (dir == KP_UP ? n->at > 0 : n->at < boxes - 1) {
		n->at += dir == KP_UP ? -1 : 1;
	} else {
		n->on_tabs = true;   // off either end of the boxes: the tabs, on the one shown
		n->at = n->tab;
	}
}
