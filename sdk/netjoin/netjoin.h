/*
 * netjoin.h - a network start that waits for a slow Wi-Fi.
 * Public domain: copy it into your project. Header only, needs only libogc.
 * README.md has a quick start, the reference and the design notes.
 *
 * libogc's net_init() closes the network when the Wii has no address about
 * 10 s after the start; a join that works can take over 20 s. netjoin makes
 * the same IOS calls on handles of its own, waits up to 60 s for the address,
 * and only then calls libogc's net_init_async(), which finds it at once.
 *
 *   netjoin_start()    begins; use it where you called net_init_async()
 *   netjoin_status()   call it every 50 ms or so: it does the work.
 *                      -EBUSY: still going; 0: the network is up; else an error
 *   netjoin_stop()     cancels, or closes the network; instead of net_deinit()
 *   netjoin_info()     what it is doing now, for a screen or a log
 *   netjoin_lost()     once up: has the Wii lost its address since?
 *
 * No thread, no callback into the app. Any thread may call these, never an
 * interrupt handler. Everything linked into one app shares one start.
 */

#ifndef NETJOIN_H
#define NETJOIN_H

#include <errno.h>
#include <string.h>
#include <unistd.h>

#include <gctypes.h>
#include <network.h>
#include <ogc/ios.h>
#include <ogc/ipc.h>
#include <ogc/lwp_watchdog.h>

#define NETJOIN_VERSION "1.1.0"

/* An address may take this long, from the end of the socket start-up. */
#define NETJOIN_ADDRESS_MS 60000
/* One IOS call may take this long; after that netjoin_status() is NETJOIN_HUNG. */
#define NETJOIN_CALL_MS 30000
/* But this long for WiiConnect24's start-up: IOS starts the network inside that
 * call, about 2 s as a rule, over 30 s once in 10 joins of one Wii. */
#define NETJOIN_KD_MS 60000
/* netjoin_stop() returns after this, done or not. */
#define NETJOIN_STOP_MS 1000
/* netjoin_lost() asks IOS for the address this often, and an address that has
 * been missing for this long is lost. */
#define NETJOIN_WATCH_MS 5000
#define NETJOIN_GONE_MS 30000

/* IOS did not answer. netjoin makes no IOS call until it does. */
#define NETJOIN_HUNG (-9999)

/* What netjoin is doing, in order. */
enum {
	NETJOIN_IDLE,        /* nothing: not started, stopped or failed */
	NETJOIN_OTHER,       /* waits for a net_init() someone else began */
	NETJOIN_NCD_OPEN,    /* the network manager; not there just after an IOS reload */
	NETJOIN_LINK,        /* its link status */
	NETJOIN_TOP_OPEN,    /* the socket device */
	NETJOIN_KD_OPEN,     /* WiiConnect24's start-up, three steps */
	NETJOIN_KD_START,
	NETJOIN_KD_CLOSE,
	NETJOIN_SOCKETS,     /* the socket start-up */
	NETJOIN_ADDRESS,     /* waits for an address: the slow part */
	NETJOIN_NCD_CLOSE,
	NETJOIN_LIBOGC,      /* has one; libogc's own start runs */
	NETJOIN_UP,
	NETJOIN_CLOSING      /* after a stop or an error, or an old handle before a start */
};

typedef struct {
	int step;            /* NETJOIN_IDLE... */
	s32 link;            /* NCD's link status: 3 wired, 4 Wi-Fi down, 5 Wi-Fi up; < 0 unknown.
	                      * 4 during a join is normal: IOS tries again by itself */
	u32 ms;              /* since the start; stops when it is up or has failed */
	u32 address_ms;      /* of those, waiting for the address */
	u32 ip;              /* the address it came up with, 0 before that */
	s32 error;           /* why the last start failed, 0 if it did not */
} netjoin_report;

/* ---- The API (defined below) ------------------------------------------------ */

/* Begins a start, unless one is running or the network is up. 0, or
 * NETJOIN_HUNG, or -ENOMEM. */
static inline s32 netjoin_start(void);
/* Moves the start on and says how it is: 0 when libogc's network is up, -EBUSY
 * while it is starting or closing, else the error: -ETIMEDOUT (no address in
 * NETJOIN_ADDRESS_MS), NETJOIN_HUNG, or IOS's or net_init_async()'s own. Takes at
 * most about 5 ms. With no start of netjoin's it is net_get_status(). */
static inline s32 netjoin_status(void);
/* Cancels a start or closes the network (net_deinit()). 0, or -EBUSY when IOS
 * has not answered within NETJOIN_STOP_MS: call it again, or give up. */
static inline s32 netjoin_stop(void);
/* What it is doing. Makes no call and does not move the start on. */
static inline void netjoin_info(netjoin_report *r);
/* True once the network is up but its address has changed, or has been missing for
 * NETJOIN_GONE_MS: netjoin_stop(), then start again. Call it as often as you like,
 * at least every few seconds: it never waits, asks IOS every NETJOIN_WATCH_MS at
 * most, and gives the last answer. False while starting or stopped. */
static inline bool netjoin_lost(void);

/* ---- How it works ------------------------------------------------------------- */

typedef struct {
	volatile u32 lock;
	int step;
	bool sent;                 /* an IOS call is out; its answer sets done and res */
	volatile bool done;
	volatile s32 res;
	bool hung, stop, again;    /* again: start once more after the closing */
	bool ask, lost;            /* netjoin_lost(): ask IOS now; the verdict */
	s32 ios;                   /* the IOS the handles are from */
	s32 ncd, top, kd;          /* IOS handles, -1 when closed */
	/* IOS's answers and the ioctlv vector, 0x20 bytes each, in a block of
	 * their own. Never inside this struct: libogc drops the cache lines of
	 * both when the answer comes (DCInvalidateRange), and with them any
	 * write to a neighbour that had not reached memory yet. A real Wii then
	 * loses the unlock; Dolphin's default CPU cache does not show it. */
	s32 *buf;
	ioctlv *v;
	u64 start_at, step_at, call_at, address_at, pause_at;   /* 0: not yet, no pause */
	u64 asked_at, gone_at;     /* netjoin_lost(): 0: the address is there */
	netjoin_report r;
} netjoin_state;

/* Weak, so that every file and library of an app that includes this header has
 * the same one. The number changes with the layout. */
__attribute__((weak, aligned(32))) netjoin_state netjoin_shared_2;

static inline u32 netjoin_since(u64 t) {
	return ticks_to_millisecs(diff_ticks(t, gettime()));
}

static inline bool netjoin_trylock(netjoin_state *s) {
	return !__sync_lock_test_and_set(&s->lock, 1);
}

static inline void netjoin_lock(netjoin_state *s) {
	while (!netjoin_trylock(s))
		usleep(100);
}

static inline void netjoin_unlock(netjoin_state *s) {
	__sync_lock_release(&s->lock);
}

/* In the IPC interrupt. */
static inline s32 netjoin_answer(s32 res, void *arg) {
	netjoin_state *s = (netjoin_state *) arg;

	s->res = res;
	s->done = true;
	return 0;
}

static inline void netjoin_go(netjoin_state *s, int step) {
	s->step = step;
	s->step_at = gettime();
}

static inline void netjoin_begin(netjoin_state *s) {
	/* top can still be open here, from before an app's net_deinit():
	 * netjoin_libogc() closes it. */
	s->ask = s->lost = false;
	s->address_at = s->pause_at = s->gone_at = 0;
	s->start_at = s->asked_at = gettime();
	memset(&s->r, 0, sizeof(s->r));
	s->r.link = -1;
	netjoin_go(s, net_get_status() == 0 ? NETJOIN_UP : NETJOIN_OTHER);
}

/* The clocks stop here, at the end of a start. */
static inline void netjoin_ended(netjoin_state *s) {
	s->r.ms = netjoin_since(s->start_at);
	if (s->address_at && !s->r.address_ms)
		s->r.address_ms = netjoin_since(s->address_at);
}

static inline void netjoin_fail(netjoin_state *s, s32 err) {
	netjoin_ended(s);
	s->r.error = err;
	netjoin_go(s, NETJOIN_CLOSING);
}

/* The answer to netjoin_lost()'s question. */
static inline void netjoin_watched(netjoin_state *s, s32 res) {
	u32 ip = res < 0 && res > -1024 ? 0 : (u32) res;

	if (s->top < 0) {                     /* someone else's net_init(): our handle first */
		if (res >= 0)
			s->top = res;
	} else if (ip && (ip == s->r.ip || !s->r.ip)) {
		s->r.ip = ip;
		s->gone_at = 0;
	} else if (ip) {
		s->lost = true;
	} else if (s->r.ip) {                 /* never seen one: no verdict */
		if (!s->gone_at)
			s->gone_at = gettime();
		s->lost |= netjoin_since(s->gone_at) >= NETJOIN_GONE_MS;
	}
}

/* How long the step's call, or libogc's start with the same call in it, may take. */
static inline u32 netjoin_limit(const netjoin_state *s) {
	return s->step == NETJOIN_KD_START || s->step == NETJOIN_OTHER || s->step == NETJOIN_LIBOGC
		? NETJOIN_KD_MS : NETJOIN_CALL_MS;
}

/* An IOS call's answer: where to go next. */
static inline void netjoin_reply(netjoin_state *s, s32 res) {
	switch (s->step) {
	case NETJOIN_NCD_OPEN:
		if (res == -6 && netjoin_since(s->step_at) < NETJOIN_CALL_MS) {   /* not there yet */
			s->pause_at = gettime();
		} else if (res < 0) {
			netjoin_fail(s, res);
		} else {
			s->ncd = res;
			netjoin_go(s, NETJOIN_LINK);
		}
		break;
	case NETJOIN_LINK:
		/* Only told, never a reason to stop: a link can drop and come back. */
		s->r.link = res < 0 ? res : s->buf[0] < 0 ? s->buf[0] : s->buf[1];
		netjoin_go(s, s->address_at ? NETJOIN_ADDRESS : NETJOIN_TOP_OPEN);
		break;
	case NETJOIN_TOP_OPEN:
		s->top = res < 0 ? -1 : res;
		if (res < 0)
			netjoin_fail(s, res);
		else
			netjoin_go(s, NETJOIN_KD_OPEN);
		break;
	case NETJOIN_KD_OPEN:
		s->kd = res < 0 ? -1 : res;
		if (res < 0)
			netjoin_fail(s, res);
		else
			netjoin_go(s, NETJOIN_KD_START);
		break;
	case NETJOIN_KD_START:
		if (res >= 0)
			res = s->buf[0];
		if (res == -29 && netjoin_since(s->step_at) < NETJOIN_CALL_MS)   /* busy, as libogc */
			s->pause_at = gettime();
		else if (res < 0 && res != -15)   /* -15: already started */
			netjoin_fail(s, res);
		else
			netjoin_go(s, NETJOIN_KD_CLOSE);
		break;
	case NETJOIN_KD_CLOSE:
		netjoin_go(s, NETJOIN_SOCKETS);
		break;
	case NETJOIN_SOCKETS:
		if (res < 0) {
			netjoin_fail(s, res);
		} else {
			s->address_at = gettime();
			netjoin_go(s, NETJOIN_ADDRESS);
		}
		break;
	case NETJOIN_ADDRESS:
		if (res < 0 && res > -1024) {     /* an error, not 255.255.252.0 and up */
			netjoin_fail(s, res);
		} else if (res) {
			s->r.ip = res;
			s->r.address_ms = netjoin_since(s->address_at);
			netjoin_go(s, NETJOIN_NCD_CLOSE);
		} else if (netjoin_since(s->address_at) >= NETJOIN_ADDRESS_MS) {
			netjoin_fail(s, -ETIMEDOUT);
		} else {
			s->pause_at = gettime();
			netjoin_go(s, NETJOIN_LINK);
		}
		break;
	case NETJOIN_NCD_CLOSE:
		netjoin_go(s, NETJOIN_LIBOGC);
		if (!s->stop && (res = net_init_async(NULL, NULL)) < 0 && res != -EBUSY)
			netjoin_fail(s, res);
		break;
	case NETJOIN_UP:
		netjoin_watched(s, res);
		break;
	default:                              /* closing: the next handle */
		break;
	}
}

/* libogc's start, ours or someone else's. True when there is more to do now. */
static inline bool netjoin_libogc(netjoin_state *s) {
	s32 res = net_get_status();

	if (res == -EBUSY) {
		s->hung = netjoin_since(s->step_at) >= netjoin_limit(s);
		return false;
	}
	s->hung = false;
	if (res == 0) {
		netjoin_ended(s);
		netjoin_go(s, NETJOIN_UP);        /* top stays open: README.md, Design notes */
		return false;
	}
	if (s->step == NETJOIN_OTHER) {
		s->again = s->top >= 0;           /* the last start's: close it, then begin */
		netjoin_go(s, s->again ? NETJOIN_CLOSING : NETJOIN_NCD_OPEN);
	} else if (res == -ETIMEDOUT && netjoin_since(s->address_at) < NETJOIN_ADDRESS_MS) {
		s->r.ip = s->r.address_ms = 0;    /* the address went away again */
		netjoin_go(s, NETJOIN_NCD_OPEN);
	} else
		netjoin_fail(s, res);
	return true;
}

/* Makes the step's IOS call. True when there is more to do now. */
static inline bool netjoin_call(netjoin_state *s) {
	static const char ncd_name[] __attribute__((aligned(32))) = "/dev/net/ncd/manage";
	static const char top_name[] __attribute__((aligned(32))) = "/dev/net/ip/top";
	static const char kd_name[] __attribute__((aligned(32))) = "/dev/net/kd/request";
	s32 *fd, res;

	if (s->step == NETJOIN_IDLE || (s->step == NETJOIN_UP && !s->ask))
		return false;
	if (s->step == NETJOIN_OTHER || s->step == NETJOIN_LIBOGC)
		return netjoin_libogc(s);
	if (s->step == NETJOIN_CLOSING && s->ncd < 0 && s->kd < 0 && s->top < 0) {
		s->step = NETJOIN_IDLE;
		if (s->again)
			netjoin_begin(s);
		s->again = false;
		return s->step != NETJOIN_IDLE;
	}
	if (s->pause_at && s->step != NETJOIN_CLOSING && netjoin_since(s->pause_at) < 100)
		return false;
	s->pause_at = 0;

	s->call_at = gettime();
	s->done = false;
	s->sent = true;
	switch (s->step) {
	case NETJOIN_NCD_OPEN:
		res = IOS_OpenAsync(ncd_name, 0, netjoin_answer, s);
		break;
	case NETJOIN_LINK:
		memset(s->buf, 0, 0x20);
		s->v[0].data = s->buf;
		s->v[0].len = 0x20;
		res = IOS_IoctlvAsync(s->ncd, 7, 0, 1, s->v, netjoin_answer, s);
		break;
	case NETJOIN_TOP_OPEN:
		res = IOS_OpenAsync(top_name, 0, netjoin_answer, s);
		break;
	case NETJOIN_KD_OPEN:
		res = IOS_OpenAsync(kd_name, 0, netjoin_answer, s);
		break;
	case NETJOIN_KD_START:
		memset(s->buf, 0, 0x20);
		res = IOS_IoctlAsync(s->kd, 6, NULL, 0, s->buf, 0x20, netjoin_answer, s);
		break;
	case NETJOIN_SOCKETS:
		res = IOS_IoctlAsync(s->top, 31, NULL, 0, NULL, 0, netjoin_answer, s);
		break;
	case NETJOIN_UP:                      /* netjoin_lost() */
		s->ask = false;
		s->asked_at = s->call_at;
		if (s->top < 0) {
			res = IOS_OpenAsync(top_name, 0, netjoin_answer, s);
			break;
		}
		/* fall through */
	case NETJOIN_ADDRESS:
		res = IOS_IoctlAsync(s->top, 16, NULL, 0, NULL, 0, netjoin_answer, s);
		break;
	default:                              /* KD_CLOSE, NCD_CLOSE, CLOSING */
		fd = s->kd >= 0 ? &s->kd : s->ncd >= 0 ? &s->ncd : &s->top;
		res = IOS_CloseAsync(*fd, netjoin_answer, s);
		*fd = -1;
		break;
	}
	if (res < 0) {                        /* not sent: no answer will come */
		s->res = res;
		s->done = true;
	}
	return true;
}

/* One step. True when there is more to do now, or an answer is due. */
static inline bool netjoin_advance(netjoin_state *s) {
	bool more = false;

	if (!netjoin_trylock(s))
		return false;                     /* another thread is at it */
	if (s->sent && !s->done) {
		s->hung = netjoin_since(s->call_at) >= netjoin_limit(s);
		more = !s->hung;
	} else {
		if (s->sent) {
			s->sent = s->hung = false;
			netjoin_reply(s, s->res);
		}
		if (s->ios != IOS_GetVersion()) {
			/* The first call, or the app reloaded IOS: numbers of the old one,
			 * which can be another device's by now, are not closed. */
			s->ios = IOS_GetVersion();
			s->ncd = s->top = s->kd = -1;
		}
		if (s->stop) {
			if (s->step != NETJOIN_IDLE)
				netjoin_go(s, NETJOIN_CLOSING);
			s->stop = s->hung = false;
		}
		more = netjoin_call(s);
	}
	netjoin_unlock(s);
	return more;
}

static inline s32 netjoin_status(void) {
	netjoin_state *s = &netjoin_shared_2;
	u64 t = gettime();
	s32 res;

	while (netjoin_advance(s) && netjoin_since(t) < 5)
		if (s->sent && !s->done)
			usleep(1000);
	if (s->hung)
		return NETJOIN_HUNG;
	if (s->step != NETJOIN_IDLE && s->step != NETJOIN_UP)
		return -EBUSY;
	res = net_get_status();
	return res < 0 && res != -EBUSY && s->r.error ? s->r.error : res;
}

static inline s32 netjoin_start(void) {
	netjoin_state *s = &netjoin_shared_2;
	s32 res = 0;

	netjoin_status();                     /* a late answer may have come */
	netjoin_lock(s);
	if (!s->buf) {
		s32 heap = iosCreateHeap(1024);

		if (heap >= 0)
			s->buf = (s32 *) iosAlloc(heap, 0x40);
		if (s->buf)
			s->v = (ioctlv *) (s->buf + 8);
	}
	if (!s->buf)
		res = -ENOMEM;
	else if (s->hung)
		res = NETJOIN_HUNG;
	else if (s->stop || s->step == NETJOIN_CLOSING)
		s->again = true;
	else if (s->step == NETJOIN_IDLE || (s->step == NETJOIN_UP && net_get_status() != 0))
		netjoin_begin(s);
	netjoin_unlock(s);
	return res;
}

static inline s32 netjoin_stop(void) {
	netjoin_state *s = &netjoin_shared_2;
	u64 t = gettime();

	netjoin_lock(s);
	s->stop = s->step != NETJOIN_IDLE;
	s->again = false;
	netjoin_unlock(s);
	do {
		while (netjoin_advance(s) && !(s->sent && !s->done))
			;
		/* net_deinit() waits for libogc's own start without a limit, so not
		 * while one runs. */
		if (s->step == NETJOIN_IDLE && !s->stop && net_get_status() != -EBUSY) {
			net_deinit();
			s->r.error = 0;
			return 0;
		}
		usleep(1000);
	} while (netjoin_since(t) < NETJOIN_STOP_MS);
	return -EBUSY;
}

static inline bool netjoin_lost(void) {
	netjoin_state *s = &netjoin_shared_2;

	if (s->step != NETJOIN_UP || net_get_status() != 0)
		return false;
	if (netjoin_since(s->asked_at) >= NETJOIN_WATCH_MS)
		s->ask = true;
	netjoin_advance(s);
	return s->step == NETJOIN_UP && s->lost;
}

static inline void netjoin_info(netjoin_report *r) {
	netjoin_state *s = &netjoin_shared_2;

	*r = s->r;
	r->step = s->step;
	if (s->step == NETJOIN_LINK && s->address_at)
		r->step = NETJOIN_ADDRESS;        /* it asks for both in turn */
	if (s->step != NETJOIN_IDLE && s->step != NETJOIN_UP && s->step != NETJOIN_CLOSING) {
		r->ms = netjoin_since(s->start_at);
		if (s->address_at && !r->address_ms)
			r->address_ms = netjoin_since(s->address_at);
	}
}

#endif /* NETJOIN_H */
