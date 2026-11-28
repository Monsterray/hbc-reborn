/*
 * ku_config.c - kbdui's keyboard types and their configs. Public domain.
 *
 * The Wii Menu has 14 KeyboardType values, each a config of which parts
 * show, the boards, the sign window, line feed, digits only and secret
 * (system_menu_keyboard.md, from the wii-ipl decomp). These are the ones
 * HBC's callers need; more are a row each. A field narrows its type's config
 * with its own boards and rules (ku_config_narrow), and the presets name the
 * rules of the fields the Menu's own callers have.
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
	// Right types a space at the end of a letter only (Base::init and configLetter set mbRightWithSpace;
	// configNormalWithoutLineFeed, configNumeric and the rest clear it).
	[KBDUI_LETTER] = { .parts = LETTER_PARTS, .boards = LETTER_BOARDS, .first = KBD_QWERTY, .linefeed = 1,
		.board_switch = 1, .space_by_right = 1, .cancel = CANCEL_LETTER },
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

void ku_config_narrow(kbdui_config *out, const kbdui_config *c, const kbdui_setting *s) {
	static const kbd_board order[] = { KBD_QWERTY, KBD_PHONE, KBD_DIGITS, KBD_SYMBOLS };
	uint32_t letter = BOARD(KBD_QWERTY) | BOARD(KBD_PHONE);
	size_t i;

	*out = *c;
	// A field narrows its type's boards, never widens them; one that would leave none keeps the type's.
	if (s->boards && (c->boards & s->boards))
		out->boards = c->boards & s->boards;
	if (!(out->boards & BOARD(out->first)))
		for (i = 0; i < sizeof(order) / sizeof(order[0]); ++i)
			if (out->boards & BOARD(order[i])) {
				out->first = order[i];
				break;
			}
	out->board_switch = c->board_switch && (out->boards & letter) == letter;
	if (s->rules & KBDUI_RULE_SECRET)
		out->secret = 1;
	// A secret field predicts nothing either: no strip, no dictionary to pick.
	if ((s->rules & KBDUI_RULE_NO_PREDICT) || out->secret)
		out->parts &= ~(PART(STRIP) | PART(DICT));
}

/* ---- Presets ---- */

/* Where each comes from:
 * - MII_NAME: a Mii's name and its creator's are 10 UTF-16 characters each
 *   (WiiBrew's Mii data; sdk/mii's MII_NAME_MAX), and the Wii's manual has
 *   predictive text in the Message Board only. kbdui's limit counts code
 *   points, so a name outside the BMP would take two of the Mii's ten.
 * - WII_NUMBER: the Address Book's 16 digits (recorded 2026-11-27).
 * - PIN: iplParentalDialog's start: NUMERIC, 4 characters, 1 row, secret. */
static const struct {
	const char *name;
	kbdui_type type;
	unsigned limit, rows;
	uint32_t rules;
} presets[KBDUI_PRESETS] = {
	[KBDUI_PRESET_TEXT] = { "text", KBDUI_NORMAL_WITHOUT_LINEFEED, 0, 0, 0 },
	[KBDUI_PRESET_MII_NAME] = { "mii_name", KBDUI_NORMAL_WITHOUT_LINEFEED, 10, 1, KBDUI_RULE_NO_PREDICT },
	[KBDUI_PRESET_WII_NUMBER] = { "wii_number", KBDUI_NUMERIC, 16, 1, 0 },
	[KBDUI_PRESET_PIN] = { "pin", KBDUI_PIN, 4, 1, 0 },
};

int kbdui_preset_set(kbdui_setting *s, kbdui_preset p) {
	if ((int) p < 0 || p >= KBDUI_PRESETS)
		return -1;
	s->type = presets[p].type;
	s->limit = presets[p].limit;
	s->rows = presets[p].rows;
	s->boards = 0;
	s->rules = presets[p].rules;
	return 0;
}

const char *kbdui_preset_name(kbdui_preset p) {
	return (int) p >= 0 && p < KBDUI_PRESETS ? presets[p].name : "";
}
