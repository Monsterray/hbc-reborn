#ifndef _KBDTEST_WIDGETS_H_
#define _KBDTEST_WIDGETS_H_

#include "../../../sdk/kbd/kbd.h"

// The keyboard test's own look (the status's "look": "widgets"): sdk/kbd on
// HBC's buttons, for when the Wii Menu's art is not on the card. k is the
// keyboard it types on (kbd_init'ed by the caller); dict_name and learned
// are shown in its status line. each_frame is called once a frame after the
// input (kbdtest.c takes its status then). Runs until 1, Done or Cancel, or
// HBC is asked to exit.
void kbdtest_widgets_run(kbd *k, const char *dict_name, const kbd_learned *learned, void (*each_frame)(void));

#endif
