#ifndef _KBDPLAY_FIELDS_H_
#define _KBDPLAY_FIELDS_H_

// The keyboard playground's fields (kbdplay.c): the table, what each box
// shows, the keyboard each opens, and the tabs' pages and the D-pad's moves
// between the boxes and the tabs. Plain C (no libogc): the PC tests it
// (tests/host/test_kbdplay.py).

#include <stdbool.h>

#include "../../../sdk/kbdui/kbdui.h"

enum { KP_TAB_NAMES, KP_TAB_TEXT, KP_TAB_NUMBERS, KP_TABS };

// One text box of the playground and the keyboard it opens: one row of
// kp_fields. Its title, hint and sample are English (N_: translated where
// they are drawn).
typedef struct {
	int tab;                // KP_TAB_*
	const char *title;      // over its box
	kbdui_preset preset;    // the keyboard: one of the Wii Menu's configs, or a caller's
	unsigned limit, rows;   // the field's own limits, as the Menu's callers give them; 0: the preset's (if any)
	const char *hint;       // in the keyboard's box while the text is empty (never in the playground's box); NULL: none
	const char *sample;     // the text it starts with; NULL: empty
	// The box shows KP_SECRET_SHOWN once the field holds text, and the
	// keyboard opens empty, as Wii Settings shows a wireless key. Only the
	// preset's own secret option masks the text inside the keyboard (the PIN).
	// Nothing is predicted or learned (kp_setting), and the status keeps its
	// text and focus to itself (kbdplay.c, kp_focus_show).
	bool secret;
	// kbdui's repeat_typing option (ours, not the Menu's): A held repeats
	// every key that types, not only Backspace and Space.
	bool repeat_typing;
	// kbdui's refuse_past_limit option (ours, not the Menu's): a key typed
	// into a full field is refused, where the Menu's rule puts it in and
	// cuts the text's last character.
	bool refuse_past_limit;
} kp_field;

#define KP_FIELDS_MAX 32
#define KP_SECRET_SHOWN "****"
// A field's text: as much as a keyboard holds (sdk/kbdui's KU_TEXT_BYTES).
#define KP_TEXT_BYTES 512

extern const kp_field kp_fields[];
extern const int kp_field_count;
extern const char *const kp_tab_names[KP_TABS];

// Each field's text, as the playground keeps it while it is open.
typedef struct {
	char text[KP_FIELDS_MAX][KP_TEXT_BYTES];
} kp_texts;

// Every field's sample.
void kp_texts_init(kp_texts *t);
// What field f's box shows: its text, or KP_SECRET_SHOWN for a secret
// field that holds text.
const char *kp_shown(const kp_texts *t, int f);
// The keyboard's setting for field f: the preset, the field's limits, its
// hint, and its text to start from ("" for a secret field). The word
// sources (dicts, memo, learned) and the controls are the caller's, but a
// secret field turns prediction and learning off and drops s->learned, so
// nothing typed there reaches this Wii's learned words.
// KBDUI_OK, or KBDUI_E_UNSUPPORTED for a field or preset out of range.
int kp_setting(const kp_texts *t, int f, kbdui_setting *s);

// What the status may say of the focus on field f's open keyboard. A
// secret field's focus would spell its text key by key to any PC that reads
// HBCS while someone types (the key pane, its place and its character as
// each is pressed), so it says no character ever, and the key and its place
// (KP_FOCUS_PLACE) only while the PC alone has driven the keyboard: no
// button of a Wii Remote, GameCube pad or USB keyboard and no pointer on
// the screen since it opened (local false). That PC typed the text itself;
// a bench test steers by it. Once anything local was used: nothing
// (KP_FOCUS_NONE), for the rest of that keyboard. A field out of range: nothing.
typedef enum { KP_FOCUS_ALL, KP_FOCUS_PLACE, KP_FOCUS_NONE } kp_focus_shown;
kp_focus_shown kp_focus_show(int f, bool local);
// The keyboard's OK: field f's text becomes s (cut to fit, at a character).
void kp_store(kp_texts *t, int f, const char *s);
// UTF-8 code points in s.
int kp_length(const char *s);

// The tabs' fields, in the table's order.
int kp_tab_count(int tab);
// The i-th field of the tab, -1 past its end.
int kp_tab_field(int tab, int i);
// The tab's pages of per_page boxes, at least 1.
int kp_pages(int tab, int per_page);

// Where the playground is: the tab and page shown, and the focus, on a box
// of the page (slot 0 .. per_page - 1) or on a tab.
typedef struct {
	int tab, page, per_page;
	bool on_tabs;
	int at;                 // the box's slot on the page, or the tab
} kp_nav;

enum { KP_UP, KP_DOWN, KP_LEFT, KP_RIGHT };

// The tab shown from its first page, the focus on its first box.
void kp_nav_open(kp_nav *n, int tab);
// The page d away (wrapping); a focused box stays in its slot, or goes to
// the new page's last.
void kp_nav_page(kp_nav *n, int d);
// The D-pad: Up and Down go along the boxes and the tabs under them, round
// and round; Left and Right turn the page on a box, and go to the tab beside
// on the tabs (A opens it).
void kp_nav_step(kp_nav *n, int dir);
// The boxes on the page shown.
int kp_nav_boxes(const kp_nav *n);
// The field the focus is on, -1 on a tab.
int kp_nav_field(const kp_nav *n);
// The field in a slot of the page shown, -1 for an empty slot.
int kp_nav_slot_field(const kp_nav *n, int slot);

#endif
