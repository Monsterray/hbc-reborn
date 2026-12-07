/*
 * ku_config.c - kbdui's bases, options and presets. Public domain.
 *
 * The Wii Menu has 14 keyboard configs (memo::Manager::config*, the 4.3U
 * Menu read with the wii-ipl decomp's symbols; README.md's Presets). Each is
 * one combination of a few independent settings: the text box, the board it
 * opens on, the board switch, the line feed keys, the prediction strip, the
 * dictionary and symbols buttons, the number pad's dot key, the big box's
 * separator bars, word wrap, Right typing a space, and the Cancel caption.
 * kbdui names those settings kbdui_options on two bases (the text keyboard
 * and the number pad), and a preset is the options of one config, or of a
 * field one of the Menu's callers has. A start's options come to a ku_config,
 * which is what the parts read.
 */

#include <string.h>

#include "ku_int.h"

#define PART(p) (1u << KBDUI_PART_##p)
#define BOARD(b) (1u << (b))

/* The toolbar's cancel caption as the US Wii writes it (cLanguageIndependent-
 * String's rows 1 and 9): the toolbar's init sets "Quit" for every config,
 * and only configLetter and configPhotoLetter set "Back". */
#define CANCEL_QUIT "Quit"
#define CANCEL_BACK "Back"

int kbdui_options_effective(const kbdui_options *o, kbdui_options *out) {
	kbdui_options e = *o;

	if ((unsigned) o->base >= KBDUI_BASES || (unsigned) o->box >= KBDUI_BOXES)
		return KBDUI_E_UNSUPPORTED;
	if (e.base == KBDUI_BASE_NUMBER) {
		// The number pad is the phone pad held to digits (doNumericMode): no other board, no Enter, no
		// prediction, nothing it could type with Right.
		e.first = KBD_DIGITS;
		e.board_switch = e.linefeed = e.predict = e.dictionary = e.symbols = e.learn = e.space_by_right = 0;
	} else {
		e.dot = 0;
		if (e.first != KBD_QWERTY && e.first != KBD_PHONE && e.first != KBDUI_FIRST_SAVED)
			e.first = KBD_QWERTY;
		// The saved board is taken only where the user could have left another (the switch).
		if (e.first == KBDUI_FIRST_SAVED && !e.board_switch)
			e.first = KBD_QWERTY;
	}
	if (e.secret)
		e.predict = 0;   // a secret field predicts nothing: no strip, no dictionary, nothing learned
	if (!e.predict)
		e.dictionary = e.learn = 0;
	if (e.box != KBDUI_BOX_BIG)
		e.separators = 0;   // only the big box has them (fs_VK_textBox_b's N_separateBarAll)
	if (e.rows == 1)
		e.wrap = 0;   // the Menu's limitRowNum(1) calls doWordWrap(0)
	if (!e.cancel)
		e.cancel = CANCEL_QUIT;
	e.board_switch = !!e.board_switch;
	e.linefeed = !!e.linefeed;
	e.predict = !!e.predict;
	e.dictionary = !!e.dictionary;
	e.symbols = !!e.symbols;
	e.learn = !!e.learn;
	e.dot = !!e.dot;
	e.separators = !!e.separators;
	e.wrap = !!e.wrap;
	e.space_by_right = !!e.space_by_right;
	e.repeat_typing = !!e.repeat_typing;
	e.refuse_past_limit = !!e.refuse_past_limit;
	e.secret = !!e.secret;
	*out = e;
	return KBDUI_OK;
}

int ku_config_of(const kbdui_options *o, ku_config *c) {
	kbdui_options e;
	int r = kbdui_options_effective(o, &e);

	if (r != KBDUI_OK)
		return r;
	memset(c, 0, sizeof(*c));
	// The box's part: the letters' paper is its own layout (kbdui_start takes the normal box instead when the
	// art lacks it).
	c->parts = PART(BG) | PART(TOOLBAR) |
		(e.box == KBDUI_BOX_BIG ? PART(BIGBOX) : e.box == KBDUI_BOX_LETTER ? PART(LETTER) :
		 e.box == KBDUI_BOX_PHOTO_LETTER ? PART(PHOTO_LETTER) : PART(TEXTBOX));
	if (e.base == KBDUI_BASE_NUMBER) {
		c->parts |= PART(PHONE);
		c->boards = BOARD(KBD_DIGITS);
		c->first = KBD_DIGITS;
		c->digits = 1;
		c->dot = e.dot;
	} else {
		c->parts |= PART(QWERTY) | PART(PHONE);
		c->first_saved = e.first == KBDUI_FIRST_SAVED;
		c->first = c->first_saved ? KBD_QWERTY : (kbd_board) e.first;
		c->boards = BOARD(c->first);
		if (e.board_switch)
			c->boards |= BOARD(KBD_QWERTY) | BOARD(KBD_PHONE);
		if (e.symbols) {
			c->boards |= BOARD(KBD_SYMBOLS);
			c->parts |= PART(SYMBOLS);
		}
		if (e.predict)
			c->parts |= PART(STRIP);
		if (e.dictionary)
			c->parts |= PART(DICT);
		c->board_switch = e.board_switch;
		c->linefeed = e.linefeed;
		c->learn = e.learn;
	}
	c->secret = e.secret;
	c->separators = e.separators;
	c->space_by_right = e.space_by_right;
	c->repeat_typing = e.repeat_typing;
	c->refuse_past_limit = e.refuse_past_limit;
	c->cancel = e.cancel;
	c->rows = e.rows;
	c->wrap = e.wrap && e.box != KBDUI_BOX_BIG;   // the big box's one line fits by the fields' limits
	return KBDUI_OK;
}

/* ---- Presets ---- */

/* The Menu's configs, from the table of every member each sets
 * (big_text_and_configs_2026-11-30.md, section 3, in the keyboard research):
 * after init, configDefault sets QWERTY first and clears Right-types-space,
 * and turns word wrap on for the US and EU; the "without line feed" configs
 * clear the line feed keys, the strip and the dictionary and symbols buttons,
 * and "with sign" sets the symbols button back; "only QWERTY" clears the
 * board switch; "big text" swaps in fs_VK_textBox_b, which every numeric
 * config uses too. Fields of these options the configs do not set are 0.
 * The limits too: only the letters' configs set any (256 / 16); every other
 * field's come from its caller (KeyboardSetting's limit and rows through
 * ipl start), so a preset that mirrors a config leaves them 0 and the field
 * gives its own. kbdui's own presets are for one field each, and carry its. */
#define TEXT .base = KBDUI_BASE_TEXT
#define BOTH_BOARDS .first = KBD_QWERTY, .board_switch = 1
#define PREDICTS .predict = 1, .dictionary = 1, .symbols = 1, .learn = 1, .wrap = 1
#define NUMBER .base = KBDUI_BASE_NUMBER, .box = KBDUI_BOX_BIG

/* The letters: 256 characters in 16 rows (configLetter's own limits), "Back",
 * Right types a space, and the board the user left (reflectSaveData). */
#define LETTER TEXT, .first = KBDUI_FIRST_SAVED, .board_switch = 1, .linefeed = 1, PREDICTS, .space_by_right = 1, \
	.cancel = CANCEL_BACK, .limit = 256, .rows = 16

static const struct {
	const char *name, *menu;
	kbdui_options opt;
} presets[KBDUI_PRESETS] = {
	[KBDUI_PRESET_DEFAULT] = { "default", "DEFAULT", { TEXT, BOTH_BOARDS, .linefeed = 1, PREDICTS } },
	[KBDUI_PRESET_LETTER] = { "letter", "LETTER", { LETTER, .box = KBDUI_BOX_LETTER } },
	[KBDUI_PRESET_PHOTO_LETTER] = { "photo_letter", "PHOTO_LETTER", { LETTER, .box = KBDUI_BOX_PHOTO_LETTER } },
	[KBDUI_PRESET_NUMERIC] = { "numeric", "NUMERIC", { NUMBER } },
	[KBDUI_PRESET_NORMAL] = { "normal", "NORMAL_WITHOUT_LINEFEED", { TEXT, BOTH_BOARDS } },
	[KBDUI_PRESET_NORMAL_SIGN] = { "normal_sign", "NORMAL_WITHOUT_LINEFEED_WITH_SIGN", { TEXT, BOTH_BOARDS, .symbols = 1 } },
	[KBDUI_PRESET_BIG] = { "big", "NORMAL_BIGTEXT_WITHOUT_LINEFEED", { TEXT, BOTH_BOARDS, .box = KBDUI_BOX_BIG } },
	[KBDUI_PRESET_ONLY_QWERTY] = { "only_qwerty", "ONLY_QWERTY_WITHOUT_LINEFEED_AND_SIGN",
		{ TEXT, .first = KBD_QWERTY } },
	[KBDUI_PRESET_ONLY_QWERTY_BIG] = { "only_qwerty_big", "ONLY_QWERTY_BIGTEXT_WITHOUT_LINEFEED_AND_SIGN",
		{ TEXT, .first = KBD_QWERTY, .box = KBDUI_BOX_BIG } },
	[KBDUI_PRESET_NUMERIC_DOT] = { "numeric_dot", "NUMERIC_WITH_DOT", { NUMBER, .dot = 1 } },
	[KBDUI_PRESET_NUMERIC_DOT_BIG] = { "numeric_dot_big", "NUMERIC_BIGTEXT_WITH_DOT", { NUMBER, .dot = 1 } },
	[KBDUI_PRESET_BIG_SIGN] = { "big_sign", "NORMAL_BIGTEXT_WITHOUT_LINEFEED_WITH_SIGN",
		{ TEXT, BOTH_BOARDS, .symbols = 1, .box = KBDUI_BOX_BIG } },
	// The Address Book's Wii Number is the one caller of this config, but its 16 digits in 2 rows are the
	// caller's setting, not the config's: the field gives them, as every other caller does its own.
	[KBDUI_PRESET_WII_NUMBER] = { "wii_number", "NUMERIC_WITH_SEPERATOR", { NUMBER, .separators = 1 } },
	[KBDUI_PRESET_PREDICT] = { "predict", "PREDICT_WITHOUT_LINEFEED", { TEXT, BOTH_BOARDS, PREDICTS } },
	// A Mii's name and its creator's are 10 UTF-16 characters each (sdk/mii's MII_NAME_MAX); which config
	// the Mii Channel picks is not traced, so kbdui's: the symbols, no prediction (the Wii's manual has it
	// in the Message Board only), one line.
	[KBDUI_PRESET_MII_NAME] = { "mii_name", "", { TEXT, BOTH_BOARDS, .symbols = 1, .limit = 10, .rows = 1 } },
	// iplParentalDialog's start: NUMERIC, 4 characters, 1 row, and setSecretInputMode.
	[KBDUI_PRESET_PIN] = { "pin", "", { NUMBER, .secret = 1, .limit = 4, .rows = 1 } },
};

int kbdui_preset_options(kbdui_preset p, kbdui_options *out) {
	if ((unsigned) p >= KBDUI_PRESETS)
		return KBDUI_E_UNSUPPORTED;
	*out = presets[p].opt;
	return KBDUI_OK;
}

int kbdui_preset_set(kbdui_setting *s, kbdui_preset p) {
	return kbdui_preset_options(p, &s->opt);
}

const char *kbdui_preset_name(kbdui_preset p) {
	return (unsigned) p < KBDUI_PRESETS ? presets[p].name : "";
}

const char *kbdui_preset_menu(kbdui_preset p) {
	return (unsigned) p < KBDUI_PRESETS ? presets[p].menu : "";
}
