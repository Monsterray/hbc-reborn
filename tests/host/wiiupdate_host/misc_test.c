// url.c, tlsverify.c and channel/channelapp/source/sigscan.c on the host.
//   misc_test split URL            result, host, path
//   misc_test resolve BASE LOC     result, resolved URL
//   misc_test allowed HOST         1 or 0
//   misc_test verr FLAGS NOW       wiiupdate_verify_error(FLAGS, NOW)
//   misc_test text N               wiiupdate_error_text(N)
//   misc_test sigscan FILE         count, then the offsets of the matches
// Every command prints "key=value" lines.

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "sigscan.h"
#include "wiiupdate.h"

int main(int argc, char **argv) {
	if (argc < 3)
		return 2;
	if (!strcmp(argv[1], "split") && argc == 3) {
		char host[64];
		const char *path = "";
		int r = wiiupdate_url_split(argv[2], host, sizeof(host), &path);

		printf("result=%d\nhost=%s\npath=%s\n", r, r < 0 ? "" : host, r < 0 ? "" : path);
	} else if (!strcmp(argv[1], "resolve") && argc == 4) {
		char out[WIIUPDATE_URL_MAX];
		int r = wiiupdate_url_resolve(argv[2], argv[3], out, sizeof(out));

		printf("result=%d\nurl=%s\n", r, r < 0 ? "" : out);
	} else if (!strcmp(argv[1], "resolve_small") && argc == 4) {
		// The result does not fit: refused, not cut.
		char out[24];

		printf("result=%d\n", wiiupdate_url_resolve(argv[2], argv[3], out, sizeof(out)));
	} else if (!strcmp(argv[1], "allowed") && argc == 3) {
		printf("allowed=%d\n", wiiupdate_host_allowed(argv[2]));
	} else if (!strcmp(argv[1], "verr") && argc == 4) {
		printf("err=%d\n", wiiupdate_verify_error((u32) strtoul(argv[2], NULL, 0),
												   strtoll(argv[3], NULL, 0)));
	} else if (!strcmp(argv[1], "text") && argc == 3) {
		printf("text=%s\n", wiiupdate_error_text(atoi(argv[2])));
	} else if (!strcmp(argv[1], "sigscan") && argc == 3) {
		static unsigned char buf[1 << 16];
		size_t offsets[SIGSCAN_MAX_SITES], n;
		FILE *f = fopen(argv[2], "rb");
		int r, i;

		if (!f)
			return 2;
		n = fread(buf, 1, sizeof(buf), f);
		fclose(f);
		r = sigscan_find(buf, n, offsets);
		printf("count=%d\n", r);
		for (i = 0; i < r; ++i)
			printf("at=%u\n", (unsigned) offsets[i]);
	} else if (!strcmp(argv[1], "known") && argc == 6) {
		// known IOS REVISION BASE FILE: the scan, then the check against the
		// table of checked IOS builds, with FILE's first byte at address BASE.
		static unsigned char buf[1 << 16];
		size_t offsets[SIGSCAN_MAX_SITES], n;
		FILE *f = fopen(argv[5], "rb");
		int r;

		if (!f)
			return 2;
		n = fread(buf, 1, sizeof(buf), f);
		fclose(f);
		r = sigscan_find(buf, n, offsets);
		printf("count=%d\n", r);
		printf("known=%d\n", sigscan_known(atoi(argv[2]), atoi(argv[3]), buf, n,
										   strtoul(argv[4], NULL, 0), offsets, r));
	} else {
		return 2;
	}
	return 0;
}
