/*
 * ku_files.c - kbdui's files from the SD card: the Wii Menu's keyboard art
 * (sofkeybd.ash), the system font, and the dictionaries of the console's
 * region's group, as HBC's "Save Wii Menu art" copies them. libogc. Public
 * domain.
 */

#include <malloc.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <ogcsys.h>

#include "ku_int.h"

/* Limits on what is read: sofkeybd.ash is 1.3 MB unpacked (00000097, US 4.3),
 * wbf1.brfna about 1 MB, an eZiText archive under 1 MB. */
#define MAX_ASH (8 * 1024 * 1024)
#define MAX_ASH_UNPACKED (24 * 1024 * 1024)
#define MAX_FONT (4 * 1024 * 1024)
#define MAX_DICT_ARC (4 * 1024 * 1024)

/* The whole of a file (memalign(32)'d for GX and the caches), or NULL. */
static uint8_t *load(const char *path, size_t max, size_t *size) {
	FILE *f = fopen(path, "rb");
	uint8_t *d = NULL;
	long n;

	if (!f)
		return NULL;
	if (!fseek(f, 0, SEEK_END) && (n = ftell(f)) > 0 && (size_t) n <= max && !fseek(f, 0, SEEK_SET) &&
			(d = memalign(32, (n + 31) & ~31)) && fread(d, 1, n, f) == (size_t) n) {
		*size = n;
	} else {
		free(d);
		d = NULL;
	}
	fclose(f);
	return d;
}

void kbdui_art_free(kbdui_art *a) {
	if (a->font)
		lg_font_free(a->font);
	if (a->font2)
		lg_font_free(a->font2);
	free(a->arc_data);
	free(a->font_data);
	free(a->font2_data);
	memset(a, 0, sizeof(*a));
}

int kbdui_art_load(kbdui_art *a, const char *ash_path, const char *font_path) {
	size_t n, fn;
	uint32_t un = 0;
	uint8_t *raw;

	memset(a, 0, sizeof(*a));
	if (!(raw = load(ash_path, MAX_ASH, &n)))
		return KBDUI_E_FILE;
	if (wf_packed(raw, n, &un) == WF_RAW) {
		a->arc_data = raw;
		un = n;
	} else if (un > 0 && un <= MAX_ASH_UNPACKED && (a->arc_data = memalign(32, (un + 31) & ~31u)) &&
			   wf_unpack(raw, n, a->arc_data, un) > 0) {
		free(raw);
	} else {
		free(raw);
		kbdui_art_free(a);
		return KBDUI_E_FILE;
	}
	DCFlushRange(a->arc_data, (un + 31) & ~31u);   // GX reads the textures in place
	if (wf_u8_open(&a->arc, a->arc_data, un) != WF_OK || !(a->font_data = load(font_path, MAX_FONT, &fn)) ||
			!(a->font = lg_font_load(a->font_data, fn))) {
		kbdui_art_free(a);
		return KBDUI_E_FILE;
	}
	a->caret = ku_font_caret;
	a->advance = ku_font_advance;
	a->caret_ctx = a->font;
	a->aspect = lg_console_aspect();
	return KBDUI_OK;
}

int kbdui_art_load_font2(kbdui_art *a, const char *font_path) {
	size_t fn;
	uint8_t *d = load(font_path, MAX_FONT, &fn);
	lg_font *f = d ? lg_font_load(d, fn) : NULL;

	if (!f) {
		free(d);
		return KBDUI_E_FILE;
	}
	if (a->font2)
		lg_font_free(a->font2);
	free(a->font2_data);
	a->font2 = f;
	a->font2_data = d;
	a->caret_ctx2 = f;
	return KBDUI_OK;
}

void kbdui_lexicon_free(kbdui_lexicon *x) {
	free(x->words_arc);
	free(x->extra_arc);
	memset(x, 0, sizeof(*x));
}

/* The file `name` in a U8 archive already in memory. */
static int in_arc(const uint8_t *d, size_t size, const char *name, const uint8_t **file, uint32_t *n) {
	wf_u8 a;

	return d && wf_u8_open(&a, d, size) == WF_OK && wf_u8_find(&a, name, file, n) == WF_OK;
}

/* The Wii's eZiText sets, one a group: eZTSystem{NA,EU}.arc with a .zsd per
 * language (ku_dicts' file names: ENAM, FRCA, ESSA; ENUK, DE, FREU, ESEU,
 * IT, NL), eZTNintendo{NA,EU}.arc with Nintendo's own words (.znd). The group
 * is the console's region's, as the Menu's dialog shows N_PRDCkey_EU on a
 * European Wii and N_PRDCkey_US elsewhere. */
void kbdui_lexicon_load(kbdui_lexicon *x, const char *dir, const kbd_learned *learned) {
	static const char *const sets[] = { [KBDUI_GROUP_US] = "NA", [KBDUI_GROUP_EU] = "EU" };
	/* The console's language's dictionary in each group (CONF_LANG_*); English where the group has none. */
	static const int8_t by_lang[][2] = {
		[CONF_LANG_ENGLISH] = { KBDUI_DICT_US_ENGLISH, KBDUI_DICT_EU_ENGLISH },
		[CONF_LANG_GERMAN] = { KBDUI_DICT_US_ENGLISH, KBDUI_DICT_EU_GERMAN },
		[CONF_LANG_FRENCH] = { KBDUI_DICT_US_FRENCH, KBDUI_DICT_EU_FRENCH },
		[CONF_LANG_SPANISH] = { KBDUI_DICT_US_SPANISH, KBDUI_DICT_EU_SPANISH },
		[CONF_LANG_ITALIAN] = { KBDUI_DICT_US_ENGLISH, KBDUI_DICT_EU_ITALIAN },
		[CONF_LANG_DUTCH] = { KBDUI_DICT_US_ENGLISH, KBDUI_DICT_EU_DUTCH },
	};
	kbdui_group g = CONF_GetRegion() == CONF_REGION_EU ? KBDUI_GROUP_EU : KBDUI_GROUP_US;
	s32 lang = CONF_GetLanguage();
	size_t words_size = 0, extra_size = 0;
	char path[160];
	int d;

	memset(x, 0, sizeof(*x));
	x->set.group = g;
	// A language with no row (Japanese, Chinese, Korean) has zeros there: not of the EU group, and English in the US one.
	x->set.first = lang >= 0 && lang < (s32) (sizeof(by_lang) / sizeof(by_lang[0])) ? by_lang[lang][g] : -1;
	if (x->set.first < 0 || ku_dicts[x->set.first].group != g)
		x->set.first = by_lang[CONF_LANG_ENGLISH][g];
	snprintf(path, sizeof(path), "%s/eZTSystem%s.arc", dir, sets[g]);
	x->words_arc = load(path, MAX_DICT_ARC, &words_size);
	snprintf(path, sizeof(path), "%s/eZTNintendo%s.arc", dir, sets[g]);
	x->extra_arc = load(path, MAX_DICT_ARC, &extra_size);
	for (d = 0; d < KBDUI_DICTS; ++d) {
		kbd_lexicon *lx = &x->lex[d];
		const uint8_t *file;
		uint32_t n;
		char name[32];

		if (ku_dicts[d].group != g)
			continue;
		lx->learned = learned;
		x->set.lex[d] = lx;
		snprintf(name, sizeof(name), "eZTSystem%s.zsd", ku_dicts[d].file);
		if (in_arc(x->words_arc, words_size, name, &file, &n) && kbd_dict_open(&x->dict[d], file, n) == KBD_OK)
			lx->dict = &x->dict[d];
		snprintf(name, sizeof(name), "eZTNintendo%s.znd", ku_dicts[d].file);
		if (in_arc(x->extra_arc, extra_size, name, &file, &n) && kbd_words_open(&x->extra[d], file, n) == KBD_OK) {
			lx->extra[0] = &x->extra[d];
			lx->extras = 1;
		}
	}
}
