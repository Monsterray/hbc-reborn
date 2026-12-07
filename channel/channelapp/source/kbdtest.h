#ifndef _KBDTEST_H_
#define _KBDTEST_H_

#include <gctypes.h>

// The keyboard test, opened from the PC with HBCB k (kbdtest.c). sdk/kbd's
// core on HBC's own buttons, with the Wii's dictionaries when "Save Wii Menu
// art" saved them. Runs until the user goes back.
void show_keyboard_test(void);

// The PC asks for it (HBCB k, `hbc.py buttons k`); main.c opens it from the
// app list. Asking clears it. Asked while the test is open (the Wii Menu's
// look), it opens the next field: letters, a Wii number, the PIN, a Mii name.
void kbdtest_ask(void);
bool kbdtest_asked(void);

// HBCB s (`hbc.py buttons s`) while the Wii look's keyboard is open: it is
// suspended and hidden (kbdui_suspend), as under an app's dialog, or resumed.
void kbdtest_ask_suspend(void);

// HBCB c (`hbc.py buttons c`) while the Wii look's keyboard is open: the same
// field opens again with its text under the other controls, kbdui's or the
// Wii Menu's (kbdui_setting.controls).
void kbdtest_ask_controls(void);

// For HBCS: ,"keyboard":{...}: the text, the candidates, the board, the type.
int kbdtest_status_json(char *buf, int size);

#endif
