/*
 * ku_memo.c - kbdui's memo: the user's keyboard settings kept from one
 * keyboard to the next, after the Wii Menu's MemoSetting (tiSaveData.h: the
 * dictionary, prediction on or off, the sign page, the input modes; saved by
 * ipl::keyboard::Manager::doSave at OK and at Cancel). kbdui reads and
 * writes no file: the app stores the bytes. Public domain.
 */

#include <string.h>

#include "ku_int.h"

/* The byte format's revision (byte 0). A newer revision is not read: its
 * fields may mean something else. */
#define MEMO_REVISION 1
#define DICT_NONE 0xFF

void kbdui_memo_default(kbdui_memo *m) {
	m->dictionary = KBDUI_DICT_DEFAULT;
	m->predict = 1;
	m->page = 0;
	m->board = KBD_QWERTY;
	m->mode = KBD_MODE_INITIAL;
}

/* Each value checked, the default's in place of one out of range: 1 when
 * all were good. */
static int checked(kbdui_memo *m) {
	kbdui_memo d;
	int ok = 1;

	kbdui_memo_default(&d);
	if (m->dictionary != KBDUI_DICT_DEFAULT && (m->dictionary < 0 || m->dictionary >= KBDUI_DICTS)) {
		m->dictionary = d.dictionary;
		ok = 0;
	}
	if (m->predict != 0 && m->predict != 1) {
		m->predict = d.predict;
		ok = 0;
	}
	if (m->page < 0 || m->page >= KBD_SYMBOL_PAGES) {
		m->page = d.page;
		ok = 0;
	}
	if (m->board != KBD_QWERTY && m->board != KBD_PHONE) {
		m->board = d.board;
		ok = 0;
	}
	if (m->mode < 0 || m->mode >= KBD_MODES) {
		m->mode = d.mode;
		ok = 0;
	}
	return ok;
}

void kbdui_memo_pack(const kbdui_memo *m, uint8_t out[KBDUI_MEMO_BYTES]) {
	kbdui_memo c = *m;

	checked(&c);
	memset(out, 0, KBDUI_MEMO_BYTES);
	out[0] = MEMO_REVISION;
	out[1] = c.dictionary == KBDUI_DICT_DEFAULT ? DICT_NONE : (uint8_t) c.dictionary;
	out[2] = (uint8_t) c.predict;
	out[3] = (uint8_t) c.page;
	out[4] = (uint8_t) c.board;
	out[5] = (uint8_t) c.mode;
}

int kbdui_memo_unpack(kbdui_memo *m, const uint8_t *in, size_t n) {
	kbdui_memo_default(m);
	if (!in || n < KBDUI_MEMO_BYTES || in[0] != MEMO_REVISION)
		return -1;
	m->dictionary = in[1] == DICT_NONE ? KBDUI_DICT_DEFAULT : in[1];
	m->predict = in[2];
	m->page = in[3];
	m->board = (kbd_board) in[4];
	m->mode = in[5];
	return checked(m) && !in[6] && !in[7] ? 0 : -1;
}

void ku_memo_start(kbdui *ui, const kbdui_memo *given) {
	if (given) {
		ui->memo = *given;
		checked(&ui->memo);
	} else {
		kbdui_memo_default(&ui->memo);
	}
}

int ku_memo_predicts(const kbdui *ui) {
	return ui->words && ui->k.lex && ui->k.lex->dict;
}

/* The Menu's doSave, at OK and at Cancel: what this field let the user
 * change. The dictionary only when the user picked another in the dialog: a
 * memo on the console's (KBDUI_DICT_DEFAULT) follows the console, and one on
 * a dictionary without a word list here keeps it for a keyboard that has one. */
void ku_memo_take(kbdui *ui) {
	const kbdui_config *c = ui->cfg;

	if ((c->parts & (1u << KBDUI_PART_DICT)) && ui->dict.cur >= 0 && ui->dict.cur != ui->dict.at_start)
		ui->memo.dictionary = ui->dict.cur;
	if (ku_memo_predicts(ui))
		ui->memo.predict = ui->k.predict != 0;
	if (c->boards & (1u << KBD_SYMBOLS))
		ui->memo.page = ui->k.page;
	if (c->board_switch && (ui->under == KBD_QWERTY || ui->under == KBD_PHONE))
		ui->memo.board = ui->under;
	if (c->boards & (1u << KBD_PHONE))
		ui->memo.mode = ui->k.mode;
}

void kbdui_memo_get(const kbdui *ui, kbdui_memo *out) {
	*out = ui->memo;
}
