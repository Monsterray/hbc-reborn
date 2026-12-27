// Why a Wii does not join its Wi-Fi: every step of the network start, timed.
//
// usage (argv from Wiiload): netprobe.dol [MODE] [SECONDS] [SLOT]
//   watch    (default) join as libogc's net_init() does, but go on waiting
//            for an address after libogc's 10 s limit, up to SECONDS (60);
//            every change of the link, the address and NCD's answer is
//            logged. With no address by then it closes the network and
//            starts it once more in the same IOS.
//   info     what the running and the saved settings hold (no key is shown)
//   scan     the 2.4 GHz networks around the Wii, by channel, then a join
//   apply    puts SLOT (1-3) of the saved settings, or with no SLOT the one
//            in use, in the RUNNING settings and joins without an IOS reload,
//            then puts the saved ones back. Writes nothing to the NAND.
//   join libogc|netjoin [SECONDS]
//            starts the network once as an app does, with net_init_async() or
//            with sdk/netjoin, and logs the time to an address, whether a
//            socket opens, and that the address stays for 5 s: run both by
//            turns to compare them.
//
// watch, info and join make only calls that libogc or HBC already make. scan and
// apply make calls first tried here: run them with someone at the Wii.
//
// The log goes to the TV, sd:/netprobe/result.txt and, if there is one, a USB
// Gecko in memory card slot A or B: that one is live while the Wi-Fi is down.
// Each IOS call has a time limit, so one IOS never answers cannot hang the
// app. tests/wii/wii_netprobe.py runs it.

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include <malloc.h>

#include <fat.h>
#include <gccore.h>
#include <ogc/ipc.h>
#include <ogc/lwp_watchdog.h>
#include <ogc/usbgecko.h>

#include "../../../sdk/netjoin/netjoin.h"

extern void __exception_setreload(int t);

#define CONFIG_SIZE 0x1b5c
#define PROFILE_SIZE 0x91c
#define SCAN_SIZE 2048
#define NO_ANSWER (-9999)      // our time limit, not an IOS error
#define LIBOGC_IP_LIMIT_MS 10000

static FILE *report;
static u64 t0;
static int gecko = -1;
static bool hung;              // IOS never answered a call: only the way out is left

static u32 now_ms(void) {
	return ticks_to_millisecs(diff_ticks(t0, gettime()));
}

static void say(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
static void say(const char *fmt, ...) {
	char t[256];
	va_list ap;
	int n = snprintf(t, sizeof(t), "%6u ", (unsigned) now_ms());

	va_start(ap, fmt);
	vsnprintf(t + n, sizeof(t) - n, fmt, ap);
	va_end(ap);
	printf("%s", t);
	if (report) {
		fputs(t, report);
		fflush(report);
	}
	// Bounded: a Gecko nobody reads fills up, and is then left alone.
	if (gecko >= 0 && usb_sendbuffer_safe_ex(gecko, t, strlen(t), 20000) < (int) strlen(t))
		gecko = -1;
}

// ---- IOS calls with a time limit ---------------------------------------------

typedef struct {
	volatile bool done;
	volatile s32 res;
	ioctlv v[2] __attribute__((aligned(32)));
} call;

// Never freed when IOS did not answer: it may still write there.
static call *new_call(void) {
	call *c = memalign(32, (sizeof(call) + 31) & ~31);

	if (c)
		memset(c, 0, sizeof(*c));
	return c;
}

static s32 call_done(s32 res, void *arg) {
	call *c = arg;

	c->res = res;
	c->done = true;
	return 0;
}

static s32 finish(call *c, s32 started, const char *what, u32 limit_ms) {
	u64 start = gettime();
	s32 res;

	if (started < 0) {
		free(c);
		return started;
	}
	while (!c->done) {
		if (ticks_to_millisecs(diff_ticks(start, gettime())) >= limit_ms) {
			say("%s: IOS did not answer in %u ms\n", what, (unsigned) limit_ms);
			hung = true;
			return NO_ANSWER;
		}
		usleep(1000);
	}
	res = c->res;
	free(c);
	return res;
}

static s32 ios_open(const char *path, u32 mode) {
	static char name[64] __attribute__((aligned(32)));
	call *c = hung ? NULL : new_call();

	if (!c)
		return NO_ANSWER;
	snprintf(name, sizeof(name), "%s", path);
	return finish(c, IOS_OpenAsync(name, mode, call_done, c), path, 10000);
}

static s32 ios_close(s32 fd) {
	call *c = hung ? NULL : new_call();

	return c ? finish(c, IOS_CloseAsync(fd, call_done, c), "close", 10000) : NO_ANSWER;
}

static s32 ios_ioctl(s32 fd, s32 cmd, void *out, u32 len, const char *what, u32 limit_ms) {
	call *c = hung ? NULL : new_call();

	return c ? finish(c, IOS_IoctlAsync(fd, cmd, NULL, 0, out, len, call_done, c), what, limit_ms)
			 : NO_ANSWER;
}

// One or two vectors: `in` of them (0 or 1) are input.
static s32 ios_ioctlv(s32 fd, s32 cmd, int in, void *a, u32 alen, void *b, u32 blen,
					  const char *what) {
	call *c = hung ? NULL : new_call();
	int n = b ? 2 : 1;

	if (!c)
		return NO_ANSWER;
	c->v[0].data = a;
	c->v[0].len = alen;
	c->v[1].data = b;
	c->v[1].len = blen;
	return finish(c, IOS_IoctlvAsync(fd, cmd, in, n - in, c->v, call_done, c), what, 15000);
}

// ---- NCD: the network manager ------------------------------------------------

static s32 ncd = -1, top = -1;
static u32 *answer;            // 0x20 bytes, MEM2
static u8 *config, *scan_buf;  // MEM2

static const char *link_name(s32 l) {
	static const char *const names[] = { "?", "busy", "none", "wired", "Wi-Fi down", "Wi-Fi up" };

	return l >= 0 && l < 6 ? names[l] : "?";
}

static bool open_ncd(void) {
	int tries = 0;

	// -6 for the first seconds after an IOS reload: its network module is
	// not there yet.
	while ((ncd = ios_open("/dev/net/ncd/manage", 0)) == -6 && tries++ < 150)
		usleep(100 * 1000);
	say("NCD open: %d after %d tries\n", (int) ncd, tries + 1);
	return ncd >= 0;
}

// The result buffer's second word, or a negative error.
static s32 ncd_word(s32 cmd, const char *what) {
	s32 res;

	memset(answer, 0, 0x20);
	res = ios_ioctlv(ncd, cmd, 0, answer, 0x20, NULL, 0, what);
	if (res >= 0 && (s32) answer[0] < 0)
		res = answer[0];
	return res < 0 ? res : (s32) answer[1];
}

static s32 link_status(void) {
	return ncd_word(7, "NCD link status");
}

static s32 ncd_config(s32 cmd, const char *what) {
	bool set = cmd == 4;
	s32 res;

	memset(answer, 0, 0x20);
	res = ios_ioctlv(ncd, cmd, set ? 1 : 0, config, CONFIG_SIZE, answer, 0x20, what);
	if (res >= 0)
		res = answer[0];
	say("%s: %d\n", what, (int) res);
	return res;
}

static u16 be16(const u8 *p) { return p[0] << 8 | p[1]; }

static void show_config(const char *which) {
	static const char *const sec[] = { "open", "WEP64", "WEP128", "?", "WPA TKIP", "WPA2 AES",
									   "WPA AES" };
	int i;

	say("%s: medium %u, WC24 0x%02x, link timeout %u\n", which, config[4], config[5], config[6]);
	for (i = 0; i < 3; ++i) {
		const u8 *p = config + 8 + i * PROFILE_SIZE;
		u16 s = be16(p + 0x7e8);

		if (!p[0] && !be16(p + 0x7e4)) {
			say("  slot %d: empty\n", i + 1);
			continue;
		}
		// The SSID's length and the key's, never the text.
		say("  slot %d: flags 0x%02x (%s%s%s%s%s), %s, method %u, SSID %u bytes, key %u, MTU %u\n",
			i + 1, p[0], p[0] & 0x80 ? "in use, " : "", p[0] & 0x20 ? "tested, " : "",
			p[0] & 1 ? "wired" : "Wi-Fi", p[0] & 2 ? ", auto IP" : ", fixed IP",
			p[0] & 4 ? ", auto DNS" : ", own DNS", s < 7 ? sec[s] : "?", p[0x7c2],
			be16(p + 0x7e4), be16(p + 0x7ec), (unsigned) *(const u32 *) (p + 0x18));
	}
}

// ---- The start ----------------------------------------------------------------

static s32 kd_call(s32 cmd, const char *what) {
	s32 fd = ios_open("/dev/net/kd/request", 0), res;
	int tries = 0;

	if (fd < 0) {
		say("KD open: %d\n", (int) fd);
		return fd;
	}
	do {
		if (tries)
			usleep(100 * 1000);
		memset(answer, 0, 0x20);
		res = ios_ioctl(fd, cmd, answer, 0x20, what, 30000);
		if (res >= 0)
			res = answer[0];
	} while (res == -29 && ++tries < 32);
	say("%s: %d (%d retries)\n", what, (int) res, tries);
	ios_close(fd);
	return res;
}

static u32 address(s32 fd) {
	s32 ip = ios_ioctl(fd, 16, NULL, 0, "get address", 10000);

	return ip < 0 && ip > -10000 ? 0 : (u32) ip;
}

// As libogc's net_init(): NCD's link, ip/top, KD's start-up, SOStartup.
static bool net_start(void) {
	s32 res = link_status();

	say("link before the start: %d (%s)\n", (int) res, link_name(res));
	top = ios_open("/dev/net/ip/top", 0);
	if (top < 0) {
		say("ip/top open: %d\n", (int) top);
		return false;
	}
	res = kd_call(6, "NWC24 start-up");
	if (res < 0 && res != -15)       // -15: already started
		return false;
	res = ios_ioctl(top, 31, NULL, 0, "socket start-up", 90000);
	say("socket start-up: %d\n", (int) res);
	return res >= 0;
}

static void net_stop(void) {
	if (top >= 0)
		say("ip/top close: %d\n", (int) ios_close(top));
	top = -1;
	kd_call(7, "NWC24 clean-up");
}

// Logs every change until `seconds` have passed. When an address has held for
// 15 s it stops early. True if the Wii has an address at the end.
static bool watch(u32 seconds, const char *what) {
	u32 start = now_ms(), got = 0, ip = 0, was_ip = ~0u, drops = 0, t;
	s32 l, was = -99999;
	bool late = false;

	while (!hung && (t = now_ms() - start) < seconds * 1000) {
		l = link_status();
		if (l != was)
			say("+%u link %d (%s)\n", (unsigned) t, (int) l, link_name(l));
		was = l;
		ip = address(top);
		if (ip != was_ip) {
			say("+%u address %u.%u.%u.%u\n", (unsigned) t, (unsigned) (ip >> 24),
				(unsigned) (ip >> 16 & 255), (unsigned) (ip >> 8 & 255), (unsigned) (ip & 255));
			if (ip)
				got = t + 1;       // 0: never had one
			else if (got)
				++drops;
		}
		was_ip = ip;
		if (!ip && !got && !late && t >= LIBOGC_IP_LIMIT_MS) {
			late = true;
			say("+%u no address yet: libogc's net_init() gives up here\n", (unsigned) t);
		}
		if (ip && t + 1 - got >= 15000)
			break;
		usleep(50 * 1000);
	}
	say("RESULT %s: %s, address after %u ms, %u drops, %s\n", what,
		hung ? "HUNG" : ip ? "joined" : got ? "LOST" : "NOT JOINED", (unsigned) got,
		(unsigned) drops, late && got ? "libogc would have given up" : late ? "libogc gave up too"
		: "within libogc's limit");
	return ip != 0;
}

// ---- Modes --------------------------------------------------------------------

static void mode_watch(u32 seconds) {
	u32 a, b;
	s32 fd;

	if (net_start() && watch(seconds, "start 1")) {
		// The HOME overlay asks on a handle of its own (agent_ip()).
		a = address(top);
		fd = ios_open("/dev/net/ip/top", 0);
		b = fd >= 0 ? address(fd) : 0;
		say("address on a second handle: %s\n", a == b ? "the same" : "DIFFERENT");
		// Not closed: in Dolphin that would stop the first one too.
		return;
	}
	if (hung)
		return;
	say("again, in the same IOS\n");
	net_stop();
	if (net_start())
		watch(seconds, "start 2");
}

static void mode_info(void) {
	if (ncd_config(3, "get running settings") >= 0)
		show_config("running");
	if (ncd_config(5, "read saved settings") >= 0)
		show_config("saved");
}

static void show_scan(const u8 *b) {
	u32 count = be16(b), i, at = 2, len;
	u32 per[15] = { 0 };

	say("scan: %u networks\n", (unsigned) count);
	for (i = 0; i < count && at + 62 <= SCAN_SIZE; ++i) {
		const u8 *d = b + at;
		u32 ch = be16(d + 54), n = be16(d + 10);
		char ssid[33];
		u32 k;

		if (n > 32 || ch > 14) {
			say("  entry %u makes no sense (SSID %u, channel %u): stopped\n", (unsigned) i,
				(unsigned) n, (unsigned) ch);
			break;
		}
		for (k = 0; k < n; ++k)
			ssid[k] = d[12 + k] >= 32 && d[12 + k] < 127 ? d[12 + k] : '?';
		ssid[n] = 0;
		len = be16(d);
		say("  ch %2u  signal 0x%04x  %02x:%02x:%02x:%02x:%02x:%02x  len %u  \"%s\"\n",
			(unsigned) ch, be16(d + 2), d[4], d[5], d[6], d[7], d[8], d[9], (unsigned) len, ssid);
		per[ch]++;
		if (!len)
			break;
		// Nintendo's DS-era WM code counts these lengths in 16-bit words;
		// Dolphin writes bytes. Take words if the next entry then reads well.
		if (i + 1 < count) {
			u32 w = at + len * 2;

			at = w + 62 <= SCAN_SIZE && be16(b + w + 10) <= 32 && be16(b + w + 54) >= 1 &&
				 be16(b + w + 54) <= 14 ? w : at + len;
		}
	}
	for (i = 1; i < 15; ++i)
		if (per[i])
			say("  channel %u: %u\n", (unsigned) i, (unsigned) per[i]);
}

static void mode_scan(void) {
	u8 *in = scan_buf + SCAN_SIZE;     // the scan's settings, 0x4e bytes
	u32 *id = (u32 *) (scan_buf + SCAN_SIZE + 0x60);
	s32 lock = ncd_word(1, "lock the Wi-Fi driver"), wd, res;

	// The lock id is the second word; libogc 3.1's wd.c takes the first.
	say("lock the Wi-Fi driver: id 0x%08x\n", (unsigned) lock);
	if (lock <= 0)
		return;
	wd = ios_open("/dev/net/wd/command", 0x10003);
	say("WD open: %d\n", (int) wd);
	if (wd >= 0) {
		memset(in, 0, 0x60);
		*(u16 *) in = 0x3ffe;          // channels 1-13
		*(u16 *) (in + 2) = 300;       // ms a channel, as the Wii Menu
		memset(in + 4, 0xff, 6);       // any access point
		memset(scan_buf, 0, SCAN_SIZE);
		res = ios_ioctlv(wd, 0x100a, 1, in, 0x4e, scan_buf, SCAN_SIZE, "scan");
		say("scan: %d\n", (int) res);
		if (res >= 0)
			show_scan(scan_buf);
		say("WD close: %d\n", (int) ios_close(wd));
	}
	*id = lock;
	memset(answer, 0, 0x20);
	res = ios_ioctlv(ncd, 2, 1, id, 4, answer, 0x20, "unlock the Wi-Fi driver");
	say("unlock the Wi-Fi driver: %d, %d\n", (int) res, (int) answer[0]);
}

// The running settings, under KD's socket lock, as the Wii Menu sets them.
static s32 set_running(void) {
	s32 res = kd_call(8, "lock the sockets");

	if (res < 0)
		return res;
	res = ncd_config(4, "set running settings");
	kd_call(9, "unlock the sockets");
	return res;
}

static void mode_apply(u32 seconds, int slot) {
	int i;

	if (ncd_config(5, "read saved settings") < 0)
		return;
	show_config("saved");
	if (slot) {
		u8 *p = config + 8 + (slot - 1) * PROFILE_SIZE;

		if (!p[0]) {
			say("slot %d is empty\n", slot);
			return;
		}
		for (i = 0; i < 3; ++i)
			config[8 + i * PROFILE_SIZE] &= ~0x80;
		p[0] |= 0x80;
		config[4] = p[0] & 1 ? 2 : 1;
	}
	if (set_running() >= 0 && net_start())
		watch(seconds, "applied settings");
	if (hung)
		return;
	net_stop();
	// Back to the saved ones. The way out reloads IOS, which does the same.
	if (ncd_config(5, "read saved settings") >= 0)
		set_running();
}

static void mode_join(const char *kind, u32 seconds) {
	bool patient = !strcmp(kind, "netjoin");
	netjoin_report r, was;
	u32 start = now_ms(), ms, i, ip, asks = 0;
	bool lost = false;
	s32 res, s;

	if (!patient && strcmp(kind, "libogc")) {
		say("join: libogc or netjoin?\n");
		return;
	}
	memset(&was, 0xff, sizeof(was));
	res = patient ? netjoin_start() : net_init_async(NULL, NULL);
	say("start: %d\n", (int) res);
	if (res < 0)
		return;
	while ((res = patient ? netjoin_status() : net_get_status()) == -EBUSY &&
			now_ms() - start < (seconds + 60) * 1000) {
		netjoin_info(&r);
		if (patient && (r.step != was.step || r.link != was.link))
			say("+%u step %d, link %d (%s), waited %u ms for an address\n", (unsigned) r.ms,
				r.step, (int) r.link, link_name(r.link), (unsigned) r.address_ms);
		was = r;
		usleep(20 * 1000);
	}
	ms = now_ms() - start;
	say("RESULT join %s: %s after %u ms (%d)\n", kind, res ? "NOT JOINED" : "joined", (unsigned) ms,
		(int) res);
	if (res == 0) {
		if (patient) {
			netjoin_info(&r);
			say("address after %u ms of waiting, up %u ms after the start\n",
				(unsigned) r.address_ms, (unsigned) r.ms);
		}
		s = net_socket(AF_INET, SOCK_STREAM, IPPROTO_IP);
		say("a socket: %s (%d)\n", s >= 0 ? "works" : "FAILED", (int) s);
		if (s >= 0)
			net_close(s);
		for (i = 0; i < 70 && (ip = net_gethostip()); ++i) {
			u64 asked = netjoin_shared_2.asked_at;

			lost |= netjoin_lost();
			asks += netjoin_shared_2.asked_at != asked;
			usleep(100 * 1000);
		}
		say("the address %s\n", ip ? "stayed" : "WENT AWAY");
		if (patient)
			say("netjoin_lost: %s, asked %u times\n", lost ? "YES" : "no", (unsigned) asks);
	}
	if (res == NETJOIN_HUNG || res == -EBUSY)
		return;                    // the way out reloads IOS
	start = now_ms();
	res = netjoin_stop();          // net_deinit() too
	say("stop: %d after %u ms\n", (int) res, (unsigned) (now_ms() - start));
}

static void *mem2(u32 size) {
	u32 p = ((u32) SYS_GetArena2Hi() - size) & ~31;

	if (p < (u32) SYS_GetArena2Lo())
		return NULL;
	SYS_SetArena2Hi((void *) p);
	return (void *) p;
}

int main(int argc, char **argv) {
	const char *mode = "watch", *kind = NULL;
	u32 seconds = 60;
	int slot = 0, i;
	void *xfb;
	GXRModeObj *rmode;

	t0 = gettime();
	__exception_setreload(5);
	VIDEO_Init();
	rmode = VIDEO_GetPreferredMode(NULL);
	xfb = MEM_K0_TO_K1(SYS_AllocateFramebuffer(rmode));
	console_init(xfb, 20, 20, rmode->fbWidth, rmode->xfbHeight, rmode->fbWidth * VI_DISPLAY_PIX_SZ);
	VIDEO_Configure(rmode);
	VIDEO_SetNextFramebuffer(xfb);
	VIDEO_SetBlack(false);
	VIDEO_Flush();
	VIDEO_WaitVSync();

	for (i = 0; i < 2 && gecko < 0; ++i)
		if (usb_isgeckoalive(i))
			gecko = i;
	if (fatInitDefault()) {
		mkdir("sd:/netprobe", 0777);
		report = fopen("sd:/netprobe/result.txt", "w");
	}
	if (argc < 2 && report) {
		// Dolphin starts a DOL with no arguments: args.txt, read once.
		static char line[64], *args[4];
		FILE *f = fopen("sd:/netprobe/args.txt", "r");

		if (f) {
			if (fgets(line, sizeof(line), f))
				for (argc = 1; argc < 4 && (args[argc] = strtok(argc == 1 ? line : NULL, " \r\n"));
						argc++)
					;
			argv = args;
			fclose(f);
			unlink("sd:/netprobe/args.txt");
		}
	}
	if (argc > 1)
		mode = argv[1];
	if (!strcmp(mode, "join")) {      // its KIND comes before SECONDS
		kind = argc > 2 ? argv[2] : "";
		--argc;
		++argv;
	}
	if (argc > 2)
		seconds = atoi(argv[2]);
	if (argc > 3)
		slot = atoi(argv[3]);
	if (seconds < 5 || seconds > 600)
		seconds = 60;
	if (slot < 0 || slot > 3)
		slot = 0;
	say("netprobe %s, %u s, IOS%d v%d, USB Gecko %s\n", mode, (unsigned) seconds,
		(int) IOS_GetVersion(), (int) IOS_GetRevision(),
		gecko < 0 ? "none" : gecko ? "in slot B" : "in slot A");

	if (kind) {
		mode_join(kind, seconds);
		goto out;
	}
	// NCD's buffers go in MEM2: a MEM1 one gave a wrong MAC on the bench Wii.
	answer = mem2(0x20);
	config = mem2(CONFIG_SIZE);
	scan_buf = mem2(SCAN_SIZE + 0x80);
	if (!answer || !config || !scan_buf) {
		say("no MEM2\n");
	} else if (open_ncd()) {
		if (!strcmp(mode, "info")) {
			mode_info();
		} else if (!strcmp(mode, "scan")) {
			mode_scan();
			if (!hung && net_start())
				watch(seconds, "after the scan");
		} else if (!strcmp(mode, "apply")) {
			mode_apply(seconds, slot);
		} else {
			mode_info();
			mode_watch(seconds);
		}
	}
out:
	say("done\n");
	if (report) {
		fclose(report);
		fatUnmount("sd:");
	}
	sleep(2);
	return 0;
}
