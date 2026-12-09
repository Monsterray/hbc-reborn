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

/* agent_jcat into a heap buffer of exactly size bytes (AddressSanitizer
 * catches a write past it) and into a bigger one with a sentinel after size:
 * text that fills it and keeps coming stops at size - 1, NUL-terminated. */
static void jcat(void) {
	static const int sizes[] = { 1, 2, 7, 64, 4096 };
	size_t s;

	for (s = 0; s < sizeof(sizes) / sizeof(sizes[0]); ++s) {
		int size = sizes[s], n = 0, i, ret = 0;
		char *exact = malloc(size), *roomy = malloc(size + 32);

		memset(roomy, 0x5a, size + 32);
		for (i = 0; i < size + 40; ++i) {
			int before = n, m = n;

			ret = agent_jcat(exact, &n, size, ",\"part\":%d", i);
			agent_jcat(roomy, &m, size, ",\"part\":%d", i);
			CHECK(ret == n && m == n, "size %d: returned %d, n %d, the other buffer %d", size, ret, n, m);
			CHECK(n >= before && n <= size - 1, "size %d: n went from %d to %d", size, before, n);
		}
		CHECK(n == size - 1, "size %d: n stopped at %d", size, n);
		CHECK(strlen(exact) == (size_t) n && strlen(roomy) == (size_t) n,
			  "size %d: the text is %zu bytes, n %d", size, strlen(exact), n);
		for (i = size; i < size + 32; ++i)
			CHECK((unsigned char) roomy[i] == 0x5a, "size %d: byte %d after the buffer written", size, i);
		CHECK(!strncmp(exact, ",\"part\":0,\"part\":1", size - 1 < 18 ? size - 1 : 18),
			  "size %d: starts \"%.20s\"", size, exact);
		free(exact);
		free(roomy);
	}

	/* An n past the end (a part that returned too much) is pulled back. */
	{
		char buf[16];
		int n = 40;

		memset(buf, 0, sizeof(buf));
		CHECK(agent_jcat(buf, &n, sizeof(buf), "more") == 15 && n == 15 && !buf[15],
			  "n 40 in 16 bytes became %d", n);
		n = -3;
		CHECK(agent_jcat(buf, &n, sizeof(buf), "ab%s", "c") == 3 && !strcmp(buf, "abc"),
			  "n -3: %d, \"%s\"", n, buf);
	}
}

/* HBCL's header line in exactly AGENT_HBCL_HEADER bytes, a 200-character
 * name included, then the reply as agent.c builds it: the header and a full
 * 4 KiB log (with its NUL) in AGENT_HBCL_HEADER + 4096 + 1 bytes. */
static void hbcl(void) {
	char name[201], *head = malloc(AGENT_HBCL_HEADER), *reply;
	int n, i;

	memset(name, 'n', 200);
	name[200] = 0;
	n = agent_hbcl_header(head, 4294967295u, name);
	CHECK(n == AGENT_HBCL_HEADER - 1 && head[n - 1] == '\n' && !head[n],
		  "200-char name: %d bytes, ends %02x", n, (unsigned char) head[n - 1]);
	CHECK(!strncmp(head, "HBCL 1 live 4294967295 nnn", 26), "200-char name: \"%.30s\"", head);

	n = agent_hbcl_header(head, 1234, "Wii64");
	CHECK(!strcmp(head, "HBCL 1 live 1234 Wii64\n") && n == 23, "short name: %d \"%s\"", n, head);
	n = agent_hbcl_header(head, 5, "two\nlines");
	CHECK(!strcmp(head, "HBCL 1 live 5 two?lines\n"), "a newline in the name: \"%s\"", head);
	n = agent_hbcl_header(head, 5, NULL);
	CHECK(!strcmp(head, "HBCL 1 live 5 \n"), "no name: \"%s\"", head);
	free(head);

	reply = malloc(AGENT_HBCL_HEADER + 4096 + 1);
	n = agent_hbcl_header(reply, 4294967295u, name);
	for (i = 0; i < 4096; ++i)
		reply[n + i] = 'a' + i % 26;
	reply[n + 4096] = 0;
	CHECK(strlen(reply) == (size_t) n + 4096, "the reply is %zu bytes", strlen(reply));
	free(reply);
}

/* agent_ring_put against the byte-by-byte copy it replaced, over writes
 * shorter than, as long as and longer than the ring, from every head. */
static void ring(void) {
	enum { SIZE = 64 };
	static const unsigned lens[] = { 0, 1, 5, 63, 64, 65, 100, 128, 200, 1000 };
	char want[SIZE], got[SIZE], src[1000];
	unsigned h, l, i;

	for (i = 0; i < sizeof(src); ++i)
		src[i] = (char) (i * 7 + 3);
	for (h = 0; h < SIZE; ++h)
		for (l = 0; l < sizeof(lens) / sizeof(lens[0]); ++l) {
			unsigned head = h, len = lens[l], back;

			memset(want, 0, SIZE);
			memset(got, 0, SIZE);
			for (i = 0; i < len; ++i) {
				want[head] = src[i];
				head = (head + 1) % SIZE;
			}
			back = agent_ring_put(got, SIZE, h, src, len);
			CHECK(back == head && !memcmp(want, got, SIZE), "head %u, %u bytes: head %u (want %u)%s",
				  h, len, back, head, memcmp(want, got, SIZE) ? ", other bytes" : "");
		}
}

/* A slot menu keeps 0 to 12 items: a negative count is none. */
static void menu(void) {
	CHECK(agent_menu_count(-1) == 0 && agent_menu_count(-100000) == 0, "a negative count");
	CHECK(agent_menu_count(0) == 0 && agent_menu_count(5) == 5 && agent_menu_count(12) == 12,
		  "0, 5, 12");
	CHECK(agent_menu_count(13) == 12 && agent_menu_count(1 << 30) == 12, "more than 12");
	/* An item press (slot * 16 + item): only an item the slot's menu has. */
	CHECK(agent_menu_item(0, 3) == 0 && agent_menu_item(2, 3) == 2, "slot 0's items 0 and 2 of 3");
	CHECK(agent_menu_item(16 + 4, 5) == 4 && agent_menu_item(16 + 11, 12) == 11, "slot 1's items");
	CHECK(agent_menu_item(3, 3) == -1 && agent_menu_item(16 + 15, 12) == -1, "an item past the count");
	CHECK(agent_menu_item(0, 0) == -1, "a slot without a menu");
	CHECK(agent_menu_item(-1, 12) == -1 && agent_menu_item(-16, 12) == -1, "a negative arg");
	CHECK(agent_menu_item(32, 12) == -1 && agent_menu_item(48 + 1, 12) == -1, "a slot past 1");
}

/* Reset then Power before the agent takes either: Reset (1); Power then
 * Reset: Power (2). Once taken (0), the next press counts. */
static void buttons(void) {
	volatile unsigned b = 0;

	agent_button_press(&b, 1);
	agent_button_press(&b, 2);
	CHECK(b == 1, "Reset then Power gave %u", b);
	b = 0;
	agent_button_press(&b, 2);
	agent_button_press(&b, 1);
	CHECK(b == 2, "Power then Reset gave %u", b);
	b = 0;
	agent_button_press(&b, 1);
	CHECK(b == 1, "a press after one was taken gave %u", b);
}

/* hbc_agent_home_fb()'s lent framebuffers: the one on screen is refused
 * whichever of the two it is and whichever alias names it, so the overlay
 * never draws over the frame it reads (and never leaves its menu in the
 * app's frame). */
static void lend(void) {
	const unsigned a = 0x80a00000, b = 0x80a96000, shown = 0xc0b2c000;

	CHECK(agent_fb_lendable(a, b, shown), "two spare MEM1 buffers refused");
	CHECK(agent_fb_lendable(a, 0, shown), "one spare buffer refused");
	CHECK(agent_fb_lendable(0x90100000, 0xd0200000, shown), "MEM2 buffers refused");
	CHECK(!agent_fb_lendable(0, b, shown), "no fb0 taken");
	CHECK(!agent_fb_lendable(0x80b2c000, b, shown), "fb0 on screen (cached alias) taken");
	CHECK(!agent_fb_lendable(a, 0x80b2c000, shown), "fb1 on screen taken");
	CHECK(!agent_fb_lendable(a, 0xc0b2c000, shown), "fb1 on screen (same alias) taken");
	CHECK(!agent_fb_lendable(0x81800000, 0, shown), "past MEM1 taken");
	CHECK(!agent_fb_lendable(a, 0x94000000, shown), "past MEM2 taken");
}

/* Sticks as D-pad presses: once past the threshold, repeating after a delay
 * while held, letting go only back near the centre, and nothing from a
 * stick already held as the overlay opens. */
static void stick(void) {
	agent_stick s = { AGENT_STICK_NONE, 0 };
	int f, presses = 0;

	CHECK(agent_stick_step(&s, 0, AGENT_STICK_ON - 1, 1) == AGENT_STICK_NONE, "below the threshold");
	CHECK(agent_stick_step(&s, 10, AGENT_STICK_ON, 1) == AGENT_STICK_UP, "up not pressed");
	for (f = 1; f < AGENT_STICK_DELAY; ++f)
		presses += agent_stick_step(&s, 0, 100, 1) != AGENT_STICK_NONE;
	CHECK(presses == 0, "%d repeats before the delay", presses);
	CHECK(agent_stick_step(&s, 0, 100, 1) == AGENT_STICK_UP, "no repeat after the delay");
	for (presses = 0, f = 0; f < 4 * AGENT_STICK_REPEAT; ++f)
		presses += agent_stick_step(&s, 0, 100, 1) == AGENT_STICK_UP;
	CHECK(presses == 4, "%d repeats in 4 repeat times", presses);
	// Slow frames (the overlay's ticks run to 8) repeat at most once a call.
	CHECK(agent_stick_step(&s, 0, 100, 8) == AGENT_STICK_UP, "8 frames, no repeat");
	CHECK(agent_stick_step(&s, 0, 100, 8) == AGENT_STICK_UP, "8 more frames, no repeat");

	// Wobbling just under the threshold after a press is still the same hold.
	s.dir = AGENT_STICK_NONE;
	CHECK(agent_stick_step(&s, -AGENT_STICK_ON, 0, 1) == AGENT_STICK_LEFT, "left not pressed");
	for (presses = 0, f = 0; f < 10; ++f)
		presses += agent_stick_step(&s, f & 1 ? -AGENT_STICK_ON : -AGENT_STICK_OFF - 1, 0, 1) != 0;
	CHECK(presses == 0, "a wobble at the threshold pressed %d times", presses);
	CHECK(agent_stick_step(&s, -AGENT_STICK_OFF, 0, 1) == AGENT_STICK_NONE, "let go");
	CHECK(agent_stick_step(&s, -AGENT_STICK_ON, 0, 1) == AGENT_STICK_LEFT, "no second press");

	// The further axis wins; a swing from up to right is a new press.
	s.dir = AGENT_STICK_NONE;
	CHECK(agent_stick_step(&s, 70, -60, 1) == AGENT_STICK_RIGHT, "diagonal, x further");
	s.dir = AGENT_STICK_NONE;
	CHECK(agent_stick_step(&s, 60, -70, 1) == AGENT_STICK_DOWN, "diagonal, y further");
	s.dir = AGENT_STICK_NONE;
	agent_stick_step(&s, 0, 100, 1);
	CHECK(agent_stick_step(&s, 100, 0, 1) == AGENT_STICK_RIGHT, "up to right");

	// Held as the overlay opened: nothing until centred.
	s.dir = AGENT_STICK_HELD;
	for (presses = 0, f = 0; f < 100; ++f)
		presses += agent_stick_step(&s, 0, -100, 1) != 0;
	CHECK(presses == 0, "a stick held at open pressed %d times", presses);
	CHECK(agent_stick_step(&s, 0, 0, 1) == AGENT_STICK_NONE, "centred");
	CHECK(agent_stick_step(&s, 0, -100, 1) == AGENT_STICK_DOWN, "no press after centring");
}

/* The Log page's copy: only while DEV is open, and only after a new write
 * (the overlay used to copy 8 KiB with interrupts off every frame). */
static void logcopy(void) {
	unsigned long long copied = 0;
	unsigned writes = 5;
	int f, copies = 0;

	for (f = 0; f < 60; ++f)
		copies += agent_log_recopy(0, writes++, &copied);
	CHECK(copies == 0, "DEV closed, a chatty app: %d copies", copies);
	CHECK(agent_log_recopy(1, writes, &copied), "DEV opened: no first copy");
	for (copies = 0, f = 0; f < 60; ++f)
		copies += agent_log_recopy(1, writes, &copied);
	CHECK(copies == 0, "nothing written: %d copies", copies);
	CHECK(agent_log_recopy(1, ++writes, &copied), "a write not copied");
	CHECK(!agent_log_recopy(0, ++writes, &copied), "copied with DEV closed");
	CHECK(agent_log_recopy(1, writes, &copied), "a write while closed not copied on reopening");
	copied = 0;
	CHECK(agent_log_recopy(1, 0xffffffffu, &copied), "the count's last value");
	CHECK(agent_log_recopy(1, 0, &copied), "the count wrapping to 0");
	CHECK(!agent_log_recopy(1, 0, &copied), "copied again after the wrap");
}

/* A JSON reply built as HBCS and HBCH build theirs, into every buffer size:
 * whole when it fits, else cut back to its last whole member and marked
 * "truncated":true, never past the buffer. Each reply is printed as
 * "JSON <size> <text>" for test_hbc_agent.py to parse. */
static int json_parts(char *buf, int size) {
	int n = 0, lim = size - AGENT_JSON_TAIL, mark = 0;

	agent_jcat(buf, &n, lim, "{\"agent\":true,\"inserted\":[\"sd\",\"usb\"]");
	agent_json_mark(n, size, &mark);
	agent_jcat(buf, &n, lim, ",\"remotes\":[{\"chan\":0},{\"chan\":1}]");
	agent_json_mark(n, size, &mark);
	agent_jcat(buf, &n, lim, ",\"tcp_last_failure\":\"%s\"}", "none");
	return agent_json_end(buf, n, size, mark);
}

static void jsonend(void) {
	static const char whole[] = "{\"agent\":true,\"inserted\":[\"sd\",\"usb\"],"
		"\"remotes\":[{\"chan\":0},{\"chan\":1}],\"tcp_last_failure\":\"none\"}";
	int size;

	for (size = 0; size < 160; ++size) {
		char *buf = malloc(size ? size : 1);
		int n = json_parts(buf, size);

		CHECK(size ? n < size && (size_t) n == strlen(buf) : n == 0, "size %d: n %d", size, n);
		// A reply that ends exactly at the limit counts as cut (agent_jcat
		// cannot tell), so it fits from one byte more.
		if (size > (int) sizeof(whole) + AGENT_JSON_TAIL)
			CHECK(!strcmp(buf, whole), "size %d: cut though it fits: %s", size, buf);
		else if (size >= AGENT_JSON_TAIL)
			CHECK(n >= 17 && !strcmp(buf + n - 17, "\"truncated\":true}"), "size %d: %s", size, buf);
		if (size >= AGENT_JSON_TAIL)
			printf("JSON %d %s\n", size, buf);
		free(buf);
	}
}

/* DEV > Info's Console row (Q52): a vWii is a Wii U in Wii mode by
 * HW_CHIPREVID, or with AHBPROT closed (chip false) by its Wii Menu's
 * version, 608-610. A Wii's Menu versions, the Wii mini's and an unread
 * one (0) leave it a Wii. */
static void console(void) {
	static const unsigned vwii[] = { 608, 609, 610 };
	static const unsigned wii[] = { 0, 513, 514, 518, 512, 481, 607, 611, 4609, 4610 };
	size_t i;

	for (i = 0; i < sizeof(vwii) / sizeof(vwii[0]); ++i) {
		CHECK(agent_console_vwii(0, vwii[i]), "Wii Menu v%u, AHBPROT closed: shown as a Wii", vwii[i]);
		CHECK(agent_console_vwii(1, vwii[i]), "Wii Menu v%u, chip says vWii: a Wii", vwii[i]);
	}
	for (i = 0; i < sizeof(wii) / sizeof(wii[0]); ++i) {
		CHECK(!agent_console_vwii(0, wii[i]), "Wii Menu v%u: shown as a Wii U", wii[i]);
		CHECK(agent_console_vwii(1, wii[i]), "chip says vWii, Wii Menu v%u: a Wii", wii[i]);
	}
}

static const struct {
	const char *name;
	void (*run)(void);
} tests[] = {
	{ "console", console },
	{ "jsonend", jsonend },
	{ "logcopy", logcopy },
	{ "stick", stick },
	{ "buttons", buttons },
	{ "lend", lend },
	{ "prio", prio },
	{ "jcat", jcat },
	{ "hbcl", hbcl },
	{ "ring", ring },
	{ "menu", menu },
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
