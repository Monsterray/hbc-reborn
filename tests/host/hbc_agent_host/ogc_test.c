/* sdk/hbc_agent's libogc-bound code (agent.c, overlay.c, sysmenu.c, info.c) on the PC
 * against the libogc stub (ogc/ogc_stub.h, ogc_stub.c): one scenario per run,
 * named by the first argument. Prints "PASS name" when every check passed.
 * Exit 3 with "SKIP" where the PC cannot map the Wii's memory. Built and run
 * by tests/host/test_hbc_agent.py. */

#include <stdio.h>
#include <string.h>

#include "ogc_host.h"

int failures;

void test_monitor(void);    // agent_tu.c
void test_status(void);
void test_network(void);
void test_console(void);    // info_tu.c
void test_info(void);
void test_storage(void);
void test_own(void);        // overlay_tu.c
void test_exit(void);
void test_find(void);
void test_calclose(void);
void test_ext(void);
void test_cost(void);

static const struct {
	const char *name;
	void (*fn)(void);
} tests[] = {
	{ "monitor", test_monitor }, { "status", test_status }, { "network", test_network }, { "console", test_console }, { "info", test_info },
	{ "storage", test_storage },
	{ "own", test_own }, { "exit", test_exit }, { "find", test_find }, { "calclose", test_calclose },
	{ "ext", test_ext }, { "cost", test_cost },
};

int main(int argc, char **argv) {
	size_t i;

	setvbuf(stdout, NULL, _IONBF, 0);
	if (!wii_mem_map()) {
		printf("SKIP no Wii memory map\n");
		return 3;
	}
	stub_reset();
	for (i = 0; argc > 1 && i < sizeof(tests) / sizeof(tests[0]); ++i)
		if (!strcmp(argv[1], tests[i].name)) {
			tests[i].fn();
			printf(failures ? "FAILED %s\n" : "PASS %s\n", argv[1]);
			return failures != 0;
		}
	printf("usage: %s monitor|status|network|console|info|storage|own|exit|find|calclose|ext|cost\n", argv[0]);
	return 2;
}
