/*
 * hbc_netlog.h - an app's stdout and stderr on a PC, over the network.
 * Public domain: copy it and netjoin.h (../netjoin) into your project. Headers
 * only, needs only libogc.
 * README.md has a quick start, the reference and the design notes;
 * examples/minimal is a whole app.
 *
 * On the PC, `python3 tools/hbc.py log` (or `hbc.py run app.dol`) tells the
 * Homebrew Channel its address; HBC leaves it in a 32-byte block in low
 * memory for the next app it starts. The API, in the order an app uses it:
 *
 *   hbc_netlog_init()    once, after any console setup: connects to that PC
 *                        and sends stdout and stderr there as well as to the
 *                        console. 0 when connected; -ENOENT when HBC named
 *                        no PC, else the network's or the connection's error.
 *   printf, fprintf(stderr, ...)
 *   hbc_netlog_stats()   bytes sent, bytes dropped, the error that ended the
 *                        stream (0: none).
 *   hbc_netlog_close()   ends the stream and puts stdout back; exit() calls
 *                        it. Call it before leaving any other way.
 *
 * Do not print from an interrupt handler or an alarm callback: a write takes
 * a mutex. HBC_NETLOG_LAYOUT_ONLY gives only the block (hbc_netlog_block,
 * _check, _valid, _fill), with nothing beyond gctypes.h, for HBC and the agent.
 */

#ifndef HBC_NETLOG_H
#define HBC_NETLOG_H

#include <gctypes.h>

#define HBC_NETLOG_LIB_VERSION "2.2.0"   /* this header; HBC_NETLOG_VERSION is the block's */

/* The block sits just past the reload stub's return-title words, where the
 * next app HBC starts finds it. IOS clears low memory when it boots a title,
 * so HBC also keeps a copy in MEM2 to restore after an app returns to the
 * installed channel. While an app runs that MEM2 is the app's: the agent
 * (hbc_agent.h) writes the copy only as the app stops, and an app without
 * the agent that uses that memory only costs the copy. */
#ifndef HBC_NETLOG_ADDR   /* a host test points it at a buffer */
#define HBC_NETLOG_ADDR 0x80002f20
#endif
#define HBC_NETLOG_KEEP_ADDR 0x91800000
#define HBC_NETLOG_MAGIC 0x4842434e /* 'HBCN' */
#define HBC_NETLOG_VERSION 1
#define HBC_NETLOG_DEFAULT_PORT 4405

typedef struct {
	u32 magic;
	u32 version;
	u32 ip;       /* PC address, network (big-endian) byte order */
	u16 port;
	u16 flags;    /* reserved, 0 */
	u32 check;    /* magic ^ version ^ ip ^ port */
	u32 reserved[3];
} hbc_netlog_block;

/* 32 bytes, or this array's size is -1: a static assert that C and C++ both take. */
typedef char hbc_netlog_block_is_32_bytes[sizeof(hbc_netlog_block) == 32 ? 1 : -1];

static inline u32 hbc_netlog_check(const hbc_netlog_block *b) {
	return b->magic ^ b->version ^ b->ip ^ b->port;
}

/* True when b names a PC: this magic and version, a matching check, a port. */
static inline bool hbc_netlog_valid(const hbc_netlog_block *b) {
	return b->magic == HBC_NETLOG_MAGIC && b->version == HBC_NETLOG_VERSION &&
		   b->check == hbc_netlog_check(b) && b->port;
}

/* Fills b for the PC at ip:port (network byte order), or clears it when port
 * is 0. The caller flushes it from the data cache. */
static inline void hbc_netlog_fill(hbc_netlog_block *b, u32 ip, u16 port) {
	const hbc_netlog_block zero = { 0, 0, 0, 0, 0, 0, { 0, 0, 0 } };   /* every field: C++ warns otherwise */

	*b = zero;
	if (port) {
		b->magic = HBC_NETLOG_MAGIC;
		b->version = HBC_NETLOG_VERSION;
		b->ip = ip;
		b->port = port;
		b->check = hbc_netlog_check(b);
	}
}

#ifndef HBC_NETLOG_LAYOUT_ONLY

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/iosupport.h>
#include <network.h>
#include <ogc/cache.h>
#include <ogc/ipc.h>
#include <ogc/lwp_watchdog.h>
#include <ogc/mutex.h>

#if __has_include("../netjoin/netjoin.h")
#include "../netjoin/netjoin.h"
#else
#include "netjoin.h"   /* copied beside this header */
#endif

/* ---- The API (defined below) ------------------------------------------------ */

/* Connects to the PC HBC named and sends stdout and stderr there too. Returns 0
 * when connected (also when already connected); -ENOENT when there is no
 * valid block (HBC named no PC); -ETIMEDOUT when the network is not up within
 * HBC_NETLOG_INIT_MS, or the PC does not answer HBC_NETLOG_CONNECT_TRIES
 * attempts of HBC_NETLOG_CONNECT_MS each;
 * -ENOMEM when no mutex or no memory for the network start is left; else the
 * last network start-up's error (netjoin_status()'s),
 * net_socket's or the
 * connection's own error (-ECONNREFUSED, -EHOSTUNREACH, ...). Init again after
 * the stream broke reconnects and clears the error. */
static inline s32 hbc_netlog_init(void);
/* What the log did so far: bytes the network accepted, bytes lost after the
 * stream broke, and the error that ended it (0: none). Any pointer may be NULL.
 * Accepted bytes can still be lost if the PC resets the connection; a clean
 * close (hbc_netlog_close) rules that out. */
static inline void hbc_netlog_stats(u32 *sent, u32 *dropped, s32 *last_error);
/* Flushes, sends the end of the stream, waits (at most HBC_NETLOG_LINGER_MS) for
 * the PC to read it and close its end, closes, and puts stdout and stderr back.
 * exit() calls it; safe to call twice. */
static inline void hbc_netlog_close(void);

/* ---- How it works ------------------------------------------------------------- */

/* How long hbc_netlog_init waits for the network (its own start-up, another
 * thread's, and new start-ups after a failed one). After the IOS reload of an
 * app launch, real Wiis took 2-24 s to get their address (libogc alone gives up
 * after 10 s, netjoin does not), and a start-up sometimes failed after 2 s when
 * the next one worked. */
#define HBC_NETLOG_INIT_MS 60000
/* Each connect attempt waits this long for the PC, on a new socket each time. */
#define HBC_NETLOG_CONNECT_MS 2000
#define HBC_NETLOG_CONNECT_TRIES 3
/* IOS poll event for "writable" (libogc does not export it). */
#define HBC_NETLOG_POLLOUT 0x0008
/* ... and for "readable" (POLLRDNORM). */
#define HBC_NETLOG_POLLIN 0x0001
/* IOS's O_NONBLOCK for net_fcntl, which passes flags to IOS as they are
 * (newlib's O_NONBLOCK is 0x4000). */
#define HBC_NETLOG_IOS_NONBLOCK 4

/* Sends that keep returning without progress (0, EAGAIN, out of memory) for this
 * long end the log: the rest is counted as dropped and nothing waits again. The
 * socket is blocking, so a send IOS itself holds (the PC gone without a reset) is
 * not cut off by this; how long IOS holds one is not measured yet. */
#define HBC_NETLOG_STALL_MS 2000
/* hbc_netlog_close waits at most this long, in all, for the PC to read the log
 * and close its end, so exit time stays bounded when the PC is gone. */
#define HBC_NETLOG_LINGER_MS 1500

static s32 hbc_netlog_socket = -1;
static mutex_t hbc_netlog_lock = LWP_MUTEX_NULL;
static const devoptab_t *hbc_netlog_prev_out;
static const devoptab_t *hbc_netlog_prev_err;
static bool hbc_netlog_hooked;     /* stdout/stderr point at the log */
static bool hbc_netlog_atexit_set; /* hbc_netlog_close is registered with atexit */
static u32 hbc_netlog_sent_bytes;
static u32 hbc_netlog_dropped_bytes;
/* The error that ended the stream, 0 while it works. After one, later output is
 * only counted as dropped. */
static s32 hbc_netlog_last_error;

static inline void hbc_netlog_stats(u32 *sent, u32 *dropped, s32 *last_error) {
	if (sent)
		*sent = hbc_netlog_sent_bytes;
	if (dropped)
		*dropped = hbc_netlog_dropped_bytes;
	if (last_error)
		*last_error = hbc_netlog_last_error;
}

/* Called with the lock held. Loops over partial sends, waits (bounded) when the
 * socket or IOS has no room, and counts what it cannot deliver. */
static inline void hbc_netlog_send(const char *ptr, size_t len) {
	s64 stall = 0;       /* start of the current stretch without progress, 0: none */
	s32 res = 0;

	if (hbc_netlog_socket < 0) {
		if (hbc_netlog_last_error)
			hbc_netlog_dropped_bytes += len;
		return;
	}
	while (len > 0) {
		res = net_write(hbc_netlog_socket, ptr, len > 1024 ? 1024 : len);
		if (res > 0) {
			ptr += res;
			len -= res;
			hbc_netlog_sent_bytes += res;
			stall = 0;
			continue;
		}
		/* No room (0, EAGAIN), or net_sendto could not allocate its copy (IPC_ENOMEM).
		 * IPC_ENOMEM is -22, which is also newlib's -EINVAL: a real EINVAL is retried
		 * too, for at most HBC_NETLOG_STALL_MS. */
		if (res == 0 || res == -EAGAIN || res == -ENOMEM || res == IPC_ENOMEM) {
			if (!stall)
				stall = gettime();
			if (ticks_to_millisecs(diff_ticks(stall, gettime())) > HBC_NETLOG_STALL_MS) {
				res = -ETIMEDOUT;
			} else {
				if (res == -EAGAIN || res == 0) {
					struct pollsd sd = { hbc_netlog_socket, HBC_NETLOG_POLLOUT, 0 };
					net_poll(&sd, 1, 100);
				} else {
					usleep(10 * 1000);
				}
				continue;
			}
		}
		/* a hard error, or a stall that ran out: the stream is over */
		hbc_netlog_last_error = res;
		hbc_netlog_dropped_bytes += len;
		net_close(hbc_netlog_socket);
		hbc_netlog_socket = -1;
		return;
	}
}

/* Set by the agent's "Log to PC" switch (hbc_agent.h); absent without it. */
extern volatile int hbc_agent_log_muted __attribute__((weak));

static inline ssize_t hbc_netlog_write(const devoptab_t *prev, struct _reent *r,
									   void *fd, const char *ptr, size_t len) {
	if (prev && prev->write_r)
		prev->write_r(r, fd, ptr, len);
	if (&hbc_agent_log_muted && hbc_agent_log_muted)
		return len;
	LWP_MutexLock(hbc_netlog_lock);
	hbc_netlog_send(ptr, len);
	LWP_MutexUnlock(hbc_netlog_lock);
	return len;
}

static ssize_t hbc_netlog_write_out(struct _reent *r, void *fd, const char *ptr,
									size_t len) {
	return hbc_netlog_write(hbc_netlog_prev_out, r, fd, ptr, len);
}

static ssize_t hbc_netlog_write_err(struct _reent *r, void *fd, const char *ptr,
									size_t len) {
	return hbc_netlog_write(hbc_netlog_prev_err, r, fd, ptr, len);
}

/* name and write_r are set by hbc_netlog_init: C++ has no partial designated
 * initializers before C++20, and warns about them after. */
static devoptab_t hbc_netlog_dotab_out;
static devoptab_t hbc_netlog_dotab_err;

/* Drain, then close. IOS closes a socket with a reset when data is still queued or
 * unread, and a PC that gets a reset drops what it has not read yet: that cut the end
 * off logs. So: send FIN (shutdown the write side only), wait until the PC has read
 * the stream and closed its end (a read returns 0 or an error), then close.
 * The wait is bounded by HBC_NETLOG_LINGER_MS in all. Called with the lock held. */
static inline void hbc_netlog_drain_close(void) {
	s64 start = gettime();
	s32 res;
	char junk[64];

	if (net_shutdown(hbc_netlog_socket, 1 /* SHUT_WR */) >= 0) {
		for (;;) {
			s64 left = HBC_NETLOG_LINGER_MS - ticks_to_millisecs(diff_ticks(start, gettime()));
			struct pollsd sd = { hbc_netlog_socket, HBC_NETLOG_POLLIN, 0 };
			if (left <= 0)
				break;
			res = net_poll(&sd, 1, left > 100 ? 100 : (s32) left);
			if (res < 0)
				break;
			if (res > 0 && net_recv(hbc_netlog_socket, junk, sizeof junk, 0) <= 0)
				break;               /* EOF or reset: the PC is done */
		}
	}
	net_close(hbc_netlog_socket);
	hbc_netlog_socket = -1;
}

static inline void hbc_netlog_close(void) {
	if (!hbc_netlog_hooked)
		return;
	fflush(stdout);
	fflush(stderr);
	LWP_MutexLock(hbc_netlog_lock);
	devoptab_list[STD_OUT] = hbc_netlog_prev_out;
	devoptab_list[STD_ERR] = hbc_netlog_prev_err;
	hbc_netlog_hooked = false;
	if (hbc_netlog_socket >= 0)
		hbc_netlog_drain_close();
	LWP_MutexUnlock(hbc_netlog_lock);
}

/* Connect without blocking past HBC_NETLOG_CONNECT_MS, even when a firewall
 * silently drops the connection attempt. */
static inline s32 hbc_netlog_connect(s32 s, struct sockaddr_in *sa) {
	s64 start = gettime();
	s32 flags = net_fcntl(s, F_GETFL, 0);
	s32 res;

	if (flags >= 0)
		net_fcntl(s, F_SETFL, flags | HBC_NETLOG_IOS_NONBLOCK);

	for (;;) {
		res = net_connect(s, (struct sockaddr *) sa, sizeof(*sa));
		if (res == 0 || res == -EISCONN) {
			res = 0;
			break;
		}
		if (res != -EINPROGRESS && res != -EALREADY)
			break;
		if (ticks_to_millisecs(diff_ticks(start, gettime())) > HBC_NETLOG_CONNECT_MS) {
			res = -ETIMEDOUT;
			break;
		}
		{
			struct pollsd sd = { s, HBC_NETLOG_POLLOUT, 0 };
			net_poll(&sd, 1, 100);
		}
	}

	/* Blocking sends: IOS can misreport a non-blocking send to a full buffer. */
	if (flags >= 0)
		net_fcntl(s, F_SETFL, flags & ~HBC_NETLOG_IOS_NONBLOCK);
	return res;
}

static inline s32 hbc_netlog_init(void) {
	hbc_netlog_block block;
	struct sockaddr_in sa;
	s64 start;
	s32 res, s, tries;

	if (hbc_netlog_socket >= 0)
		return 0;

	DCInvalidateRange((void *) HBC_NETLOG_ADDR, sizeof(block));
	memcpy(&block, (const void *) HBC_NETLOG_ADDR, sizeof(block));
	if (!hbc_netlog_valid(&block))
		return -ENOENT;

	/* Start the network, or wait for a start-up in progress, and start it again
	 * after a failed one: HBC named this PC, so the network is expected to come
	 * up. The agent's start, if it is linked in, is the same one (netjoin.h). */
	start = gettime();
	while ((res = netjoin_status()) != 0) {
		if (ticks_to_millisecs(diff_ticks(start, gettime())) >= HBC_NETLOG_INIT_MS)
			return res == -EBUSY ? -ETIMEDOUT : res;
		/* A refusal (no memory left, IOS stuck) will not change by waiting. */
		if (res != -EBUSY && (s = netjoin_start()) < 0)
			return s;
		usleep(50 * 1000);
	}

	if (hbc_netlog_lock == LWP_MUTEX_NULL && LWP_MutexInit(&hbc_netlog_lock, false) < 0)
		return -ENOMEM;

	memset(&sa, 0, sizeof(sa));
	sa.sin_family = AF_INET;
	sa.sin_len = sizeof(sa);
	sa.sin_port = block.port;
	sa.sin_addr.s_addr = block.ip;
	/* A connect that is not answered is tried again on a new socket, which sends
	 * a new SYN at once: just after the start-up a real Wii's first SYNs can go
	 * unanswered for over 2 s where a later one gets through. */
	for (tries = 1;; ++tries) {
		res = net_socket(AF_INET, SOCK_STREAM, IPPROTO_IP);
		if (res < 0)
			return res;
		s = hbc_netlog_connect(res, &sa);
		if (s == 0)
			break;
		net_close(res);
		if (s != -ETIMEDOUT || tries == HBC_NETLOG_CONNECT_TRIES)
			return s;
	}
	hbc_netlog_socket = res;
	hbc_netlog_last_error = 0;

	/* Still hooked after the stream broke: devoptab_list already points at
	 * the log, which must not become its own "previous" output. */
	if (!hbc_netlog_hooked) {
		hbc_netlog_dotab_out.name = hbc_netlog_dotab_err.name = "hbclog";
		hbc_netlog_dotab_out.write_r = hbc_netlog_write_out;
		hbc_netlog_dotab_err.write_r = hbc_netlog_write_err;
		hbc_netlog_prev_out = devoptab_list[STD_OUT];
		hbc_netlog_prev_err = devoptab_list[STD_ERR];
		devoptab_list[STD_OUT] = &hbc_netlog_dotab_out;
		devoptab_list[STD_ERR] = &hbc_netlog_dotab_err;
		setvbuf(stdout, NULL, _IONBF, 0);
		setvbuf(stderr, NULL, _IONBF, 0);
		hbc_netlog_hooked = true;
	}
	/* The reload stub drops the socket without a FIN, so close it first. */
	if (!hbc_netlog_atexit_set)
		hbc_netlog_atexit_set = atexit(hbc_netlog_close) == 0;
	return 0;
}

#endif /* HBC_NETLOG_LAYOUT_ONLY */

#endif /* HBC_NETLOG_H */
