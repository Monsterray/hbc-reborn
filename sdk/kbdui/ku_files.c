/*
 * ku_files.c - kbdui's files from the SD card: the Wii Menu's keyboard art
 * (sofkeybd.ash), the system font, and the dictionary of the console's
 * language, as HBC's "Save Wii Menu art" copies them. libogc. Public domain.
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
	free(a->arc_data);
	free(a->font_data);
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
	a->caret_ctx = a->font;
	return KBDUI_OK;
}

/* The file `name` in the U8 archive dir/arc: the archive (kept while the file
 * is used) and where the file is in it. */
static uint8_t *from_arc(const char *dir, const char *arc, const char *name, const uint8_t **file, size_t *file_size) {
	char path[160];
	size_t size;
	uint32_t n;
	wf_u8 a;
	uint8_t *d;

	snprintf(path, sizeof(path), "%s/%s", dir, arc);
	if (!(d = load(path, MAX_DICT_ARC, &size)))
		return NULL;
	if (wf_u8_open(&a, d, size) != WF_OK || wf_u8_find(&a, name, file, &n) != WF_OK) {
		free(d);
		return NULL;
	}
	*file_size = n;
	return d;
}

void kbdui_lexicon_free(kbdui_lexicon *x) {
	free(x->words_arc);
	free(x->extra_arc);
	memset(x, 0, sizeof(*x));
}

/* The Wii's eZiText sets: eZTSystem{NA,EU}.arc with one .zsd per language,
 * eZTNintendo{NA,EU}.arc with Nintendo's own words (.znd). English is ENAM
 * in the NA set, ENUK in the EU one; German, Italian and Dutch are EU only. */
void kbdui_lexicon_load(kbdui_lexicon *x, const char *dir) {
	static const char *const names[][2] = {
		[CONF_LANG_ENGLISH] = { "ENAM", "ENUK" }, [CONF_LANG_GERMAN] = { NULL, "DE" },
		[CONF_LANG_FRENCH] = { "FRCA", "FREU" }, [CONF_LANG_SPANISH] = { "ESSA", "ESEU" },
		[CONF_LANG_ITALIAN] = { NULL, "IT" }, [CONF_LANG_DUTCH] = { NULL, "NL" },
	};
	static const char *const sets[2] = { "NA", "EU" };
	s32 lang = CONF_GetLanguage();
	int first = CONF_GetRegion() == CONF_REGION_EU, i;

	memset(x, 0, sizeof(*x));
	if (lang < 0 || lang >= (s32) (sizeof(names) / sizeof(names[0])) || (!names[lang][0] && !names[lang][1]))
		lang = CONF_LANG_ENGLISH;
	for (i = 0; i < 2 && !x->words_arc; ++i) {
		int set = (first + i) % 2;
		const char *lng = names[lang][set];
		char arc[32], name[32];
		const uint8_t *file;
		size_t size;

		if (!lng)
			continue;
		snprintf(arc, sizeof(arc), "eZTSystem%s.arc", sets[set]);
		snprintf(name, sizeof(name), "eZTSystem%s.zsd", lng);
		x->words_arc = from_arc(dir, arc, name, &file, &size);
		if (x->words_arc && kbd_dict_open(&x->dict, file, size) != KBD_OK) {
			free(x->words_arc);
			x->words_arc = NULL;
		}
		if (!x->words_arc)
			continue;
		snprintf(x->name, sizeof(x->name), "%s", lng);
		x->lex.dict = &x->dict;
		// Nintendo's own words, from the same set.
		snprintf(arc, sizeof(arc), "eZTNintendo%s.arc", sets[set]);
		snprintf(name, sizeof(name), "eZTNintendo%s.znd", lng);
		x->extra_arc = from_arc(dir, arc, name, &file, &size);
		if (x->extra_arc && kbd_words_open(&x->extra, file, size) == KBD_OK) {
			x->lex.extra[0] = &x->extra;
			x->lex.extras = 1;
		}
	}
}
