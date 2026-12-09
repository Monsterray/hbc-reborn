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

/* HBCS (status_json) in every buffer size from 1 byte to past the whole
 * reply: printed as "JSON size text" for the test to parse. Nothing is
 * written past the buffer, and the answer is the text's length. */
void test_status(void) {
	static char buf[4096 + 16];
	hbc_agent_config c = { .name = "status \"app\"", .version = "1.2", .no_network = true };
	int size, full, n, past = -1, len = -1;

	CHECK(hbc_agent_init(&c) == 0, "init");
	if (!stack)   /* the agent thread's, which answers HBCS; no_network starts none */
		stack = agent_lasting(AGENT_MEM_STACK);
	devfile_last.op = 'G';   /* a transfer done: the "last" member too */
	devfile_last.bytes = 1234;
	full = status_json(buf, 4096);
	CHECK(full > 0 && full < 4096 - AGENT_JSON_TAIL, "the whole reply fits 4 KiB (%d bytes)", full);
	for (size = 1; size <= full + 2 + AGENT_JSON_TAIL; ++size) {
		memset(buf, 0x55, sizeof(buf));
		n = status_json(buf, size);
		if (past < 0 && (buf[size] != 0x55 || buf[size + 15] != 0x55))
			past = size;
		if (len < 0 && (n < 0 || n >= size || (int) strlen(buf) != n))
			len = size;
		printf("JSON %d %s\n", size, buf);
	}
	CHECK(past < 0, "no size writes past its buffer (first: %d)", past);
	CHECK(len < 0, "every size answers its text's length, below the size (first wrong: %d)", len);
}
