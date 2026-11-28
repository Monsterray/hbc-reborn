/*
 * ku_user.c - the user's files (kbdui.h, kbdui_user): the learned words and
 * the memo, kept from one keyboard to the next and written back only when
 * they changed. Plain stdio through sdk/kbd's kbd_file_*. Public domain.
 */

#include <stdlib.h>
#include <string.h>

#include "kbdui.h"

enum { SAVE_IF_CHANGED = 0, SAVE_ALWAYS = 1, SAVE_NEVER = -1 };

/* path into dst (KBD_PATH_MAX): 0 for NULL or a path too long, dst then "". */
static int set_path(char *dst, const char *path) {
	if (!path || strlen(path) >= KBD_PATH_MAX) {
		dst[0] = 0;
		return 0;
	}
	strcpy(dst, path);
	return 1;
}

/* The user's words, else learned_from's. */
static void load_learned(kbdui_user *u, const char *learned_from) {
	char *buf = malloc(KBD_LEARNED_FILE_MAX);
	int part = 0;
	long n = buf ? kbd_file_read(u->learned_path, buf, KBD_LEARNED_FILE_MAX, &part) : KBD_E_IO;

	if (n >= 0) {
		kbd_learned_load(&u->learned, buf, (size_t) n);
		u->learned_save = part ? SAVE_ALWAYS : SAVE_IF_CHANGED;
	} else if (n == KBD_E_NOTFOUND) {
		u->learned_save = SAVE_IF_CHANGED;
		if (learned_from && (n = kbd_file_read(learned_from, buf, KBD_LEARNED_FILE_MAX, NULL)) >= 0) {
			kbd_learned_load(&u->learned, buf, (size_t) n);
			if (u->learned.count)
				u->learned_save = SAVE_ALWAYS;   // to the user's own file, once
		}
	} else {
		u->learned_save = SAVE_NEVER;   // there, but not read: kept as it is
	}
	free(buf);
}

static void load_memo(kbdui_user *u) {
	uint8_t b[KBDUI_MEMO_BYTES];
	int part = 0;
	long n = kbd_file_read(u->memo_path, b, sizeof(b), &part);

	kbdui_memo_unpack(&u->memo, n >= 0 ? b : NULL, n >= 0 ? (size_t) n : 0);   // the defaults for what it cannot read
	u->memo_save = n >= 0 ? (part ? SAVE_ALWAYS : SAVE_IF_CHANGED) : n == KBD_E_NOTFOUND ? SAVE_IF_CHANGED : SAVE_NEVER;
}

void kbdui_user_load(kbdui_user *u, const char *learned_path, const char *memo_path, const char *learned_from) {
	kbd_learned_init(&u->learned);
	kbdui_memo_default(&u->memo);
	u->learned_save = u->memo_save = SAVE_NEVER;
	if (set_path(u->learned_path, learned_path))
		load_learned(u, learned_from);
	if (set_path(u->memo_path, memo_path))
		load_memo(u);
	u->learned_clock = u->learned.clock;
	kbdui_memo_pack(&u->memo, u->memo_loaded);
}

int kbdui_user_save(kbdui_user *u) {
	uint8_t b[KBDUI_MEMO_BYTES];
	int r = KBDUI_OK;

	if (u->learned_save == SAVE_ALWAYS || (u->learned_save == SAVE_IF_CHANGED && u->learned.clock != u->learned_clock)) {
		if (kbd_learned_save_file(&u->learned, u->learned_path) == KBD_OK) {
			u->learned_clock = u->learned.clock;
			u->learned_save = SAVE_IF_CHANGED;
		} else {
			r = KBDUI_E_FILE;
		}
	}
	kbdui_memo_pack(&u->memo, b);
	if (u->memo_save == SAVE_ALWAYS || (u->memo_save == SAVE_IF_CHANGED && memcmp(b, u->memo_loaded, sizeof(b)))) {
		if (kbd_file_write(u->memo_path, b, sizeof(b)) == KBD_OK) {
			memcpy(u->memo_loaded, b, sizeof(b));
			u->memo_save = SAVE_IF_CHANGED;
		} else {
			r = KBDUI_E_FILE;
		}
	}
	return r;
}
