// sdk/netjoin/netjoin.h on a PC: the real header against a scripted IOS and
// libogc, with a clock only usleep moves (tests/host/test_netjoin.py). One
// tick is a millisecond. Each case starts from reset(); exits 0 when all hold.

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "netjoin.h"

#define CHECK(c) do { if (!(c)) { printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); exit(1); } } while (0)
#define IP 0xC0A80805u    // 192.168.8.5
#define NEVER (~0ull)

enum { NCD = 10, TOP, KD };

static u64 now;
static unsigned us_left;
// The script.
static u64 ncd_at;             // NCD's device is there from now on
static u64 address_after;      // ms from the socket start-up to an address
static s32 address;            // the address then; 0: gone
static s32 ios;                // IOS_GetVersion()
static u64 down_from, down_to; // the link is 4 in between, ms from the same
static int kd_busy;            // answers of -29 still to come
static const char *silent;     // the call that is never answered
static u64 delay;              // how long every other call takes
static s32 sockets_res;
static s32 async_res;          // net_init_async()'s result
static s32 libogc_ends[4];     // how libogc's starts end; the last one repeats
static int libogc_starts;
static u64 libogc_done;
static s32 libogc;
// What happened.
static int calls, opens[3], open_now[3], deinits, saw_down, polls;
static bool call_out;
static u64 answer_at, sockets_at;
static s32 answer;
static ipccallback answer_cb;
static void *answer_arg;
static u32 mem2[16];   /* the answer, then the ioctlv vector: a block apart from the state */
static u64 longest_status;

u64 gettime(void) { return now; }

static void tick(void) {
	++now;
	if (call_out && now >= answer_at) {
		call_out = false;
		answer_cb(answer, answer_arg);
	}
}

int usleep(unsigned us) {
	for (us_left += us; us_left >= 1000; us_left -= 1000)
		tick();
	return 0;
}

static s32 send_call(const char *name, s32 res, ipccallback cb, void *arg) {
	CHECK(!call_out);          // one at a time
	++calls;
	call_out = true;
	answer = res;
	answer_cb = cb;
	answer_arg = arg;
	answer_at = silent && !strcmp(silent, name) ? NEVER : now + delay;
	if (!delay && answer_at != NEVER) {   // before the call itself returns
		call_out = false;
		cb(res, arg);
	}
	return 0;
}

s32 IOS_OpenAsync(const char *path, u32 mode, ipccallback cb, void *arg) {
	int n = strstr(path, "ncd") ? 0 : strstr(path, "top") ? 1 : 2;

	(void) mode;
	if (n == 0 && now < ncd_at)
		return send_call("open", -6, cb, arg);
	++opens[n];
	++open_now[n];
	return send_call("open", NCD + n, cb, arg);
}

s32 IOS_CloseAsync(s32 fd, ipccallback cb, void *arg) {
	CHECK(fd >= NCD && fd <= KD && open_now[fd - NCD] > 0);
	--open_now[fd - NCD];
	return send_call("close", 0, cb, arg);
}

s32 IOS_IoctlAsync(s32 fd, s32 cmd, void *in, s32 inlen, void *out, s32 outlen, ipccallback cb,
				   void *arg) {
	(void) in; (void) inlen; (void) outlen;
	CHECK(open_now[fd - NCD] > 0);
	if (fd == KD) {
		CHECK(cmd == 6 && out == mem2);
		*(s32 *) out = kd_busy ? -29 : -15;
		kd_busy -= kd_busy > 0;
		return send_call("kd", 0, cb, arg);
	}
	CHECK(fd == TOP);
	if (cmd == 31) {
		sockets_at = now;
		return send_call("sockets", sockets_res, cb, arg);
	}
	CHECK(cmd == 16);
	++polls;
	return send_call("address", address_after != NEVER && now - sockets_at >= address_after
					 ? address : 0, cb, arg);
}

s32 IOS_IoctlvAsync(s32 fd, s32 cmd, s32 in, s32 io, ioctlv *v, ipccallback cb, void *arg) {
	u64 t = now - sockets_at;
	bool down = sockets_at && t >= down_from && t < down_to;

	CHECK(fd == NCD && open_now[0] > 0 && cmd == 7 && in == 0 && io == 1);
	CHECK(v[0].data == mem2 && v[0].len == 0x20);
	CHECK((void *) v == (void *) (mem2 + 8));   /* libogc drops its cache line: not in the state */
	((s32 *) v[0].data)[1] = down ? 4 : 5;
	return send_call("link", 0, cb, arg);
}

s32 IOS_GetVersion(void) { return ios; }
s32 iosCreateHeap(s32 size) { (void) size; return 1; }
void *iosAlloc(s32 heap, s32 size) { (void) heap; CHECK(size == 0x40); return mem2; }

s32 net_get_status(void) {
	if (libogc == -EBUSY && now >= libogc_done)
		libogc = libogc_ends[libogc_starts < 4 ? libogc_starts - 1 : 3];
	return libogc;
}

s32 net_init_async(netcallback cb, void *arg) {
	(void) cb; (void) arg;
	if (async_res < 0)
		return async_res;
	CHECK(open_now[1] == 1 && open_now[0] == 0 && open_now[2] == 0);
	++libogc_starts;
	libogc = -EBUSY;
	libogc_done = now + 300;
	return 0;
}

void net_deinit(void) {
	CHECK(net_get_status() != -EBUSY);   // libogc's would wait without a limit
	++deinits;
	libogc = -ENETDOWN;
}

static void reset(void) {
	memset(&netjoin_shared_2, 0, sizeof(netjoin_shared_2));
	now = 1000000;
	us_left = 0;
	ncd_at = down_from = down_to = libogc_done = sockets_at = longest_status = 0;
	address_after = 2000;
	address = IP;
	ios = 58;
	kd_busy = calls = deinits = saw_down = polls = libogc_starts = 0;
	silent = NULL;
	delay = 1;
	sockets_res = async_res = 0;
	memset(libogc_ends, 0, sizeof(libogc_ends));
	libogc = -ENETDOWN;
	memset(opens, 0, sizeof(opens));
	memset(open_now, 0, sizeof(open_now));
	call_out = false;
}

// Polls as an app does; how the start ended. Gives up after ten minutes.
static s32 join(void) {
	u64 end = now + 600000, t;
	netjoin_report r;
	s32 res;

	for (;;) {
		t = now;
		res = netjoin_status();
		if (now - t > longest_status)
			longest_status = now - t;
		netjoin_info(&r);
		saw_down |= r.link == 4;
		if (res != -EBUSY)
			return res;
		CHECK(now < end);
		usleep(50000);
	}
}

static void case_address_after(void) {
	netjoin_report r;

	address_after = 24000;     // lrwii's slowest
	CHECK(netjoin_status() == -ENETDOWN);
	CHECK(netjoin_start() == 0 && join() == 0);
	CHECK(libogc_starts == 1 && polls > 150 && polls < 250);
	netjoin_info(&r);
	CHECK(r.step == NETJOIN_UP && r.link == 5 && r.ip == IP && r.error == 0);
	CHECK(r.address_ms >= 24000 && r.address_ms < 24300);
	CHECK(r.ms > r.address_ms && r.ms < 26000);
	CHECK(longest_status <= 6);
	CHECK(open_now[0] == 0 && open_now[1] == 1 && open_now[2] == 0);
	// Up: a second start changes nothing, and asking makes no call.
	polls = calls;
	CHECK(netjoin_start() == 0 && netjoin_status() == 0 && calls == polls);
	CHECK(netjoin_stop() == 0 && deinits == 1 && open_now[1] == 0);
	CHECK(netjoin_status() == -ENETDOWN);
	// And again, in the same IOS.
	CHECK(netjoin_start() == 0 && join() == 0 && libogc_starts == 2);
}

static void case_no_address(void) {
	netjoin_report r;
	u64 t = now;

	address_after = NEVER;
	CHECK(netjoin_start() == 0 && join() == -ETIMEDOUT);
	CHECK(now - t >= 60000 && now - t < 62000);
	CHECK(libogc_starts == 0 && !open_now[0] && !open_now[1] && !open_now[2]);
	netjoin_info(&r);
	CHECK(r.step == NETJOIN_IDLE && r.error == -ETIMEDOUT && r.ip == 0);
	CHECK(r.address_ms >= 60000 && r.address_ms < 60300);
	CHECK(netjoin_status() == -ETIMEDOUT);      // until the next start
	address_after = 100;
	CHECK(netjoin_start() == 0 && join() == 0);
}

static void case_link_drop(void) {
	netjoin_report r;

	address_after = 10300;                      // lrwii's round 3
	down_from = 5900;
	down_to = 7800;
	CHECK(netjoin_start() == 0 && join() == 0 && saw_down);
	netjoin_info(&r);
	CHECK(r.link == 5);
}

// Every call that can stay unanswered: told as NETJOIN_HUNG after 30 s (60 for
// "kd", in which IOS starts the network: devwii, 2026-12-26, round 11), with
// no further call, start or stop waiting on it; a late answer frees it.
static void case_silent(void) {
	static const char *const names[] = { "open", "link", "kd", "sockets", "address", "close" };
	unsigned i;
	u64 t;
	int made;
	u64 limit;

	for (i = 0; i < sizeof(names) / sizeof(*names); ++i) {
		reset();
		silent = names[i];
		t = now;
		CHECK(netjoin_start() == 0 && join() == NETJOIN_HUNG);
		limit = !strcmp(silent, "kd") ? 60000 : 30000;
		CHECK(now - t >= limit && now - t < limit + 3000 && longest_status <= 6);
		made = calls;
		CHECK(netjoin_start() == NETJOIN_HUNG && netjoin_status() == NETJOIN_HUNG);
		t = now;
		CHECK(netjoin_stop() == -EBUSY && now - t <= NETJOIN_STOP_MS + 1);
		CHECK(calls == made && deinits == 0);
		// IOS answers after all: the stop goes through, then a start.
		silent = NULL;
		answer_at = now;
		usleep(1000);
		CHECK(netjoin_stop() == 0);
		CHECK(!open_now[0] && !open_now[1] && !open_now[2]);
		CHECK(netjoin_start() == 0 && join() == 0);
	}
	// WiiConnect24's start-up answered after 45 s: a slow join, not a hang.
	reset();
	silent = "kd";
	CHECK(netjoin_start() == 0);
	for (t = now; now - t < 45000; usleep(50000))
		CHECK(netjoin_status() == -EBUSY);
	silent = NULL;
	answer_at = now;
	CHECK(join() == 0 && libogc_starts == 1);
}

static void case_stop(void) {
	u64 t;
	int i;

	// At any moment of a start: everything closed, soon.
	for (i = 0; i < 60; ++i) {
		int n;

		reset();
		delay = 7;
		address_after = 300;
		CHECK(netjoin_start() == 0);
		for (n = 0; n < i; ++n) {
			netjoin_status();
			usleep(10000);
		}
		t = now;
		CHECK(netjoin_stop() == 0 && now - t < 400);
		CHECK(!open_now[0] && !open_now[1] && !open_now[2] && libogc == -ENETDOWN);
	}
	// A start asked for while a slow stop still closes runs after it.
	reset();
	silent = "sockets";
	CHECK(netjoin_start() == 0);
	while (!sockets_at)
		CHECK(netjoin_status() == -EBUSY);
	CHECK(netjoin_stop() == -EBUSY);
	CHECK(netjoin_start() == 0);
	silent = NULL;
	answer_at = now;
	CHECK(join() == 0 && opens[1] == 2 && open_now[1] == 1);
}

// Someone else's net_init(): waited for, and followed when it fails.
static void case_other(void) {
	libogc = -EBUSY;
	libogc_starts = 1;
	libogc_done = now + 9000;
	CHECK(netjoin_start() == 0 && join() == 0 && calls == 0);
	reset();
	libogc = -EBUSY;
	libogc_starts = 1;
	libogc_ends[0] = -ETIMEDOUT;
	libogc_done = now + 10000;
	address_after = 15000;
	CHECK(netjoin_start() == 0 && join() == 0 && libogc_starts == 2);
}

// The app took the network down itself, then a new start: the old handle is
// closed, unless the app reloaded IOS.
static void case_again(void) {
	int i;

	for (i = 1; i < 5; ++i) {
		CHECK(netjoin_start() == 0 && join() == 0 && opens[1] == i && open_now[1] == 1);
		net_deinit();
		CHECK(netjoin_status() == -ENETDOWN);
	}
	ios = 249;
	open_now[1] = 0;           // closed by the reload: another close fails the CHECK
	CHECK(netjoin_start() == 0 && join() == 0 && open_now[1] == 1);
	// The app's own net_init() runs as ours is asked for: ours stays open, as
	// closing it may stop the app's sockets.
	net_deinit();
	libogc = -EBUSY;
	libogc_done = now + 3000;
	i = opens[1];
	CHECK(netjoin_start() == 0 && join() == 0 && opens[1] == i && open_now[1] == 1);
	// And when that fails, ours closes and a start of our own follows.
	net_deinit();
	libogc = -EBUSY;
	libogc_starts = 1;
	libogc_ends[0] = -ETIMEDOUT;
	libogc_done = now + 3000;
	CHECK(netjoin_start() == 0 && join() == 0 && opens[1] == i + 1 && open_now[1] == 1);
	// A close that IOS never answers is bounded like any other call.
	net_deinit();
	silent = "close";
	CHECK(netjoin_start() == 0 && join() == NETJOIN_HUNG);
}

// ms of an app asking netjoin_lost() every 200 ms: how long until it said so,
// 0 if it did not. It takes no time.
static u64 lost_after(u64 ms) {
	u64 t = now;
	bool lost;

	while (now - t < ms) {
		u64 was = now;

		lost = netjoin_lost();
		CHECK(now == was);
		if (lost)
			return now - t;
		usleep(200000);
	}
	return 0;
}

static void case_lost(void) {
	netjoin_report r;
	u64 t;

	CHECK(!netjoin_lost() && calls == 0);           // before any start
	CHECK(netjoin_start() == 0 && !netjoin_lost() && join() == 0);
	calls = 0;
	CHECK(!lost_after(60000) && calls >= 10 && calls <= 12);   // every 5 s, no more
	address = 0;                                    // away for 20 s: not lost
	CHECK(!lost_after(20000));
	address = IP;
	CHECK(!lost_after(60000));
	address = 0;                                    // away for good
	t = lost_after(60000);
	CHECK(t >= 30000 && t <= 41000);
	CHECK(netjoin_stop() == 0 && !netjoin_lost());
	address = IP;
	CHECK(netjoin_start() == 0 && join() == 0 && !lost_after(20000));
	address = IP + 1;                               // another one: at the next question
	t = lost_after(60000);
	CHECK(t && t <= 6000);
	CHECK(netjoin_stop() == 0 && netjoin_start() == 0 && join() == 0 && !lost_after(20000));
	netjoin_info(&r);
	CHECK(r.ip == IP + 1);
	// The app closed the network: no question, no verdict.
	net_deinit();
	calls = 0;
	CHECK(!lost_after(60000) && calls == 0);
	// An error is no address.
	reset();
	CHECK(netjoin_start() == 0 && join() == 0);
	address = -4;
	CHECK(lost_after(60000) >= 30000);
	// IOS stops answering: netjoin_status() says so, once.
	reset();
	CHECK(netjoin_start() == 0 && join() == 0);
	silent = "address";
	CHECK(!lost_after(60000) && netjoin_status() == NETJOIN_HUNG);
	// Someone else's network: a handle of our own, then the same.
	reset();
	libogc = 0;
	CHECK(netjoin_start() == 0 && netjoin_status() == 0 && calls == 0);
	sockets_at = 1;
	CHECK(!lost_after(20000) && opens[1] == 1);
	address = 0;
	CHECK(lost_after(60000) >= 30000);
	// One that never tells an address is not called lost.
	reset();
	libogc = 0;
	address = 0;
	CHECK(netjoin_start() == 0 && !lost_after(120000));
}

static void case_errors(void) {
	ncd_at = now + 4000;       // just after an IOS reload
	kd_busy = 20;
	CHECK(netjoin_start() == 0 && join() == 0);
	reset();
	sockets_res = -39;
	CHECK(netjoin_start() == 0 && join() == -39 && !open_now[0] && !open_now[1]);
	reset();
	async_res = -22;           // no memory left for libogc
	CHECK(netjoin_start() == 0 && join() == -22 && !open_now[1]);
	reset();
	delay = 0;
	CHECK(netjoin_start() == 0 && join() == 0);
	// The address goes away as libogc starts: back to waiting.
	reset();
	libogc_ends[0] = -ETIMEDOUT;
	CHECK(netjoin_start() == 0 && join() == 0 && libogc_starts == 2);
}

int main(void) {
	static const struct { const char *name; void (*run)(void); } cases[] = {
		{ "address_after", case_address_after }, { "no_address", case_no_address },
		{ "link_drop", case_link_drop }, { "silent", case_silent }, { "stop", case_stop },
		{ "other", case_other }, { "again", case_again }, { "lost", case_lost }, { "errors", case_errors },
	};
	unsigned i;

	for (i = 0; i < sizeof(cases) / sizeof(*cases); ++i) {
		reset();
		cases[i].run();
		printf("ok %s\n", cases[i].name);
	}
	return 0;
}
