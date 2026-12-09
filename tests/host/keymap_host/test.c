// Host test for channel/channelapp/source/keymap.c: for each stdin line of keys
// (USB usage codes in hex, space-separated; an empty line is no key), prints
// the buttons they give, as hex.
// usage: printf '28 2c\n\n52\n' | test   (Enter and Space, nothing, Up)

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../../../channel/channelapp/source/keymap.c"

int main (void) {
	char line[1024];

	while (fgets (line, sizeof line, stdin)) {
		u8 keys[KEYMAP_BYTES] = { 0 };
		char *t;

		for (t = strtok (line, " \r\n"); t; t = strtok (NULL, " \r\n"))
			KEYMAP_SET (keys, (u8) strtoul (t, NULL, 16));
		printf ("%04x\n", (unsigned) keymap_buttons (keys));
	}
	return 0;
}
