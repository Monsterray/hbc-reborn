/* sdk/hbc_agent/agent.c on the PC, against the libogc stub, and its
 * scenarios (ogc_test.c runs them). */

#include "ogc_host.h"

#define AGENT_HOST
#include "../../../sdk/hbc_agent/agent.c"

/* hbc_agent_alive() and hbc_agent_fatal() before hbc_agent_init() start no
 * monitor, as hbc_agent.h says: a monitor started then would read hang_s
 * before init set it, once, for good. After init, alive starts it. */
void test_monitor(void) {
	const hbc_crash_block *b = (const hbc_crash_block *) HBC_CRASH_ADDR;
	hbc_agent_config c = { .name = "monitor", .no_network = true, .hang_s = 5 };
	int out;

	hbc_agent_alive();
	CHECK(stub.threads == 0 && wd_thread == LWP_THREAD_NULL, "alive before init starts no monitor thread");
	CHECK(!alive_thread, "alive before init arms nothing");

	if (!(out = setjmp(stub_out)))
		hbc_agent_fatal(7, "boom %d", 1);
	CHECK(out == STUB_OUT_EXIT && strstr(stub.calls, "exit(0)"), "fatal before init ends in exit(0)");
	CHECK(stub.threads == 0 && wd_thread == LWP_THREAD_NULL, "fatal before init starts no monitor thread");
	CHECK(!exit_by, "fatal before init sets no exit deadline (nothing would watch it)");
	CHECK(b->magic == HBC_CRASH_MAGIC && b->kind == HBC_CRASH_FATAL && b->code == 7 &&
		  !strcmp(b->reason, "boom 1"), "fatal before init still writes the crash block");

	CHECK(hbc_agent_init(&c) == 0, "init");
	CHECK(stub.threads == 0, "init with no_network starts no thread");
	hbc_agent_alive();
	CHECK(stub.threads == 1 && stub.last_entry == watchdog, "alive after init starts the monitor");
	CHECK(alive_thread == KThreadGetSelf(), "alive after init arms the hang watchdog");
	hbc_agent_alive();
	CHECK(stub.threads == 1, "a second alive starts no second monitor");

	if (!(out = setjmp(stub_out)))
		hbc_agent_fatal(8, "late");
	CHECK(out == STUB_OUT_EXIT && exit_by, "fatal after init gives exit() its deadline");
}
