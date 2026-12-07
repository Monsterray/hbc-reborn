#ifndef _KBDHOST_H_
#define _KBDHOST_H_

// sdk/kbdui (the Wii Menu's software keyboard) hosted in HBC: what the
// keyboard test (kbdtest.c) and the keyboard playground (kbdplay.c) share.
// The art, the dictionaries and this Wii's own files from the SD card, the
// keyboard drawn under HBC's view, the Wii Remote as kbdui's input, the
// feedback as HBC's rumble pulse, and the status the network thread reads.

#include <gctypes.h>

#include "../../../sdk/kbdui/kbdui.h"
#include "gfx.h"

typedef struct {
	kbdui_lexicon lex;      // the dictionaries of the console's group (lex.set)
	kbdui_user user;        // this Wii's learned words and memo (kbdui_memo_get after each keyboard)
	kbdui_art art;
	kbdui *ui;              // NULL: the art is not on the card, or a layout did not open
	unsigned fb_count[KBDUI_FB_KINDS];   // the feedback since the load, by kind
	unsigned rumble_asks;   // the pulses that feedback asked for (the console's rumble setting on)
	unsigned rumbles;       // those that went to a controller's motor (it starts the next frame)
	// The keyboard's CPU time (kbdtest's status "cost"): kbdui_update's and kbdui_draw's time base ticks, and how
	// many of each, since the caller zeroed them.
	u64 update_ticks, draw_ticks;
	u32 updates, draws;
	gfx_entity ent;        // the keyboard, drawn under HBC's view (kbdhost_under)
	gfx_queue_entry qe;
} kbdhost;

// This Wii's files (its learned words and memo, named by its console ID),
// the dictionaries, and the art: h->ui is NULL when the art is not there.
// h is zeroed first; it is large (kbdui_user): allocate it.
void kbdhost_load(kbdhost *h);
// The keyboard and its art only (the rest stays): kbdtest's widgets look.
void kbdhost_drop_ui(kbdhost *h);
// What changed to the card (a word learned, the memo), then everything freed.
void kbdhost_free(kbdhost *h);

// The keyboard drawn under HBC's view (true), or no longer (false).
void kbdhost_under(kbdhost *h, bool on);

// This frame's pads (down, held) and the pointer as kbdui's input. 1 is the
// caller's: it closes the keyboard.
void kbdhost_input(kbdui_input *in, u32 down, u32 held);
// The feedback since the last call (after kbdui_start, kbdui_update and
// kbdui_close): counted, and HBC's pulse where the Wii Menu rumbles.
void kbdhost_feedback(kbdhost *h);
u32 kbdhost_now_ms(void);

// Dictionary d's name ("ENAM") when it has a word list on the card, else "".
const char *kbdhost_dict_name(const kbdhost *h, int d);
// The open keyboard's kind for a status: "numeric", "pin" (a secret number
// pad) or "normal" (the text keyboard).
const char *kbdhost_type_name(const kbdhost *h);
// The keyboard's state (kbdui_state) for a status: "appearing" and
// "disappearing" (500 ms each, no input), "visible" (it takes input),
// "hidden_after" (gone, until the caller reads it) or "hidden".
const char *kbdhost_state_name(const kbdhost *h);
// The open keyboard's focus as ,"focus":{"name","x","y","ch"} ("ch", the
// key's character, only with ch), or nothing.
int kbdhost_focus_json(const kbdhost *h, char *buf, int size, bool ch);
// s as a JSON string's contents (quotes, backslashes and controls escaped).
int kbdhost_json_str(char *buf, int size, const char *s);

// A status member the main thread writes once a frame and the network
// thread copies for HBCS, each with interrupts off, so the network thread
// never reads the keyboard while the main thread changes or draws it.
void kbdhost_status_put(char *dst, int dst_size, const char *s, int n);
int kbdhost_status_get(const char *src, char *buf, int size);

#endif
