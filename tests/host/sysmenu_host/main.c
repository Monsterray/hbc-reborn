/* sdk/hbc_agent/sysmenu.c's pure parts on a PC, for tests/host/test_sysmenu.py.
 *
 *   sysmenu_host leave N       the word hbc_leave() leaves for hbc_leave_to N, as hex
 *   sysmenu_host store HEX     both addresses' bytes after storing the word HEX in a
 *                              zeroed 24 MiB MEM1 image: "ADDR: b b b b" lines
 *   sysmenu_host reads HEX     what Priiloader's CheckMagicWords() decides for a
 *                              MEM1 image holding the word at address 1 and, second,
 *                              at address 2 only: "daco|pune|abra|none" twice
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "sysmenu.h"

#define MEM1_SIZE (24u * 1024u * 1024u)

/* priiloader-reborn src/priiloader/source/main.cpp CheckMagicWords(): the
   value read as a big-endian 32-bit word at 0x8132fffb, then at 0x817feff0. */
static const char *check(const unsigned char *mem1)
{
	static const unsigned addrs[2] = { HBC_PRII_ADDR_1, HBC_PRII_ADDR_2 };
	int i;

	for (i = 0; i < 2; ++i) {
		const unsigned char *p = mem1 + (addrs[i] - 0x80000000u);
		unsigned v = (unsigned) p[0] << 24 | (unsigned) p[1] << 16 | (unsigned) p[2] << 8 | p[3];

		if (v == 0x4461636f)
			return "daco";
		if (v == 0x50756e65)
			return "pune";
		if (v == 0x41627261)
			return "abra";
	}
	return "none";
}

int main(int argc, char **argv)
{
	unsigned char *mem1 = calloc(1, MEM1_SIZE);
	unsigned word;
	int i;

	if (argc < 3 || !mem1)
		return 2;
	word = (unsigned) strtoul(argv[2], NULL, 16);
	if (!strcmp(argv[1], "leave")) {
		printf("%08x\n", (unsigned) hbc_leave_word((hbc_leave_to) atoi(argv[2])));
	} else if (!strcmp(argv[1], "store")) {
		static const unsigned addrs[2] = { HBC_PRII_ADDR_1, HBC_PRII_ADDR_2 };
		unsigned long nonzero = 0;
		unsigned long k;

		hbc_priiloader_word_store(mem1, (hbc_priiloader_word) word);
		for (i = 0; i < 2; ++i) {
			const unsigned char *p = mem1 + (addrs[i] - 0x80000000u);

			printf("%08x: %02x %02x %02x %02x\n", addrs[i], p[0], p[1], p[2], p[3]);
		}
		for (k = 0; k < MEM1_SIZE; ++k)
			nonzero += mem1[k] != 0;
		printf("nonzero %lu\n", nonzero);
	} else if (!strcmp(argv[1], "reads")) {
		hbc_priiloader_word_store(mem1, (hbc_priiloader_word) word);
		printf("%s\n", check(mem1));
		/* a word at the second address only is still found */
		memset(mem1 + (HBC_PRII_ADDR_1 - 0x80000000u), 0, 4);
		printf("%s\n", check(mem1));
	} else {
		return 2;
	}
	free(mem1);
	return 0;
}
