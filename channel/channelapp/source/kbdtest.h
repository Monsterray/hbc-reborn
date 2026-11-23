#ifndef _KBDTEST_H_
#define _KBDTEST_H_

#include <gctypes.h>

// The keyboard test: HOME > HBC > Keyboard test (kbdtest.c). sdk/kbd's
// core on HBC's own buttons, with the Wii's dictionaries when "Save Wii Menu
// art" saved them. Runs until the user goes back.
void show_keyboard_test(void);

// The PC asks for it (HBCB k, `hbc.py buttons k`); main.c opens it from the
// app list. Asking clears it.
void kbdtest_ask(void);
bool kbdtest_asked(void);

// For HBCS: ,"keyboard":{...}: the text, the candidates, the board.
int kbdtest_status_json(char *buf, int size);

#endif
