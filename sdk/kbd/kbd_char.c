/*
 * kbd_char.c - UTF-8, case and the US phone keys (kbd.h). Public domain.
 *
 * Case and accents cover Latin-1 and Latin Extended-A, the letters of the
 * Wii's European dictionaries; other characters pass through unchanged.
 */

#include "kbd.h"

int kbd_utf8_get(const char *sv, size_t n, uint32_t *cp) {
	const uint8_t *s = (const uint8_t *) sv;

	if (!n)
		return 0;
	if (s[0] < 0x80) {
		*cp = s[0];
		return 1;
	}
	if ((s[0] & 0xE0) == 0xC0 && n >= 2 && (s[1] & 0xC0) == 0x80) {
		*cp = (uint32_t) (s[0] & 0x1F) << 6 | (s[1] & 0x3F);
		return *cp >= 0x80 ? 2 : 0;
	}
	if ((s[0] & 0xF0) == 0xE0 && n >= 3 && (s[1] & 0xC0) == 0x80 && (s[2] & 0xC0) == 0x80) {
		*cp = (uint32_t) (s[0] & 0x0F) << 12 | (uint32_t) (s[1] & 0x3F) << 6 | (s[2] & 0x3F);
		return *cp >= 0x800 && (*cp < 0xD800 || *cp > 0xDFFF) ? 3 : 0;
	}
	if ((s[0] & 0xF8) == 0xF0 && n >= 4 && (s[1] & 0xC0) == 0x80 && (s[2] & 0xC0) == 0x80 &&
			(s[3] & 0xC0) == 0x80) {
		*cp = (uint32_t) (s[0] & 0x07) << 18 | (uint32_t) (s[1] & 0x3F) << 12 |
		      (uint32_t) (s[2] & 0x3F) << 6 | (s[3] & 0x3F);
		return *cp >= 0x10000 && *cp <= 0x10FFFF ? 4 : 0;
	}
	return 0;
}

int kbd_utf8_put(uint32_t cp, char *out) {
	uint8_t *o = (uint8_t *) out;

	if (cp < 0x80) {
		o[0] = (uint8_t) cp;
		return 1;
	}
	if (cp < 0x800) {
		o[0] = (uint8_t) (0xC0 | cp >> 6);
		o[1] = (uint8_t) (0x80 | (cp & 0x3F));
		return 2;
	}
	if (cp >= 0xD800 && cp <= 0xDFFF)
		return 0;
	if (cp <= 0xFFFF) {
		o[0] = (uint8_t) (0xE0 | cp >> 12);
		o[1] = (uint8_t) (0x80 | (cp >> 6 & 0x3F));
		o[2] = (uint8_t) (0x80 | (cp & 0x3F));
		return 3;
	}
	if (cp <= 0x10FFFF) {
		o[0] = (uint8_t) (0xF0 | cp >> 18);
		o[1] = (uint8_t) (0x80 | (cp >> 12 & 0x3F));
		o[2] = (uint8_t) (0x80 | (cp >> 6 & 0x3F));
		o[3] = (uint8_t) (0x80 | (cp & 0x3F));
		return 4;
	}
	return 0;
}

/* Latin Extended-A comes in upper/lower pairs: upper even from U+0100 to
 * U+0137 and from U+014A to U+0177, upper odd from U+0139 to U+0148 and from
 * U+0179 to U+017E. */
static int ext_a_upper_even(uint32_t cp) {
	return (cp >= 0x100 && cp <= 0x137) || (cp >= 0x14A && cp <= 0x177);
}

static int ext_a_upper_odd(uint32_t cp) {
	return (cp >= 0x139 && cp <= 0x148) || (cp >= 0x179 && cp <= 0x17E);
}

uint32_t kbd_lower(uint32_t cp) {
	if ((cp >= 'A' && cp <= 'Z') || (cp >= 0xC0 && cp <= 0xDE && cp != 0xD7))
		return cp + 0x20;
	if (cp == 0x178)
		return 0xFF;
	if (cp == 0x130)                     /* İ */
		return 'i';
	if ((ext_a_upper_even(cp) && !(cp & 1)) || (ext_a_upper_odd(cp) && (cp & 1)))
		return cp + 1;
	return cp;
}

uint32_t kbd_upper(uint32_t cp) {
	if ((cp >= 'a' && cp <= 'z') || (cp >= 0xE0 && cp <= 0xFE && cp != 0xF7))
		return cp - 0x20;
	if (cp == 0xFF)
		return 0x178;
	if (cp == 0x131)                     /* ı */
		return 'I';
	if ((ext_a_upper_even(cp - 1) && (cp & 1)) || (ext_a_upper_odd(cp - 1) && !(cp & 1)))
		return cp - 1;
	return cp;
}

/* The base letter of each accented letter; '.' where there is none (æ, ß,
 * þ, ĳ, ŋ, œ fold to their own lower case). */
static const char latin1[] =        /* U+00C0 to U+00FF, lower case */
	"aaaaaa.ceeeeiiii" "dnooooo.ouuuuy.." "aaaaaa.ceeeeiiii" "dnooooo.ouuuuy.y";
static const char latin_ext_a[] =   /* U+0100 to U+017F */
	"aaaaaaccccccccdd" "ddeeeeeeeeeegggg" "gggghhhhiiiiiiii" "ii..jjkkklllllll"
	"lllnnnnnnn..oooo" "oo..rrrrrrssssss" "ssttttttuuuuuuuu" "uuuuwwyyyzzzzzzs";

typedef char latin1_is_64[sizeof(latin1) == 64 + 1 ? 1 : -1];
typedef char latin_ext_a_is_128[sizeof(latin_ext_a) == 128 + 1 ? 1 : -1];

uint32_t kbd_fold(uint32_t cp) {
	char base = 0;

	if (cp >= 0xC0 && cp <= 0xFF)
		base = latin1[cp - 0xC0];
	else if (cp >= 0x100 && cp <= 0x17F)
		base = latin_ext_a[cp - 0x100];
	if (base && base != '.')
		return (uint32_t) base;
	if (cp == 0x2019)                    /* ’ types as ' */
		return '\'';
	return kbd_lower(cp);
}

int kbd_is_word_char(uint32_t cp) {
	if (cp < 0x80)
		return (cp >= 'a' && cp <= 'z') || (cp >= 'A' && cp <= 'Z') || (cp >= '0' && cp <= '9') ||
		       cp == '\'' || cp == '-';
	if (cp == 0xD7 || cp == 0xF7)        /* × ÷ */
		return 0;
	if (cp == 0x2019)
		return 1;
	return cp >= 0xC0 && !(cp >= 0x2000 && cp <= 0x2BFF) && !(cp >= 0x3000 && cp <= 0x303F) &&
	       !(cp >= 0xE000 && cp <= 0xF8FF);
}

int kbd_us_key(uint32_t cp) {
	static const char keys[] = "22233344455566677778889999";
	uint32_t f = kbd_fold(cp);

	if (f >= 'a' && f <= 'z')
		return keys[f - 'a'] - '0';
	if (f >= '0' && f <= '9')
		return (int) (f - '0');
	if (f == ' ')
		return 0;
	if (f > ' ' && f < 0x7F)
		return 1;
	return KBD_NO_KEY;
}
