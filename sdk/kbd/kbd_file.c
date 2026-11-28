/*
 * kbd_file.c - a small file saved so a power cut cannot lose it (kbd.h).
 * Public domain.
 *
 * A save writes the whole file to "<path>.part", then puts it in place. A
 * cut before the second step leaves the old file, a cut after it the new
 * one; a cut between the two leaves only the .part, so a read of a missing
 * file reads the .part instead.
 */

#include <stdio.h>
#include <string.h>

#include "kbd.h"

/* "<path>.part" in part (size bytes): 0 when it does not fit. */
static int part_path(char *part, size_t size, const char *path) {
	return snprintf(part, size, "%s.part", path) < (int) size;
}

long kbd_file_read(const char *path, void *buf, size_t max, int *part) {
	char pp[KBD_PATH_MAX + 5];
	FILE *f = fopen(path, "rb");
	size_t n;
	int bad;

	if (part)
		*part = 0;
	if (!f && part_path(pp, sizeof(pp), path) && (f = fopen(pp, "rb")) && part)
		*part = 1;
	if (!f)
		return KBD_E_NOTFOUND;
	n = fread(buf, 1, max, f);
	bad = ferror(f);
	fclose(f);
	return bad ? KBD_E_IO : (long) n;
}

int kbd_file_write(const char *path, const void *data, size_t n) {
	char pp[KBD_PATH_MAX + 5];
	FILE *f;
	int ok;

	if (!part_path(pp, sizeof(pp), path) || !(f = fopen(pp, "wb")))
		return KBD_E_IO;
	ok = fwrite(data, 1, n, f) == n;
	ok = !fclose(f) && ok;
	if (!ok) {
		remove(pp);
		return KBD_E_IO;
	}
	remove(path);   /* FAT's rename does not replace a file */
	return rename(pp, path) ? KBD_E_IO : KBD_OK;
}
