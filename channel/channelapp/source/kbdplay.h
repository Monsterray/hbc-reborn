#ifndef _KBDPLAY_H_
#define _KBDPLAY_H_

#include <gctypes.h>

#include "view.h"

// The keyboard playground: HOME > HBC > Keyboard playground (kbdplay.c).
// The Wii Menu's text fields as a list of boxes; A on one opens the Wii
// Menu's keyboard that field has. Runs until the user goes back; false when
// the keyboard's art is not on the card (a message over sub_view says so).
bool show_keyboard_playground(const view *sub_view);

// The PC asks for it (HBCB y, `hbc.py buttons y`); main.c opens it from the
// app list. Asking clears it; one sent while it is open is dropped.
void kbdplay_ask(void);
bool kbdplay_asked(void);

// For HBCS: ,"kbdplay":{...}: the tab, page and focus, each field's box, and
// the keyboard open.
int kbdplay_status_json(char *buf, int size);

#endif
