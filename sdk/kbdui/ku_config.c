/*
 * ku_config.c - kbdui's keyboard types and their configs. Public domain.
 *
 * The Wii Menu has 14 KeyboardType values, each a config of which parts
 * show, the boards, the sign window, line feed, digits only and secret
 * (system_menu_keyboard.md, from the wii-ipl decomp). These are the ones
 * HBC's callers need; more are a row each.
 */

#include "ku_int.h"

#define PART(p) (1u << KBDUI_PART_##p)
#define BOARD(b) (1u << (b))

/* The letter keyboard: every part but the number box, every board but digits. */
#define LETTER_PARTS (PART(BG) | PART(TEXTBOX) | PART(QWERTY) | PART(PHONE) | PART(SYMBOLS) | PART(STRIP) | PART(TOOLBAR) | \
					  PART(DICT))
#define LETTER_BOARDS (BOARD(KBD_QWERTY) | BOARD(KBD_SYMBOLS) | BOARD(KBD_PHONE))

/* The number entry (the Address Book's Wii number, recorded 2026-11-27): the
 * number box fs_VK_textBox_b over the phone pad's digit keys, "Quit" and "OK",
 * no board switch. The parental PIN (iplParentalDialog: NUMERIC, 4
 * characters, 1 row, secret) is the same with the text hidden. */
#define NUMERIC_PARTS (PART(BG) | PART(NUMBOX) | PART(PHONE) | PART(TOOLBAR))

/* The toolbar's cancel button as the US Wii labels it (recording 2026-11-27):
 * "Back" over the letter boards, "Quit" over the number entry. */
#define CANCEL_LETTER "Back"
#define CANCEL_NUMBER "Quit"

/* No appear or disappear animations yet: the keyboard opens and closes at
 * once, as the keyboard test always has (README.md's to-do list). */
static const kbdui_config configs[KBDUI_TYPES] = {
	[KBDUI_LETTER] = { .parts = LETTER_PARTS, .boards = LETTER_BOARDS, .first = KBD_QWERTY, .linefeed = 1,
		.board_switch = 1, .cancel = CANCEL_LETTER },
	[KBDUI_NORMAL_WITHOUT_LINEFEED] = { .parts = LETTER_PARTS, .boards = LETTER_BOARDS, .first = KBD_QWERTY,
		.board_switch = 1, .cancel = CANCEL_LETTER },
	[KBDUI_NUMERIC] = { .parts = NUMERIC_PARTS, .boards = BOARD(KBD_DIGITS), .first = KBD_DIGITS, .digits = 1,
		.rows = 1, .cancel = CANCEL_NUMBER },
	[KBDUI_PIN] = { .parts = NUMERIC_PARTS, .boards = BOARD(KBD_DIGITS), .first = KBD_DIGITS, .digits = 1,
		.secret = 1, .rows = 1, .cancel = CANCEL_NUMBER },
};

const kbdui_config *kbdui_config_of(kbdui_type t) {
	return (int) t >= 0 && t < KBDUI_TYPES ? &configs[t] : NULL;
}
