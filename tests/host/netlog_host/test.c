// sdk/hbc_netlog/hbc_netlog.h on a PC (tests/host/test_netlog.py): the header
// built against stub libogc headers (include/) and a scripted fake network.
// Run as `test CASE...`; each case prints "ok CASE", or one "FAIL" line and the
// program exits 1.
//
// The fake clock (one tick a millisecond) moves only when the code waits:
// usleep and net_poll's timeout. So a timeout is reached after the same
// number of waits as on the Wii, without waiting.

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <gctypes.h>

// The block HBC leaves for the app, here instead of at 0x80002f20.
static u32 test_block[8];
#define HBC_NETLOG_ADDR ((uintptr_t) test_block)

// atexit: counted, so a test sees each registration, and so the real exit
// does not close the log.
static int atexit_calls;
static int test_atexit(void (*fn)(void)) {
	(void) fn;
	atexit_calls++;
	return 0;
}
#define atexit test_atexit

// netjoin.h has its own test (test_netjoin.py): here it is the scripted start-up.
#define NETJOIN_H
#include <gctypes.h>
static s32 netjoin_status(void);
static s32 netjoin_start(void);
#include "hbc_netlog.h"

#ifdef NETLOG_TEST_AGENT
// The agent's "Log to PC" switch (hbc_agent.h); without the agent it is absent.
// Defined after the header: defined before it, gcc knows its address is never
// null and -Waddress fails the header's weak-symbol check.
volatile int hbc_agent_log_muted;
#endif

#define CHECK(c) do { if (!(c)) { printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); exit(1); } } while (0)

// ---- The clock --------------------------------------------------------------

static u64 now = 1000000;   // not 0: the send loop takes 0 as "no stall yet"

u64 gettime(void) { return now; }
int usleep(unsigned us) { now += us / 1000; return 0; }

// ---- The lock: never taken twice (libogc's is not recursive) ------------------

static int locked;
s32 LWP_MutexInit(mutex_t *m, bool recursive) { (void) recursive; *m = 1; return 0; }
s32 LWP_MutexLock(mutex_t m) { (void) m; CHECK(!locked); locked = 1; return 0; }
s32 LWP_MutexUnlock(mutex_t m) { (void) m; CHECK(locked); locked = 0; return 0; }

// ---- The console the app set up before hbc_netlog_init ------------------------

static int console_writes;
static size_t console_bytes;
static ssize_t console_write(struct _reent *r, void *fd, const char *ptr, size_t len) {
	(void) r; (void) fd; (void) ptr;
	console_writes++;
	console_bytes += len;
	return len;
}
static const devoptab_t console = { .name = "con", .write_r = console_write };
const devoptab_t *devoptab_list[3] = { NULL, &console, &console };

// ---- The network ----------------------------------------------------------------

#define SOCK 7
#define ALL 0x40000000   // a write script entry: take everything offered

static s32 write_script[64];
static int write_script_len, write_calls;
static s32 write_default = ALL;
static int write_sizes[64];
static char wire[16384];
static size_t wire_len;

static s32 connect_script[8];
static int connect_script_len, connect_calls;
static u32 flags_at_connect;

static s32 poll_default;     // what net_poll returns (0: timed out)
static s32 recv_default;     // what net_recv returns (0: the PC closed)
static u32 sock_flags = 2;   // some flag IOS had set before us
static int sockets_open, sockets_made, closes, shutdowns, shutdown_how = -1;
static int connect_on_socket;  // when > 0: in progress until this socket, which connects

// The network start-up, as libogc's net_init_async and net_get_status: up (0)
// unless a case sets it otherwise. Each start-up takes startup_ms and ends with
// the next result in startup_script (the last one repeats). -EBUSY while one
// runs, and net_init_async refuses a second one with -EBUSY.
static s32 net_status;
static s32 startup_script[8];
static int startup_script_len, startups;
static u32 startup_ms;
static u64 startup_done;    // when the start-up in progress ends
static s32 async_refuse;    // when < 0: net_init_async refuses at once with it

s32 net_get_status(void) {
	if (net_status == -EBUSY && startup_done && now >= startup_done) {
		net_status = startup_script[startups <= startup_script_len ? startups - 1 : startup_script_len - 1];
		startup_done = 0;
	}
	return net_status;
}
s32 net_init_async(netcallback cb, void *user) {
	CHECK(!cb && !user);
	if (async_refuse)
		return async_refuse;
	if (net_get_status() == -EBUSY)
		return -EBUSY;
	CHECK(startup_script_len > 0);
	startups++;
	net_status = -EBUSY;
	startup_done = now + startup_ms;
	return 0;
}
// libogc's net_init never returns while another start-up runs: never called.
s32 net_init(void) { CHECK(!"net_init called"); return 0; }
static s32 netjoin_status(void) { return net_get_status(); }
static s32 netjoin_start(void) {
	s32 res = net_init_async(NULL, NULL);

	return res == -EBUSY ? 0 : res;
}
s32 net_socket(u32 d, u32 t, u32 p) { (void) d; (void) t; (void) p; sockets_open++; sockets_made++; return SOCK; }
s32 net_close(s32 s) { CHECK(s == SOCK); closes++; sockets_open--; return 0; }
s32 net_shutdown(s32 s, u32 how) { CHECK(s == SOCK); shutdowns++; shutdown_how = how; return 0; }
s32 net_recv(s32 s, void *mem, s32 len, u32 f) { (void) s; (void) mem; (void) len; (void) f; return recv_default; }

s32 net_fcntl(s32 s, u32 cmd, u32 flags) {
	CHECK(s == SOCK);
	if (cmd == F_GETFL)
		return sock_flags;
	CHECK(cmd == F_SETFL);
	sock_flags = flags;
	return 0;
}

s32 net_poll(struct pollsd *sds, s32 n, s32 timeout) {
	CHECK(n == 1 && sds->socket == SOCK && timeout >= 0 && timeout <= 100);
	now += timeout;
	return poll_default;
}

s32 net_connect(s32 s, struct sockaddr *sa, u32 len) {
	struct sockaddr_in *in = (struct sockaddr_in *) sa;

	CHECK(s == SOCK && len == sizeof(*in));
	CHECK(in->sin_family == AF_INET && in->sin_port == 4405 && in->sin_addr.s_addr == 0xc0a80102);
	flags_at_connect = sock_flags;
	connect_calls++;
	if (connect_on_socket)
		return sockets_made < connect_on_socket ? -EINPROGRESS : -EISCONN;
	return connect_script[connect_calls <= connect_script_len ? connect_calls - 1 : connect_script_len - 1];
}

s32 net_write(s32 s, const void *data, s32 size) {
	s32 r = write_calls < write_script_len ? write_script[write_calls] : write_default;

	CHECK(s == SOCK && size > 0);
	CHECK(write_calls < 64);
	write_sizes[write_calls++] = size;
	if (r <= 0)
		return r;
	if (r > size)
		r = size;
	CHECK(wire_len + r <= sizeof(wire));
	memcpy(wire + wire_len, data, r);
	wire_len += r;
	return r;
}

// ---- Helpers ------------------------------------------------------------------------

// The block as docs/devnet.md describes it: magic 'HBCN', version 1, the PC's
// address and port, check = magic ^ version ^ ip ^ port.
static void put_block(u32 magic, u32 version, u32 ip, u16 port, u32 check) {
	memset(test_block, 0, sizeof(test_block));
	test_block[0] = magic;
	test_block[1] = version;
	test_block[2] = ip;
	((u16 *) test_block)[6] = port;
	test_block[4] = check;
}

static void good_block(void) {
	put_block(0x4842434e, 1, 0xc0a80102, 4405, 0x4842434e ^ 1 ^ 0xc0a80102 ^ 4405);
}

static void start(void) {
	good_block();
	connect_script[0] = 0;
	connect_script_len = 1;
	CHECK(hbc_netlog_init() == 0);
	CHECK(devoptab_list[STD_OUT] != &console && devoptab_list[STD_ERR] != &console);
}

static char text[4096];

static void out(size_t len) {
	for (size_t i = 0; i < len; ++i)
		text[i] = 'a' + i % 26;
	CHECK(devoptab_list[STD_OUT]->write_r(NULL, NULL, text, len) == (ssize_t) len);
}

#define stats hbc_netlog_stats

// ---- Cases ------------------------------------------------------------------------------

static void case_check(void) {
	hbc_netlog_block b = { 0x4842434e, 1, 0xc0a80102, 4405, 0, 0, { 0, 0, 0 } };
	CHECK(sizeof(b) == 32);
	CHECK(hbc_netlog_check(&b) == (0x4842434eu ^ 1 ^ 0xc0a80102u ^ 4405));
}

// fill writes the block docs/devnet.md describes; valid accepts exactly that.
static void case_valid_fill(void) {
	hbc_netlog_block b;
	static const u32 zero[8];

	memset(&b, 0xa5, sizeof(b));
	hbc_netlog_fill(&b, 0xc0a80102, 4405);
	CHECK(b.magic == 0x4842434e && b.version == 1 && b.ip == 0xc0a80102 && b.port == 4405);
	CHECK(b.flags == 0 && !b.reserved[0] && !b.reserved[1] && !b.reserved[2]);
	CHECK(b.check == (0x4842434eu ^ 1 ^ 0xc0a80102u ^ 4405));
	CHECK(hbc_netlog_valid(&b));
	b.version = 2;
	b.check = hbc_netlog_check(&b);
	CHECK(!hbc_netlog_valid(&b));      // another version
	hbc_netlog_fill(&b, 0xc0a80102, 4405);
	b.ip ^= 1;
	CHECK(!hbc_netlog_valid(&b));      // check does not match
	hbc_netlog_fill(&b, 0xc0a80102, 4405);
	b.magic ^= 1;
	b.check = hbc_netlog_check(&b);
	CHECK(!hbc_netlog_valid(&b));      // not HBCN
	memset(&b, 0xa5, sizeof(b));
	hbc_netlog_fill(&b, 0xc0a80102, 0);
	CHECK(!memcmp(&b, zero, sizeof(b)));   // port 0 clears it
	CHECK(!hbc_netlog_valid(&b));
}

// No block, a damaged one, port 0: no PC, nothing opened, stdout untouched.
static void case_no_block(void) {
	CHECK(hbc_netlog_init() == -ENOENT);
	put_block(0x4842434e, 1, 0xc0a80102, 4405, 0);
	CHECK(hbc_netlog_init() == -ENOENT);
	put_block(0x4842434e, 2, 0xc0a80102, 4405, 0x4842434e ^ 2 ^ 0xc0a80102 ^ 4405);
	CHECK(hbc_netlog_init() == -ENOENT);
	put_block(0x4842434e, 1, 0xc0a80102, 0, 0x4842434e ^ 1 ^ 0xc0a80102);
	CHECK(hbc_netlog_init() == -ENOENT);
	CHECK(sockets_open == 0 && connect_calls == 0 && atexit_calls == 0);
	CHECK(devoptab_list[STD_OUT] == &console);
}

// #63: after an app launch's IOS reload a start-up can fail where the next one
// works. Init starts another
// and connects, rather than losing the app's whole log.
static void case_net_retry(void) {
	s32 script[] = { -ETIMEDOUT, 0 };
	u64 t = now;

	good_block();
	connect_script_len = 1;
	net_status = -ENETDOWN;   // libogc's status before any start-up
	memcpy(startup_script, script, sizeof(script));
	startup_script_len = 2;
	startup_ms = 14000;       // the failed start-up on the bench Wii took 14 s
	CHECK(hbc_netlog_init() == 0);
	CHECK(startups == 2 && connect_calls == 1 && sockets_open == 1);
	CHECK(now - t >= 28000 && now - t <= 28200);
	CHECK(devoptab_list[STD_OUT] != &console);
}

// A network that never comes up: start-up after start-up for 60 s in all, then
// -ETIMEDOUT, nothing opened and stdout untouched.
static void case_net_gives_up(void) {
	u64 t = now;

	good_block();
	net_status = -ENETDOWN;
	startup_script[0] = -ETIMEDOUT;
	startup_script_len = 1;
	startup_ms = 3000;
	CHECK(hbc_netlog_init() == -ETIMEDOUT);
	CHECK(now - t >= 60000 && now - t <= 60100);
	CHECK(startups == 20 && sockets_open == 0 && connect_calls == 0);
	CHECK(devoptab_list[STD_OUT] == &console && atexit_calls == 0);
}

// Another thread's start-up in progress (the agent's): init waits for it and
// starts none of its own.
static void case_net_busy(void) {
	u64 t = now;

	good_block();
	connect_script_len = 1;
	net_status = -EBUSY;
	startup_script[0] = 0;
	startup_script_len = 1;
	startups = 1;             // that thread's
	startup_done = now + 8000;
	CHECK(hbc_netlog_init() == 0);
	CHECK(startups == 1 && sockets_open == 1);
	CHECK(now - t >= 8000 && now - t <= 8100);
}

// A start-up libogc refuses at once (no heap or alarm left): its error at once,
// not 60 s of retries ending in the stale status.
static void case_net_refused(void) {
	u64 t = now;

	good_block();
	net_status = -ENETDOWN;
	async_refuse = -ENOMEM;
	CHECK(hbc_netlog_init() == -ENOMEM);
	CHECK(now - t <= 100 && sockets_open == 0);
	CHECK(devoptab_list[STD_OUT] == &console);
}

// Output reaches the console and, in pieces of at most 1024 bytes, the PC.
static void case_chunks(void) {
	u32 sent, dropped;
	s32 last;

	start();
	out(3000);
	CHECK(console_writes == 1 && console_bytes == 3000);
	CHECK(write_calls == 3 && write_sizes[0] == 1024 && write_sizes[1] == 1024 && write_sizes[2] == 952);
	CHECK(wire_len == 3000 && !memcmp(wire, text, 3000));
	stats(&sent, &dropped, &last);
	CHECK(sent == 3000 && dropped == 0 && last == 0);
}

// A send that takes part of the data: the rest follows, in order.
static void case_partial(void) {
	u32 sent, dropped;
	s32 last;

	write_default = 100;
	start();
	out(1500);
	CHECK(wire_len == 1500 && !memcmp(wire, text, 1500));
	CHECK(write_calls == 15);
	stats(&sent, &dropped, &last);
	CHECK(sent == 1500 && dropped == 0 && last == 0);
}

// No room (0, EAGAIN) and IOS out of memory (ENOMEM, IPC_ENOMEM) are waited
// out: nothing is lost and the log stays open.
static void case_retry(void) {
	s32 script[] = { 0, -EAGAIN, -ENOMEM, IPC_ENOMEM, 300, -EAGAIN };
	u32 sent, dropped;
	s32 last;

	memcpy(write_script, script, sizeof(script));
	write_script_len = 6;
	start();
	out(1000);
	CHECK(wire_len == 1000 && !memcmp(wire, text, 1000));
	stats(&sent, &dropped, &last);
	CHECK(sent == 1000 && dropped == 0 && last == 0);
	CHECK(closes == 0);
	out(10);
	CHECK(wire_len == 1010);
}

// A send that makes no progress for 2 s ends the log: the rest and everything
// later is counted as dropped, and nothing waits again.
static void case_stall(void) {
	u32 sent, dropped;
	s32 last;
	u64 t;
	int calls;

	write_default = -EAGAIN;
	start();
	t = now;
	out(500);
	CHECK(now - t >= 2000 && now - t <= 2200);
	stats(&sent, &dropped, &last);
	CHECK(sent == 0 && dropped == 500 && last == -ETIMEDOUT);
	CHECK(closes == 1 && sockets_open == 0);
	calls = write_calls;
	t = now;
	out(40);
	CHECK(write_calls == calls && now == t);
	CHECK(console_writes == 2);
	stats(&sent, &dropped, &last);
	CHECK(dropped == 540 && last == -ETIMEDOUT);
}

// A hard error ends the log at once: what is left is dropped, the error kept.
static void case_hard_error(void) {
	s32 script[] = { 100, -ECONNRESET };
	u32 sent, dropped;
	s32 last;
	u64 t = now;

	memcpy(write_script, script, sizeof(script));
	write_script_len = 2;
	start();
	out(700);
	CHECK(now == t);
	stats(&sent, &dropped, &last);
	CHECK(sent == 100 && dropped == 600 && last == -ECONNRESET);
	CHECK(closes == 1 && write_calls == 2);
	out(5);
	CHECK(write_calls == 2);
	stats(&sent, &dropped, &last);
	CHECK(dropped == 605);
}

// The agent's "Log to PC" switch off: the console still gets the output, the
// PC does not, and nothing counts as dropped.
static void case_mute(void) {
#ifdef NETLOG_TEST_AGENT
	u32 sent, dropped;
	s32 last;

	start();
	hbc_agent_log_muted = 1;
	out(50);
	CHECK(console_writes == 1 && write_calls == 0);
	stats(&sent, &dropped, &last);
	CHECK(sent == 0 && dropped == 0 && last == 0);
	hbc_agent_log_muted = 0;
	out(50);
	CHECK(console_writes == 2 && wire_len == 50);
#else
	CHECK(!"built without NETLOG_TEST_AGENT");
#endif
}

// Connecting: in progress, then connected (0 or EISCONN). The socket is
// non-blocking while it connects and blocking again for the sends, with the
// other flags as they were.
static void case_connect(void) {
	s32 script[] = { -EINPROGRESS, -EALREADY, -EINPROGRESS, -EISCONN };

	good_block();
	memcpy(connect_script, script, sizeof(script));
	connect_script_len = 4;
	CHECK(hbc_netlog_init() == 0);
	CHECK(connect_calls == 4);
	CHECK(flags_at_connect == (2 | 4));   // IOS's O_NONBLOCK is 4
	CHECK(sock_flags == 2);
	CHECK(sockets_open == 1 && atexit_calls == 1);
}

// A PC that never answers (a firewall drops the SYN): three attempts of about
// 2 s, each on a new socket, then -ETIMEDOUT, the sockets closed and stdout
// untouched.
static void case_connect_timeout(void) {
	u64 t = now;

	good_block();
	connect_script[0] = -EINPROGRESS;
	connect_script_len = 1;
	CHECK(hbc_netlog_init() == -ETIMEDOUT);
	CHECK(now - t >= 6000 && now - t <= 6600);
	CHECK(sockets_made == 3 && closes == 3);
	CHECK(sockets_open == 0 && sock_flags == 2);
	CHECK(devoptab_list[STD_OUT] == &console && atexit_calls == 0);
}

// #63: just after the start-up a real Wii's first SYNs went unanswered for
// over 2 s. A new socket's attempt that connects is the log.
static void case_connect_retry(void) {
	u64 t = now;

	good_block();
	connect_on_socket = 2;
	CHECK(hbc_netlog_init() == 0);
	CHECK(now - t >= 2000 && now - t <= 2300);
	CHECK(sockets_made == 2 && closes == 1 && sockets_open == 1);
	CHECK(sock_flags == 2 && devoptab_list[STD_OUT] != &console);
	out(5);
	CHECK(wire_len == 5);
}

// A refusal is reported as itself, not as a timeout.
static void case_connect_refused(void) {
	good_block();
	connect_script[0] = -EINPROGRESS;
	connect_script[1] = -ECONNREFUSED;
	connect_script_len = 2;
	CHECK(hbc_netlog_init() == -ECONNREFUSED);
	CHECK(sockets_open == 0 && devoptab_list[STD_OUT] == &console);
}

// Close: the end of the stream (shutdown of the write side), then a wait
// for the PC to close its end, then the close; stdout back to the console.
// A second close does nothing.
static void case_close(void) {
	u64 t;

	start();
	out(10);
	poll_default = 1;   // readable at once: the PC closed (recv 0)
	t = now;
	hbc_netlog_close();
	CHECK(shutdowns == 1 && shutdown_how == 1 && closes == 1 && sockets_open == 0);
	CHECK(now - t <= 100);
	CHECK(devoptab_list[STD_OUT] == &console && devoptab_list[STD_ERR] == &console);
	hbc_netlog_close();
	CHECK(shutdowns == 1 && closes == 1);
	out(5);
	CHECK(write_calls == 1 && console_writes == 2);
}

// A PC that never closes its end: the close waits 1.5 s in all, not longer.
static void case_close_linger(void) {
	u64 t;

	start();
	poll_default = 0;
	t = now;
	hbc_netlog_close();
	CHECK(now - t >= 1500 && now - t <= 1600);
	CHECK(closes == 1 && sockets_open == 0);
}

// NB1: init again after the stream broke. The console must stay the previous
// output (not the log itself, which would call itself forever), and the exit
// handler is registered once.
static void case_reinit_after_break(void) {
	s32 script[] = { -ECONNRESET };

	memcpy(write_script, script, sizeof(script));
	write_script_len = 1;
	s32 last;

	start();
	out(10);
	CHECK(sockets_open == 0);
	stats(NULL, NULL, &last);
	CHECK(last == -ECONNRESET);
	connect_script_len = 1;
	CHECK(hbc_netlog_init() == 0);
	stats(NULL, NULL, &last);
	CHECK(last == 0);                  // a working stream again
	console_writes = 0;
	CHECK(hbc_netlog_write_out(NULL, NULL, "x", 1) == 1);
	CHECK(console_writes == 1);
	CHECK(wire_len == 1 && wire[0] == 'x');
	CHECK(atexit_calls == 1);
	hbc_netlog_close();
	CHECK(devoptab_list[STD_OUT] == &console && devoptab_list[STD_ERR] == &console);
}

// Init again after a close hooks stdout again, with one exit handler.
static void case_reinit_after_close(void) {
	start();
	hbc_netlog_close();
	CHECK(devoptab_list[STD_OUT] == &console);
	CHECK(hbc_netlog_init() == 0);
	CHECK(devoptab_list[STD_OUT] != &console);
	out(3);
	CHECK(console_writes == 1 && wire_len == 3);
	CHECK(atexit_calls == 1);
}

static const struct { const char *name; void (*fn)(void); } cases[] = {
	{ "check", case_check },
	{ "valid_fill", case_valid_fill },
	{ "no_block", case_no_block },
	{ "net_retry", case_net_retry },
	{ "net_gives_up", case_net_gives_up },
	{ "net_busy", case_net_busy },
	{ "net_refused", case_net_refused },
	{ "chunks", case_chunks },
	{ "partial", case_partial },
	{ "retry", case_retry },
	{ "stall", case_stall },
	{ "hard_error", case_hard_error },
	{ "mute", case_mute },
	{ "connect", case_connect },
	{ "connect_timeout", case_connect_timeout },
	{ "connect_retry", case_connect_retry },
	{ "connect_refused", case_connect_refused },
	{ "close", case_close },
	{ "close_linger", case_close_linger },
	{ "reinit_after_break", case_reinit_after_break },
	{ "reinit_after_close", case_reinit_after_close },
};

// Every file-scope variable the header and this file change, as at the start of
// the program: each case starts from a fresh state, as in a process of its own.
// test_netlog.py checks that each such variable is named here.
static void reset(void) {
	hbc_netlog_socket = -1;
	hbc_netlog_lock = LWP_MUTEX_NULL;
	hbc_netlog_prev_out = hbc_netlog_prev_err = NULL;
	hbc_netlog_hooked = hbc_netlog_atexit_set = false;
	hbc_netlog_sent_bytes = hbc_netlog_dropped_bytes = 0;
	hbc_netlog_last_error = 0;
	memset(&hbc_netlog_dotab_out, 0, sizeof(hbc_netlog_dotab_out));
	memset(&hbc_netlog_dotab_err, 0, sizeof(hbc_netlog_dotab_err));

	memset(test_block, 0, sizeof(test_block));
	atexit_calls = 0;
#ifdef NETLOG_TEST_AGENT
	hbc_agent_log_muted = 0;
#endif
	now = 1000000;
	locked = 0;
	console_writes = 0;
	console_bytes = 0;
	devoptab_list[STD_OUT] = devoptab_list[STD_ERR] = &console;
	memset(write_script, 0, sizeof(write_script));
	write_script_len = write_calls = 0;
	write_default = ALL;
	memset(write_sizes, 0, sizeof(write_sizes));
	memset(wire, 0, sizeof(wire));
	wire_len = 0;
	memset(connect_script, 0, sizeof(connect_script));
	connect_script_len = connect_calls = 0;
	net_status = 0;
	memset(startup_script, 0, sizeof(startup_script));
	startup_script_len = startups = 0;
	startup_ms = 0;
	startup_done = 0;
	async_refuse = 0;
	flags_at_connect = 0;
	poll_default = recv_default = 0;
	sock_flags = 2;
	sockets_open = sockets_made = closes = shutdowns = 0;
	connect_on_socket = 0;
	shutdown_how = -1;
	memset(text, 0, sizeof(text));
}

// test CASE...: each case from a fresh state (reset), "ok CASE" after each.
int main(int argc, char **argv) {
	for (int a = 1; a < argc; ++a) {
		size_t i = 0;

		while (i < sizeof(cases) / sizeof(cases[0]) && strcmp(argv[a], cases[i].name))
			++i;
		if (i == sizeof(cases) / sizeof(cases[0])) {
			printf("FAIL unknown case %s\n", argv[a]);
			return 2;
		}
		reset();
		cases[i].fn();
		CHECK(!locked);
		printf("ok %s\n", argv[a]);
	}
	return 0;
}
