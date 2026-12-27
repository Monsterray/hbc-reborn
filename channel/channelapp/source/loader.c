#include <sys/errno.h>
#include <malloc.h>
#include <string.h>
#include <stdio.h>
#include <unistd.h>
#include <fcntl.h>

#include <ogcsys.h>
#include <network.h>
#include <ogc/lwp_watchdog.h>
#include <ogc/machine/processor.h>
#include <ogc/cond.h>
#include <zlib.h>

#include "../config.h"
#include "../build_tag.h"
#include "blob.h"
#include "tcp.h"
#include "appentry.h"
#include "apprun.h"
#include "manage.h"
#include "dialogs.h"
#include "i18n.h"
#include "panic.h"

#include "loader.h"
#include "../../../sdk/netjoin/netjoin.h"
#include "netinit.h"
#include "netrecovery.h"
#include "devfile.h"
#include "devnet.h"
#include "leave.h"
#include "bootlog.h"
#include "usbstart.h"
#include "discover.h"
#include "zmem.h"

#define USBGECKO_RETRIES 1000

static const char *text_err_read;
static const char *text_err_receive;
static const char *text_err_uncompress;
static const char *text_err_invalid_bin;
static const char *text_extract_zip;
static const char *text_err_invalid_zip;
static const char *text_err_extract_zip;
static const char *text_warn_overwrite;
static const char *text_err_oom;

static inline u16 buf_u16(const u8 *buf, u8 pos) {
	return (buf[pos] << 8) | buf[pos + 1];
}

static inline u32 buf_u32(const u8 *buf, u8 pos) {
	return (buf[pos] << 24) | (buf[pos + 1] << 16) |
			(buf[pos + 2] << 8) | buf[pos + 3];
}

// gecko handshake thread

static lwp_t ld_gecko_thread;
static u8 ld_gecko_stack[LD_THREAD_STACKSIZE] ATTRIBUTE_ALIGN (32);

typedef enum {
	LDGECKOCMD_IDLE = 0,
	LDGECKOCMD_EXIT,
	LDGECKOCMD_POLL,

} ld_gecko_cmd;

typedef struct {
	bool running;
	bool handshaked;
	ld_gecko_cmd cmd;
	u32 data_len;
	u32 data_len_un;
	u16 args_len;
	mutex_t cmutex;
	cond_t cond;
} ld_gecko_arg;

static void * ld_gecko_func (void *arg) {
	ld_gecko_arg *ta = (ld_gecko_arg *) arg;
	u8 buf[16];
	u8 left;
	int res;
	s64 t;
	u16 wiiload_version;

	ta->running = true;

	LWP_MutexLock (ta->cmutex);
	while (true) {
		usb_flush(USBGECKO_CHANNEL);

		while (ta->cmd == LDGECKOCMD_IDLE)
			LWP_CondWait(ta->cond, ta->cmutex);

		if (ta->cmd == LDGECKOCMD_EXIT)
			break;

		ta->cmd = LDGECKOCMD_IDLE;

		ta->handshaked = false;

		left = 16;
		t = gettime ();
		while (left) {
			res = usb_recvbuffer_safe_ex(USBGECKO_CHANNEL, &buf[16 - left],
										left, USBGECKO_RETRIES);

			if (res) {
				left -= res;

				continue;
			}

			if (ticks_to_millisecs (diff_ticks (t, gettime ())) > LD_TIMEOUT)
				break;
		}

		if (left)
			continue;

		wiiload_version = buf_u16(buf, 4);
		ta->args_len = buf_u16(buf, 6);
		ta->data_len = buf_u32(buf, 8);
		ta->data_len_un = buf_u32(buf, 12);

		if (strncmp((char *) buf, "HAXX", 4) ||
				(wiiload_version < WIILOAD_MIN_VERSION) ||
				(ta->args_len > ARGS_MAX_LEN) ||
				(!ta->data_len || ta->data_len > LD_MAX_SIZE) ||
				(ta->data_len_un > LD_MAX_SIZE)) {
			continue;
		}

		gprintf_enable(0);

		ta->handshaked = true;
	}

	LWP_MutexUnlock (ta->cmutex);

	gprintf("gecko handshake thread done\n");

	ta->running = false;
	return NULL;
}

// tcp handshake thread

static lwp_t ld_tcp_thread;
static u8 ld_tcp_stack[LD_THREAD_STACKSIZE] ATTRIBUTE_ALIGN (32);

typedef enum {
	LDTCPCMD_IDLE = 0,
	LDTCPCMD_EXIT,
	LDTCPCMD_INIT,
	LDTCPCMD_ACCEPT
} ld_tcp_cmd;

typedef enum {
	LDTCPS_UNINITIALIZED = 0,
	LDTCPS_INITIALIZING,
	LDTCPS_INITIALIZED
} ld_tcp_state;

typedef struct {
	bool running;
	ld_tcp_cmd cmd;
	ld_tcp_state state;
	bool handshaked;
	u16 args_len;
	u32 data_len;
	u32 data_len_un;
	int s;
	char *client;
	mutex_t cmutex;
	cond_t cond;
} ld_tcp_arg;

// Times the network came up (HBCS "net_starts": a restart adds one).
static volatile u32 net_starts;
// UDP discovery (HBCU) on the Wiiload port; reopened with each network start.
static s32 discover_fd = -1;
static u64 discover_closed_at;

static void discover_stop(void) {
	if (discover_fd >= 0) {
		net_close(discover_fd);
		discover_fd = -1;
	}
}

// Opens it, and after an error opens it again every 5 s: hbc.py find would
// otherwise miss this Wii until the next network start.
static void discover_run(u32 mask) {
	s32 res;

	if (discover_fd < 0) {
		if (discover_closed_at &&
				ticks_to_millisecs(diff_ticks(discover_closed_at, gettime())) < 5000)
			return;
		res = discover_fd = discover_open();
	} else {
		res = discover_poll(discover_fd, mask, "Homebrew Channel", false);
	}
	if (res < 0) {
		gprintf("discovery failed: %d\n", res);
		discover_stop();
		discover_fd = -1;
		discover_closed_at = gettime();
	}
}

// The menu watches these calls too.
static void discover_watched(u32 mask) {
	s64 t = tcp_call_begin(TCP_CALL_MS);

	discover_run(mask);
	tcp_call_end("discover", t);
}

// Restart and stop requests, read by the worker even while a busy start
// holds its mutex: the menu never waits on that mutex for them.
static volatile bool tcp_restart, tcp_stop;
// A start was cancelled by a restart or stop, or IOS did not answer one of its
// calls: that call may still be running.
static bool start_cancelled;
// For loader_net_trouble(): starts that failed in a row, IOS not answering
// (until it does after all), and the link status IOS gave.
static volatile u32 net_fails;
static volatile bool net_hung;
static volatile s32 net_link;

_Static_assert(HBC_NET_CLEANUP_AFTER_START_TIMEOUT_MS > NETJOIN_KD_MS,
			   "a cleanup must outwait netjoin's slowest call");

// Closing the network waits for IOS. The menu watches it from
// outside (netrecovery.c), so a cleanup that never returns can be escaped.
// The listener, if *listener holds one, is closed inside the watch too:
// net_close() waits on IOS as well, and a Restart used to close it first,
// where a hang had no watchdog at all.
static void tcp_net_deinit (const char *reason, int *listener) {
	(void) reason;
	// A restart (or exit) cancels a start between its IOS calls, and the
	// cleanup then waits for the one in flight. That one may take up to 60 s,
	// so the 5 s cleanup watchdog would reload HBC for a slow IOS that is not
	// hung. After a cancelled start the watchdog gets those 60 s; any other
	// cleanup keeps 5 s.
	if (start_cancelled) {
		start_cancelled = false;
		netrecovery_cleanup_begin_after_start();
	} else {
		netrecovery_cleanup_begin();
	}
	// Every path that closes the network stops discovery first: its socket
	// belongs to the stack that netjoin_stop() takes down. Inside the watchdog,
	// because net_close() waits on IOS too.
	discover_stop();
	if (listener && *listener >= 0) {
		net_close(*listener);
		*listener = -1;
	}
#ifdef HBC_TEST_STUCK_NET_CLEANUP
	// Test builds only: a restart's cleanup never returns, holding the mutex.
	if (!strcmp(reason, "Restart"))
		for (;;) usleep(50 * 1000);
#endif
	// For as long as it takes, a second at a time: the menu's watchdog ends it.
	while (netjoin_stop() < 0)
		;
	net_hung = false;
	netrecovery_cleanup_complete();
}

void loader_net_trouble (netreload_trouble *t) {
	t->fails = net_fails;
	t->hung = net_hung;
	t->no_config = net_link == 2;   // NCD: none set up
}

void loader_net_hung (void) {
	net_hung = true;
}

u32 loader_net_starts (void) {
	return net_starts;
}

static void * ld_tcp_func (void *arg) {
	ld_tcp_arg *ta = (ld_tcp_arg *) arg;
	int s = -1, sn;
	struct sockaddr_in sa;
	u32 mask, len_sa;
	s32 res;
	u8 buf[16];
	u16 wiiload_version;

	mask = 0;

	ta->running = true;
	bootlog_thread("net");
	tcp_measure_this_thread();
	LWP_MutexLock (ta->cmutex);

	ta->cmd = LDTCPCMD_INIT;
	ta->state = LDTCPS_UNINITIALIZED;
	ta->handshaked = false;

	while (true) {
		while (ta->cmd == LDTCPCMD_IDLE && !tcp_stop && !tcp_restart)
			LWP_CondWait(ta->cond, ta->cmutex);

		ta->handshaked = false;

		if (tcp_stop || ta->cmd == LDTCPCMD_EXIT) {
			break;
		}

		if (tcp_restart) {
			// HOME > HBC > Restart network, also during a busy start: IOS
			// drops the connection and joins the network again, as at boot.
			u32 level;
			_CPU_ISR_Disable(level);
			tcp_restart = false;
			_CPU_ISR_Restore(level);
			gprintf ("reinit net\n");
			hlog("Network: restarting\n");
			tcp_net_deinit("Restart", &s);
			ta->state = LDTCPS_UNINITIALIZED;
			ta->cmd = LDTCPCMD_INIT;
		}

		if (ta->cmd == LDTCPCMD_INIT) {
			ta->cmd = LDTCPCMD_IDLE;

			ta->state = LDTCPS_INITIALIZING;

			// Restart and stop are seen every 50 ms, so a slow start never
			// holds the worker, or an app launch.
			res = BOOTLOG("netjoin_start", netjoin_start());
			if (!res)
				res = BOOTLOG("net_init (wait)", netinit_wait(&tcp_stop, &tcp_restart));
			// Its IOS call may still be out: the cleanup waits for that.
			if (res == -ECANCELED || res == NETJOIN_HUNG)
				start_cancelled = true;
			{
				netjoin_report r;

				netjoin_info(&r);
				net_link = r.link;
			}

#ifdef HBC_TEST_INIT_FAILURE
			// Test builds only: the first start that succeeds is failed instead,
			// or with -DHBC_TEST_INIT_FAILURE=2 every one.
			static bool injected_init_failure;
			if ((!injected_init_failure || HBC_TEST_INIT_FAILURE == 2) && res >= 0) {
				injected_init_failure = true;
				res = -ETIMEDOUT;
			}
#endif
			if (res < 0) {
				gprintf ("net_init failed: %d\n", res);
				hlog("Network: no connection (%d), trying again\n", (int) res);
				// Clean up the half-started stack before the menu's retry; a
				// cancelled start is cleaned up by the restart or exit above.
				if (res != -ECANCELED) {
					net_fails++;
					net_hung = res == NETJOIN_HUNG;
					netrecovery_request();
					tcp_net_deinit("Failed INIT", NULL);
				}
				ta->state = LDTCPS_UNINITIALIZED;
				continue;
			}

			gprintf ("net_init success: %d\n", res);
			{
				struct in_addr ip = { TCP_CALL("address", net_gethostip ()) };

				hlog("Network: up at %s\n", inet_ntoa(ip));
			}

			mask = TCP_CALL("address", net_gethostip ()) & 0xffff0000;

			s = BOOTLOG("tcp_listen", TCP_CALL("listen", tcp_listen (LD_TCP_PORT, 3)));

			if (s == -ENETRESET) {
				gprintf("ENETRESET, reiniting\n");
				net_fails++;
				netrecovery_request();
				tcp_net_deinit("Network reset", NULL);
				s = -1;
				ta->state = LDTCPS_UNINITIALIZED;
				ta->cmd = LDTCPCMD_INIT;
				continue;
			}

			if (s < 0) {
				gprintf ("tcp_listen failed: %d\n",s);
				net_fails++;
				netrecovery_request();
				tcp_net_deinit("Listener failure", NULL);
				ta->state = LDTCPS_UNINITIALIZED;
				continue;
			}

			discover_closed_at = 0;
			discover_watched(mask);

			net_starts++;
			net_fails = 0;
			ta->state = LDTCPS_INITIALIZED;
			netrecovery_ready_unless(&tcp_restart);

			continue;
		}

		if (ta->cmd == LDTCPCMD_ACCEPT) {
			ta->cmd = LDTCPCMD_IDLE;
			discover_watched(mask);

			// IOS may stop answering while the network is up. One that no longer
			// says the address is netjoin's to see; one that never comes back
			// from a call here, the menu's (netrecovery.h). An answer that comes
			// after all takes it back.
			bool silent = netjoin_status() == NETJOIN_HUNG;
#ifdef HBC_TEST_SILENT_IOS
			// Test builds only (=2): from 20 s on the address is not told.
			static u64 since;
			if (!since)
				since = gettime();
			silent |= HBC_TEST_SILENT_IOS == 2 && diff_sec(since, gettime()) >= 20;
#endif
			if (silent && !net_hung)
				hlog("Network: IOS does not answer any more\n");
			net_hung = silent;

			// The Wii lost its address, or has another one: nothing reaches the
			// listener, and accept says only that nobody called. Start again.
			bool lost = netjoin_lost();
#ifdef HBC_TEST_LOST_ADDRESS
			// Test builds only: the first start's address is lost after 15 s.
			static u64 up_at;
			if (!up_at)
				up_at = gettime();
			lost |= net_starts == 1 && diff_sec(up_at, gettime()) >= 15;
#endif
			if (lost) {
				hlog("Network: the address was lost, starting again\n");
				netrecovery_request();
				tcp_net_deinit("Lost address", &s);
				ta->state = LDTCPS_UNINITIALIZED;
				ta->cmd = LDTCPCMD_INIT;
				continue;
			}

			memset (&sa, 0, sizeof (struct sockaddr_in));
			sa.sin_family = AF_INET;
			sa.sin_len = sizeof (struct sockaddr_in);

			len_sa = sizeof (struct sockaddr_in);

			sn = tcp_accept (s, (struct sockaddr *) &sa, &len_sa);
			if (sn == -EAGAIN)
				continue;

			if (sn == -ENETRESET) {
				gprintf("ENETRESET, reiniting\n");
				netrecovery_request();
				tcp_net_deinit("Network reset", &s);
				ta->state = LDTCPS_UNINITIALIZED;
				ta->cmd = LDTCPCMD_INIT;
				continue;
			}

			if (sn < 0) {
				gprintf ("net_accept failed: %d\n", sn);

				netrecovery_request();
				tcp_net_deinit("Accept failure", &s);
				ta->state = LDTCPS_UNINITIALIZED;

				continue;
			}

			if ((sa.sin_addr.s_addr & 0xffff0000) != mask) {
				gprintf ("non local ip (%x)\n", sa.sin_addr.s_addr);
				TCP_CALL ("close", net_close (sn));
				continue;
			}

			if (!tcp_read_timeout (sn, buf, 16, NULL, NULL, LD_HEADER_TIMEOUT)) {
				TCP_CALL ("close", net_close (sn));
				continue;
			}

			if (!memcmp(buf, "HBCV", 4)) {
				tcp_write(sn, (const u8 *)CHANNEL_BUILD_STR,
						sizeof(CHANNEL_BUILD_STR), NULL, NULL);
				tcp_close(sn);
				continue;
			}

			if (devnet_handle(sn, buf, sa.sin_addr.s_addr)) {
				tcp_close(sn);
				continue;
			}

			wiiload_version = buf_u16(buf, 4);
			ta->args_len = buf_u16(buf, 6);
			ta->data_len = buf_u32(buf, 8);
			ta->data_len_un = buf_u32(buf, 12);

			if (strncmp((char *) buf, "HAXX", 4) ||
					(wiiload_version < WIILOAD_MIN_VERSION) ||
					(ta->args_len > ARGS_MAX_LEN) ||
					(!ta->data_len || ta->data_len > LD_MAX_SIZE) ||
					(ta->data_len_un > LD_MAX_SIZE)) {
				gprintf ("invalid upload request\n");
				hlog("Wiiload from %s: refused (bad header)\n", inet_ntoa(sa.sin_addr));
				TCP_CALL ("close", net_close (sn));
				continue;
			}

			ta->s = sn;
			ta->client = inet_ntoa (sa.sin_addr);
			hlog("Wiiload from %s: %u bytes\n", ta->client, (unsigned) ta->data_len);
			ta->handshaked = true;

			continue;
		}
	}

	gprintf ("tcp thread deiniting\n");
	tcp_net_deinit("Shutdown", ta->state == LDTCPS_INITIALIZED ? &s : NULL);
	gprintf ("tcp thread exiting\n");
	ta->state = LDTCPS_UNINITIALIZED;

	ta->running = false;
	LWP_MutexUnlock (ta->cmutex);

	return NULL;
}

// thread setup

static ld_gecko_arg ta_gecko;
static ld_tcp_arg ta_tcp;

void loader_init (void) {
	int res;

	devnet_init ();

	if (usb_isgeckoalive (USBGECKO_CHANNEL)) {
		gprintf ("starting gecko thread\n");

		memset (&ta_gecko, 0, sizeof (ld_gecko_arg));

		memset (&ld_gecko_stack, 0, LD_THREAD_STACKSIZE);

		res = LWP_MutexInit (&ta_gecko.cmutex, false);
		if (res) {
			gprintf ("error creating cmutex: %d\n", res);
			return;
		}

		res = LWP_CondInit (&ta_gecko.cond);
		if (res) {
			gprintf ("error creating cond: %d\n", res);
			return;
		}

		res = LWP_CreateThread (&ld_gecko_thread, ld_gecko_func, &ta_gecko,
								ld_gecko_stack, LD_THREAD_STACKSIZE,
								LD_THREAD_PRIO);

		if (res) {
			gprintf ("error creating thread: %d\n", res);
		}
	}

	gprintf ("starting tcp thread\n");

	netrecovery_reset();
	tcp_restart = tcp_stop = false;
	start_cancelled = false;
	memset (&ta_tcp, 0, sizeof (ld_tcp_arg));

	memset (&ld_tcp_stack, 0, LD_THREAD_STACKSIZE);
	res = LWP_MutexInit (&ta_tcp.cmutex, false);
	if (res) {
		gprintf ("error creating cmutex: %d\n", res);
		return;
	}
	res = LWP_CondInit (&ta_tcp.cond);
	if (res) {
		gprintf ("error creating cond: %d\n", res);
		return;
	}
	res = LWP_CreateThread (&ld_tcp_thread, ld_tcp_func, &ta_tcp, ld_tcp_stack,
							LD_THREAD_STACKSIZE, LD_THREAD_PRIO);
	if (res) {
		gprintf ("error creating thread: %d\n", res);
	}
}

// How long the TCP worker gets to stop: a start it is in ends within 50 ms,
// but the cleanup waits for the IOS call that start had out.
#define TCP_STOP_MS 3000

// Waits for the worker's mutex, until TCP_STOP_MS after t0.
static bool tcp_lock_until (u64 t0) {
	while (LWP_MutexTryLock (ta_tcp.cmutex) != 0) {
		if (ticks_to_millisecs (diff_ticks (t0, gettime ())) >= TCP_STOP_MS)
			return false;
		usleep (20 * 1000);
	}
	return true;
}

bool loader_deinit (void) {
	u64 t0;
	u8 i;

	// Published before trying the mutex: a busy start holds it while polling.
	tcp_stop = true;

	// A developer file transfer must stop before the card is unmounted.
	devfile_abort ();

	// the tcp thread does stuff on exit; the ideal order is stopping it first
	if (ta_tcp.running) {
		gprintf ("stopping tcp thread\n");

		t0 = gettime ();
		if (tcp_lock_until (t0)) {
			gprintf ("sending tcp entry thread the exit cmd\n");
			ta_tcp.cmd = LDTCPCMD_EXIT;
			LWP_SetThreadPriority (ld_tcp_thread, LWP_PRIO_HIGHEST);
			LWP_CondBroadcast (ta_tcp.cond);
			LWP_MutexUnlock (ta_tcp.cmutex);

			// The worker may not have woken yet: then running is still set.
			while (tcp_lock_until (t0)) {
				bool running = ta_tcp.running;

				LWP_MutexUnlock (ta_tcp.cmutex);
				if (!running) {
					LWP_JoinThread(ld_tcp_thread, NULL);
					LWP_CondDestroy (ta_tcp.cond);
					LWP_MutexDestroy (ta_tcp.cmutex);
					break;
				}
				if (ticks_to_millisecs (diff_ticks (t0, gettime ())) >= TCP_STOP_MS)
					break;
				usleep (20 * 1000);
			}
		}
		if (ta_tcp.running) {
			netjoin_report r;

			netjoin_info (&r);
			hlog ("Network: did not stop in %u ms (step %d): parked\n", TCP_STOP_MS, r.step);
		}
	}

	if (ta_gecko.running) {
		gprintf ("stopping gecko thread\n");

		for (i = 0; i < 25; ++i) {
			if (LWP_MutexTryLock (ta_gecko.cmutex) == 0)
				break;
			usleep (20 * 1000);
		}
		if (i < 25) {
			gprintf ("sending gecko entry thread the exit cmd\n");
			ta_gecko.cmd = LDGECKOCMD_EXIT;
			LWP_SetThreadPriority (ld_gecko_thread, LWP_PRIO_HIGHEST);
			LWP_CondBroadcast (ta_gecko.cond);
			LWP_MutexUnlock (ta_gecko.cmutex);
			LWP_JoinThread(ld_gecko_thread, NULL);
			LWP_CondDestroy (ta_gecko.cond);
			LWP_MutexDestroy (ta_gecko.cmutex);
		} else {
			gprintf("gecko thread didn't shutdown gracefully!\n");
		}
	}

	return !ta_tcp.running;
}

void loader_tcp_park (void) {
	if (ta_tcp.running)
		LWP_SuspendThread(ld_tcp_thread);
}

void loader_tcp_init (void) {
	if (LWP_MutexTryLock(ta_tcp.cmutex) != 0)
		return;

	if (ta_tcp.running && ta_tcp.state == LDTCPS_UNINITIALIZED) {
		ta_tcp.cmd = LDTCPCMD_INIT;
		LWP_CondBroadcast(ta_tcp.cond);
	}
	LWP_MutexUnlock(ta_tcp.cmutex);
}

// When the network last failed to start (0: not waiting) and how long
// loader_signal_threads() waits before it tries again; reset once it is up.
static u64 net_failed_at;
static u32 net_retry_ms;

// HOME > HBC > Restart network. The worker sees the flag even in a busy
// start; an idle one is woken by loader_signal_threads().
void loader_tcp_restart (void) {
	// The flag first: a worker coming up in between then keeps the request
	// (netrecovery_ready_unless), or clears it before it is made.
	tcp_restart = true;
	netrecovery_request();
}

void loader_signal_threads (void) {
	if (LWP_MutexTryLock(ta_gecko.cmutex) == 0) {
		if (loader_gecko_initialized () && !ta_gecko.handshaked) {
			ta_gecko.cmd = LDGECKOCMD_POLL;
			LWP_CondBroadcast(ta_gecko.cond);
		}
		LWP_MutexUnlock(ta_gecko.cmutex);
	}

	if (LWP_MutexTryLock(ta_tcp.cmutex) == 0) {
		if (tcp_restart && ta_tcp.running) {
			net_failed_at = 0;
			net_retry_ms = 0;
			LWP_CondBroadcast(ta_tcp.cond);
		} else if (loader_tcp_initialized () && !ta_tcp.handshaked) {
			net_failed_at = 0;
			net_retry_ms = 0;
			ta_tcp.cmd = LDTCPCMD_ACCEPT;
			LWP_CondBroadcast(ta_tcp.cond);
		} else if (ta_tcp.running && ta_tcp.state == LDTCPS_UNINITIALIZED &&
				   ta_tcp.cmd == LDTCPCMD_IDLE) {
			// A failed start (no DHCP answer yet, the access point busy) tries
			// again by itself, waiting 2 s, then 4, up to 32: an unattended Wii
			// would stay off the network until Z or the network icon is pressed.
			if (!net_failed_at) {
				net_failed_at = gettime ();
				net_retry_ms = net_retry_ms ? net_retry_ms * 2 : 2000;
				if (net_retry_ms > 32000)
					net_retry_ms = 32000;
			} else if (ticks_to_millisecs (diff_ticks (net_failed_at, gettime ())) >= net_retry_ms) {
				net_failed_at = 0;
				ta_tcp.cmd = LDTCPCMD_INIT;
				LWP_CondBroadcast(ta_tcp.cond);
			}
		}
		LWP_MutexUnlock(ta_tcp.cmutex);
	}
}

bool loader_gecko_initialized (void) {
	return ta_gecko.running;
}

bool loader_tcp_initializing (void) {
	return ta_tcp.running && ta_tcp.state == LDTCPS_INITIALIZING;
}

// Bytes of the loader TCP thread's stack ever used: the stack is zeroed at
// init and grows down, so untouched bytes remain zero at the low end.
u32 loader_tcp_stack_used (void) {
	u32 i;

	for (i = 0; i < LD_THREAD_STACKSIZE && !ld_tcp_stack[i]; ++i)
		;
	return LD_THREAD_STACKSIZE - i;
}

bool loader_tcp_initialized (void) {
	return ta_tcp.running && ta_tcp.state == LDTCPS_INITIALIZED;
}

bool loader_handshaked (void) {
	bool handshaked = false;
	if (LWP_MutexTryLock(ta_gecko.cmutex) == 0) {
		handshaked = handshaked || (ta_gecko.running && ta_gecko.handshaked);
		LWP_MutexUnlock(ta_gecko.cmutex);
	}
	if (LWP_MutexTryLock(ta_tcp.cmutex) == 0) {
		handshaked = handshaked || (ta_tcp.running && ta_tcp.handshaked);
		LWP_MutexUnlock(ta_tcp.cmutex);
	}

	return handshaked;
}

// loading thread

static lwp_t ld_load_thread;
static u8 ld_load_stack[LD_THREAD_STACKSIZE] ATTRIBUTE_ALIGN (32);

typedef enum {
	LDC_FILE = 0,
	LDC_GECKO,
	LDC_TCP
} ld_load_cmd;

typedef enum {
	LDS_RUNNING = 0,
	LDS_SUCCESS,
	LDS_ERR_READ,
	LDS_ERR_RECEIVE,
	LDS_ERR_UNCOMPRESS
} ld_load_state;

typedef struct {
	ld_load_cmd cmd;

	u32 data_len;
	u8 *data;

	u32 data_len_un;
	u8 *data_un;

	u16 args_len;
	u8 *args;

	int fd;

	mutex_t mutex;
	ld_load_state state;
	u32 progress;
} ld_load_arg;

// Receive a compressed Wiiload upload in LD_STREAM_CHUNK pieces and inflate
// each as it arrives, so decompression overlaps the transfer and the
// compressed data never needs a buffer of its own.
static ld_load_state ld_tcp_inflate_run (ld_load_arg *ta, z_stream *z, u32 left,
										 u32 received, int zres);

static ld_load_state ld_tcp_inflate (ld_load_arg *ta) {
	z_stream z = { 0 };  // zlib reads zalloc/zfree/opaque from here
	u32 left = ta->data_len, received = 0;
	int zres = Z_OK;
	bool in_mem1 = zmem_use (&z);
	ld_load_state state;

	if (inflateInit (&z) != Z_OK) {
		if (in_mem1)
			zmem_release ();
		return LDS_ERR_UNCOMPRESS;
	}

	state = ld_tcp_inflate_run (ta, &z, left, received, zres);
	inflateEnd (&z);
	if (in_mem1)
		zmem_release ();
	return state;
}

static ld_load_state ld_tcp_inflate_run (ld_load_arg *ta, z_stream *z, u32 left,
										 u32 received, int zres) {
	z->next_out = ta->data_un;
	z->avail_out = ta->data_len_un;

	while (left) {
		u32 block = left > LD_STREAM_CHUNK ? LD_STREAM_CHUNK : left;

		if (!tcp_read (ta->fd, ta->data, block, NULL, NULL))
			return LDS_ERR_RECEIVE;

		received += block;
		left -= block;

		LWP_MutexLock (ta->mutex);
		ta->progress = received;
		LWP_MutexUnlock (ta->mutex);

		if (zres == Z_STREAM_END)
			continue;

		z->next_in = ta->data;
		z->avail_in = block;
		zres = inflate (z, Z_NO_FLUSH);
		if (zres != Z_OK && zres != Z_STREAM_END) {
			gprintf ("error uncompressing: %d\n", zres);
			return LDS_ERR_UNCOMPRESS;
		}
	}

	if (ta->args_len && !tcp_read (ta->fd, ta->args, ta->args_len, NULL, NULL))
		return LDS_ERR_RECEIVE;

	if (zres != Z_STREAM_END || z->total_out != ta->data_len_un) {
		gprintf ("short uncompress: %u\n", (u32) z->total_out);
		return LDS_ERR_UNCOMPRESS;
	}

	return LDS_SUCCESS;
}

static void * ld_load_func (void *arg) {
	ld_load_arg *ta = (ld_load_arg *) arg;
	u8 *d;
	u32 left, received;
	s32 block;
	int res;
	s64 t;

	d = ta->data;
	received = 0;
	left = ta->data_len + ta->args_len;

	switch (ta->cmd) {
	case LDC_FILE:
		while (left) {
			block = left;
			if (block > 32 * 1024)
				block = 32 * 1024;

			block = read (ta->fd, d, block);

			if (block <= 0) {
				gprintf ("read failed: %d\n", block);
				close (ta->fd);

				LWP_MutexLock (ta->mutex);
				ta->state = LDS_ERR_READ;
				LWP_MutexUnlock (ta->mutex);

				return NULL;
			} else {
				d += block;
				received += block;
				left -= block;

				LWP_MutexLock (ta->mutex);
				ta->progress = received;
				LWP_MutexUnlock (ta->mutex);
			}
		}

		close (ta->fd);

		break;

	case LDC_GECKO:
		block = 0;
		t = gettime ();

		while (left) {
			res = usb_recvbuffer_ex(USBGECKO_CHANNEL, d, left, USBGECKO_RETRIES);

			if (res) {
				d += res;
				received += res;
				left -= res;
				block += res;

				if (block >= 1024) {
					block = 0;

					LWP_MutexLock (ta->mutex);
					ta->progress = received;
					LWP_MutexUnlock (ta->mutex);

					t = gettime ();
				}
			}

			if (ticks_to_millisecs (diff_ticks (t, gettime ())) > LD_TIMEOUT) {
				LWP_MutexLock (ta->mutex);
				ta->state = LDS_ERR_RECEIVE;
				LWP_MutexUnlock (ta->mutex);

				gprintf_enable(1);

				return NULL;
			}
		}

		gprintf_enable(1);

		break;

	case LDC_TCP:
		if (ta->data_un) {
			ld_load_state state = ld_tcp_inflate (ta);

			net_close (ta->fd);

			LWP_MutexLock (ta->mutex);
			ta->state = state;
			LWP_MutexUnlock (ta->mutex);

			return NULL;
		}

		if (!tcp_read (ta->fd, ta->data, left, &ta->mutex, &ta->progress)) {
			LWP_MutexLock (ta->mutex);
			ta->state = LDS_ERR_RECEIVE;
			LWP_MutexUnlock (ta->mutex);

			net_close (ta->fd);

			return NULL;
		}

		net_close (ta->fd);

		break;
	}

	if (ta->data_un) {
		int res;
		uLongf len = ta->data_len_un;

		res = uncompress(ta->data_un, &len, ta->data, ta->data_len);

		if (res != Z_OK) {
			gprintf("error uncompressing: %d\n", res);

			LWP_MutexLock (ta->mutex);
			ta->state = LDS_ERR_UNCOMPRESS;
			LWP_MutexUnlock (ta->mutex);

			return NULL;
		}

		if (len != ta->data_len_un) {
			gprintf("short uncompress: %u\n", (u32) len);

			LWP_MutexLock (ta->mutex);
			ta->state = LDS_ERR_UNCOMPRESS;
			LWP_MutexUnlock (ta->mutex);

			return NULL;
		}
	}

	LWP_MutexLock (ta->mutex);
	ta->state = LDS_SUCCESS;
	LWP_MutexUnlock (ta->mutex);

	return NULL;
}

// Close the transfer source after a failure before the load thread runs.
static void ld_close_source (ld_load_arg *ta) {
	if (ta->cmd == LDC_TCP)
		net_close (ta->fd);
	else if (ta->cmd == LDC_FILE)
		close (ta->fd);
}

// public loading function

// An error loading result: HBCS "upload" hears of a remote one, whose popup
// closes itself so that automated tests carry on.
static void ld_error(const loader_result *result, view *sub_view,
						const char *error, const char *text) {
	if (result->remote)
		devnet_upload_result("error", error, text);
	show_message_timed (sub_view, DLGMT_ERROR, DLGB_OK, text, 0,
						result->remote ? NET_POPUP_TIMEOUT_S : 0);
}

void loader_load(loader_result *result, view *sub_view, app_entry *entry) {
	char caption[PATH_MAX + 32];
	char filename[PATH_MAX];
	char shown[64];
	const char *note = NULL;

	ld_load_arg ta;
	s32 res;
	bool running;
	u32 progress;

	view *v;

	text_err_read = _("Error while reading the application from the SD card");
	text_err_receive = _("Error while receiving the application");
	text_err_uncompress = _("Error uncompressing the received data");
	text_err_invalid_bin = _("This is not a valid Wii application");
	text_err_invalid_zip = _("This is not a usable ZIP file");
	text_err_oom = _("Not enough memory");

	memset(result, 0, sizeof (loader_result));
	memset(&ta, 0, sizeof (ld_load_arg));
	memset(filename, 0, sizeof(filename));

	bool gecko_handshaked = false;
	bool tcp_handshaked = false;

	if (LWP_MutexTryLock (ta_gecko.cmutex) == 0) {
		gecko_handshaked = ta_gecko.handshaked;
		ta_gecko.cmd = LDGECKOCMD_IDLE;
		LWP_MutexUnlock (ta_gecko.cmutex);
	}

	if (LWP_MutexTryLock (ta_tcp.cmutex) == 0) {
		tcp_handshaked = ta_tcp.handshaked;
		ta_tcp.cmd = LDTCPCMD_IDLE;
		LWP_MutexUnlock (ta_tcp.cmutex);
	}

	if (entry) {
		char *name;

		if (!app_entry_get_filename(filename, entry))
			return;

		gprintf ("loading %s\n", filename);

		ta.cmd = LDC_FILE;

		ta.fd = open (filename, O_RDONLY);
		if (ta.fd < 0)
			return;

		ta.data_len = entry->size;

		if (entry->meta && entry->meta->name)
			name = entry->meta->name;
		else
			name = entry->dirname;

		snprintf (caption, sizeof (caption), _("Loading %s"), name);
	} else if (gecko_handshaked) {
		ta.cmd = LDC_GECKO;
		ta_gecko.handshaked = false;

		ta.data_len = ta_gecko.data_len;
		ta.data_len_un = ta_gecko.data_len_un;
		ta.args_len = ta_gecko.args_len;

		sprintf (caption, _("Receiving over USBGecko"));
	} else if (tcp_handshaked) {
		ta.cmd = LDC_TCP;
		ta_tcp.handshaked = false;

		ta.data_len = ta_tcp.data_len;
		ta.data_len_un = ta_tcp.data_len_un;
		ta.args_len = ta_tcp.args_len;
		ta.fd = ta_tcp.s;

		// What the sender called it (HBCA), with where it came from below;
		// a plain Wiiload sender names nothing until the data is in.
		if (devnet_upload_caption (shown, sizeof (shown))) {
			snprintf (caption, sizeof (caption), "%s %s", _("Receiving"), shown);
			note = ta_tcp.client;
		} else {
			sprintf (caption, _("Receiving from %s"), ta_tcp.client);
		}
	} else {
		return;
	}

	result->remote = ta.cmd != LDC_FILE;

	if (ta.data_len == ta.data_len_un)
		ta.data_len_un = 0;

	if (ta.data_len_un) {
		ta.data_un = (u8 *) blob_alloc(ta.data_len_un);

		if (!ta.data_un) {
			ld_close_source (&ta);
			ld_error (result, sub_view, "out_of_memory", text_err_oom);
			return;
		}
	}

	if (ta.cmd == LDC_TCP && ta.data_len_un) {
		ta.data = (u8 *) blob_alloc(LD_STREAM_CHUNK + ta.args_len);
		ta.args = ta.data + LD_STREAM_CHUNK;
	} else {
		ta.data = (u8 *) blob_alloc(ta.data_len + ta.args_len);
		ta.args = ta.data + ta.data_len;
	}

	if (!ta.data) {
		blob_free(ta.data_un);
		ld_close_source (&ta);
		ld_error (result, sub_view, "out_of_memory", text_err_oom);
		return;
	}


	res = LWP_MutexInit (&ta.mutex, false);

	if (res) {
		gprintf ("error creating mutex: %d\n", res);
		blob_free (ta.data);
		blob_free (ta.data_un);
		ld_close_source (&ta);
		panic(); // if this happens, let's find out
		return;
	}

	memset (&ld_load_stack, 0, LD_THREAD_STACKSIZE);
	res = LWP_CreateThread (&ld_load_thread, ld_load_func, &ta, ld_load_stack,
							LD_THREAD_STACKSIZE, DEVNET_THREAD_PRIO);

	if (res) {
		gprintf ("error creating thread: %d\n", res);
		blob_free (ta.data);
		blob_free (ta.data_un);
		ld_close_source (&ta);
		panic(); // if this happens, let's find out
		return;
	}

	v = dialog_progress (sub_view, caption, note, ta.data_len + ta.args_len);

	dialog_fade (v, true);

	running = true;
	while (running) {
		LWP_MutexLock (ta.mutex);
		running = ta.state == LDS_RUNNING;
		progress = ta.progress;
		LWP_MutexUnlock (ta.mutex);

		dialog_set_progress (v, progress);

		view_plot (v, DIALOG_MASK_COLOR, NULL, NULL, NULL);
		// Status requests still get answers during a long receive.
		loader_signal_threads ();
	}

	dialog_fade (v, false);

	view_free (v);

	LWP_MutexDestroy (ta.mutex);

	if (ta.args_len) {
		memcpy(result->args, ta.args, ta.args_len);
		result->args_len = ta.args_len;
	}

	if (ta.data_len_un) {
		blob_free(ta.data);
		ta.data = ta.data_un;
		ta.data_len = ta.data_len_un;
		ta.data_un = NULL;
		ta.data_len_un = 0;
	}

	const char *text = NULL, *error = NULL;

	switch (ta.state) {
	case LDS_RUNNING:
	case LDS_SUCCESS:
		break;
	case LDS_ERR_READ:
		text = text_err_read;
		error = "read";
		break;
	case LDS_ERR_RECEIVE:
		text = text_err_receive;
		error = "receive";
		break;
	case LDS_ERR_UNCOMPRESS:
		text = text_err_uncompress;
		error = "uncompress";
		break;
	}

	if (text) {
		blob_free(ta.data);
		ld_error (result, sub_view, error, text);
		return;
	}

	result->data = ta.data;
	result->data_len = ta.data_len;

	if (ta.cmd == LDC_FILE) {
		switch(entry->type) {
		case AET_BOOT_ELF:
		case AET_BOOT_DOL:
			break;

		case AET_THEME:
			result->type = LT_ZIP_THEME;
			return;
		}

		result->type = LT_EXECUTABLE;

		strcpy(result->args, filename);
		result->args_len = strlen (result->args);

		if (entry->meta && entry->meta->args &&
				result->args_len + 1 + entry->meta->argslen + 2 <=
				ARGS_MAX_LEN) {
			result->args_len++;
			memcpy(result->args + result->args_len,
					entry->meta->args, entry->meta->argslen);
			result->args_len += entry->meta->argslen;
		}

		result->args[result->args_len + 1] = 0;
		result->args_len += 2;

		return;
	}

	if (manage_is_zip(ta.data)) {
		gprintf("we got a .zip\n");

		if (manage_check_zip_app(ta.data, ta.data_len, result->dirname,
									&result->bytes))
			result->type = LT_ZIP_APP;
		else if (manage_check_zip_theme(ta.data, ta.data_len))
			result->type = LT_ZIP_THEME;

		if (result->type == LT_UNKNOWN) {
			blob_free(ta.data);
			ta.data = NULL;
			ta.data_len = 0;
			ld_error (result, sub_view, "bad_zip", text_err_invalid_zip);
		}

		return;
	}

	result->type = LT_EXECUTABLE;
}

// A USB drive stopped responding at start-up and is still in: the app would
// most likely reload IOS and hang on it. A remote launch is refused (no one
// may be at the Wii); a menu launch asks, and goes on when OK is pressed.
static bool usb_guard(const loader_result *result, view *sub_view) {
	if (!usbstart_replug_needed())
		return true;
	if (result->remote) {
		hlog("Launch refused: the USB drive that stopped responding is still in\n");
		// Under 96 bytes, so HBCS "upload" carries all of it.
		ld_error(result, sub_view, "usb_stuck",
				 _("A USB drive stopped responding at start-up. "
				   "Unplug it and plug it back in, then send again."));
		return false;
	}
	// Cancel has the focus, so A pressed without reading does not launch;
	// either button launches once the drive has come out.
	bool ok = show_message(sub_view, DLGMT_WARNING, DLGB_OKCANCEL,
						   _("A USB drive stopped responding when the Homebrew Channel "
							 "started. Unplug it and plug it back in, then press A. If it "
							 "stays in, the app can stop on a black screen until the drive "
							 "is unplugged."),
						   1) == 0;
	bool out = !usbstart_replug_needed();

	hlog("Launch %s: the stuck USB drive %s\n", ok || out ? "goes on" : "cancelled",
		 out ? "was unplugged" : "is still in");
	return ok || out;
}

bool loader_load_executable(entry_point *ep, loader_result *result,
							view *sub_view) {
	bool res;
	char caption[64], installed[PATH_MAX];
	bool installed_run = false;

	if (!usb_guard(result, sub_view)) {
		blob_free(result->data);
		return false;
	}

	leave_busy(true);   // reads and writes the card or drive, draws nothing
	// A network launch of an installed app's own file (hbc.py send/run of
	// apps/X/boot.dol): its run counts. Checked before the loader touches the data.
	if (result->remote && settings.new_badges && devnet_upload_caption(caption, sizeof(caption)))
		installed_run = app_run_match_upload("sd:", caption, result->data,
				result->data_len, installed, sizeof(installed));
	res = loader_reloc(ep, result->data, result->data_len,
					   result->args, result->args_len, true);

	if (!res)
		ld_error (result, sub_view, "not_wii_app", text_err_invalid_bin);
	else if (result->remote) {
		devnet_upload_result("launched", NULL, NULL);
		if (installed_run && !app_run_record(installed))
			gprintf("could not save app launch marker\n");
	}
	// args starts with the boot file's path. Note the run so its app badge
	// clears (Options > App badges).
	else if (settings.new_badges && !app_run_record(result->args))
		gprintf("could not save app launch marker\n");
	leave_busy(false);

	blob_free(result->data);

	return res;
}

bool loader_handle_zip_app(loader_result *result, view *sub_view) {
	char buf[1024];
	char buf2[1024];

	text_extract_zip = _("Extract the received ZIP file?\n%s of free space are required.");
	text_warn_overwrite = _("WARNING: Files in '%s' will be overwritten");
	text_err_extract_zip = _("Error while extracting the ZIP file");

	if ((result->bytes / 1024u) > 999)
		sprintf(buf2, "%.02f MB",
				(float)(result->bytes) / (float)(1024 * 1024));
	else
		sprintf(buf2, "%u KB", result->bytes / 1024u);
	sprintf(buf, text_extract_zip, buf2);

	if (!app_entry_get_path(buf2)) {
		blob_free(result->data);
		return false;
	}

	strcat(buf2, ":/");
	strcat(buf2, result->dirname);
	if (dir_exists(buf2)) {
		strcat(buf, "\n\n");
		sprintf(buf2, text_warn_overwrite, result->dirname);
		strcat(buf, buf2);
	}

	// hbc.py send --yes answers for the sender; else the question times out
	// as No, like B.
	if (!(result->remote && (devnet_upload_flags() & DEVNET_UPLOAD_YES)) &&
			show_message_timed(sub_view, DLGMT_CONFIRM, DLGB_YESNO, buf, 0,
								result->remote ? NET_POPUP_TIMEOUT_S : 0) != 0) {
		if (result->remote)
			devnet_upload_result("declined", NULL, NULL);
		blob_free(result->data);
		return false;
	}

	if (!manage_run(sub_view, result->dirname, result->data,
					result->data_len, result->bytes)) {
		ld_error (result, sub_view, "extract", text_err_extract_zip);
		blob_free(result->data);
		return false;
	}

	blob_free(result->data);
	if (result->remote)
		devnet_upload_result("installed", NULL, result->dirname);

	return true;
}
