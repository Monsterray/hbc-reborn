/* sdk/hbc_agent's portable code (portable.h, portable.c) on the PC, for
 * tests/host/test_hbc_agent.py: `test NAME` runs one check and prints
 * "PASS NAME", or "FAIL NAME: why" and exits 1. No argument: exit 2. */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "portable.h"

static int failed;

#define CHECK(cond, ...) do { if (!(cond)) { printf("FAIL: " __VA_ARGS__); printf("\n"); failed = 1; } } while (0)

/* libogc2's lwp.c: __lwp_priotocore(), the scheduler's core priority for
 * an LWP_* priority (0-255; 1.x uses 0-127 the same way). */
static unsigned ref_priotocore(unsigned prio) {
	return prio & 128 ? 128 ^ prio : 255 ^ prio;
}

static void prio(void) {
	unsigned p;

	for (p = 0; p < 256; ++p)
		CHECK(agent_prio_from_core(ref_priotocore(p)) == (int) p, "prio %u came back as %d", p,
			  agent_prio_from_core(ref_priotocore(p)));
	/* libogc2's network thread (lwip/network.c: priority 220) has core 92. */
	CHECK(agent_prio_from_core(92) == 220, "core 92 is %d, not 220", agent_prio_from_core(92));
	CHECK(agent_prio_from_core(191) == 64, "libogc's main thread (64) is %d", agent_prio_from_core(191));
}

static const struct {
	const char *name;
	void (*run)(void);
} tests[] = {
	{ "prio", prio },
};

int main(int argc, char **argv) {
	size_t i;

	if (argc < 2) {
		fprintf(stderr, "usage: test NAME\n");
		return 2;
	}
	for (i = 0; i < sizeof(tests) / sizeof(tests[0]); ++i)
		if (!strcmp(argv[1], tests[i].name)) {
			tests[i].run();
			printf("%s %s\n", failed ? "FAILED" : "PASS", argv[1]);
			return failed;
		}
	fprintf(stderr, "no test %s\n", argv[1]);
	return 2;
}
