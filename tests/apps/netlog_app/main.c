// Test app for the HBC network log: prints its arguments to the PC and exits.

#include <stdio.h>
#include <stdlib.h>

#include "hbc_netlog.h"

int main(int argc, char **argv) {
	int i;
	u32 sent, dropped, errors;
	s32 last;

	if (hbc_netlog_init() < 0)
		return 1;

	printf("netlog_app: argc=%d\n", argc);
	for (i = 0; i < argc; ++i)
		printf("netlog_app: argv[%d]=%s\n", i, argv[i]);
	/* a burst, so the end of the stream is a real test of the drain at close */
	for (i = 0; i < 400; ++i)
		printf("netlog_app: line %03d ................................\n", i);
	hbc_netlog_stats(&sent, &dropped, &errors, &last);
	printf("netlog_app: stats sent=%u dropped=%u errors=%u last=%d\n", (unsigned)sent,
	       (unsigned)dropped, (unsigned)errors, (int)last);
	fprintf(stderr, "netlog_app: done\n");

	exit(0);
}
