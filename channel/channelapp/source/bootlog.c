#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

#include <ogcsys.h>
#include <ogc/machine/processor.h>
#include <ogc/lwp_watchdog.h>

#include "../config.h"
#include "../build_tag.h"
#include "bootlog.h"
#include "devnet.h"
#include "gfx.h"

// The calls. Those made before the first frame are kept; later ones (the
// drive scan's polls go on all the time) reuse the oldest finished slot.
#define CALLS 96
#define SLOW_MS 50
// The TV list, when the menu is not up this long after the start.
#define SCREEN_AFTER_MS 5000

enum { FREE, IN, OUT };

static struct {
	const char *call;
	lwp_t thread;
	u32 in_ms, out_ms;
	s32 rc;
	u32 seq;
	u8 state;
	bool kept;
} calls[CALLS];
static u32 call_seq, dropped;

static struct {
	lwp_t id;
	const char *name;
} threads[10];
static u32 thread_count;

static volatile bool menu_up;
static mutex_t draw_lock = LWP_MUTEX_NULL;
static lwp_t screen_thread = LWP_THREAD_NULL;
static u8 screen_stack[8 * 1024] ATTRIBUTE_ALIGN(32);

void bootlog_thread(const char *name) {
	u32 level;

	_CPU_ISR_Disable(level);
	if (thread_count < sizeof(threads) / sizeof(*threads)) {
		threads[thread_count].id = LWP_GetSelf();
		threads[thread_count].name = name;
		thread_count++;
	}
	_CPU_ISR_Restore(level);
}

static const char *thread_name(lwp_t id, char *buf, size_t size) {
	u32 i;

	for (i = 0; i < thread_count; ++i)
		if (threads[i].id == id)
			return threads[i].name;
	snprintf(buf, size, "%08x", (unsigned) id);
	return buf;
}

static int take_slot(const char *call, lwp_t thread) {
	int i, slot = -1;
	u32 level;

	_CPU_ISR_Disable(level);
	for (i = 0; i < CALLS && slot < 0; ++i)
		if (calls[i].state == FREE)
			slot = i;
	// Full: the oldest finished call after the first frame, else any.
	for (i = 0; i < CALLS && slot < 0; ++i)
		if (calls[i].state == OUT && !calls[i].kept &&
				(slot < 0 || calls[i].seq < calls[slot].seq))
			slot = i;
	for (i = 0; i < CALLS && slot < 0; ++i)
		if (calls[i].state == OUT && (slot < 0 || calls[i].seq < calls[slot].seq))
			slot = i;
	if (slot >= 0) {
		if (calls[slot].state != FREE)
			dropped++;
		calls[slot].call = call;
		calls[slot].thread = thread;
		calls[slot].in_ms = devnet_boot_ms();
		calls[slot].out_ms = 0;
		calls[slot].rc = 0;
		calls[slot].seq = ++call_seq;
		calls[slot].state = IN;
		calls[slot].kept = !menu_up;
	} else {
		dropped++;
	}
	_CPU_ISR_Restore(level);
	return slot;
}

int bootlog_in(const char *call) {
	return take_slot(call, LWP_GetSelf());
}

// From a thread, or from the IPC interrupt (the probes, say false).
static void finish(int slot, s32 rc, bool say) {
	const char *call;
	u32 level, in_ms, out_ms;
	lwp_t thread;
	char buf[12];

	if (slot < 0 || slot >= CALLS)
		return;
	_CPU_ISR_Disable(level);
	calls[slot].out_ms = devnet_boot_ms();
	calls[slot].rc = rc;
	calls[slot].state = OUT;
	call = calls[slot].call;
	thread = calls[slot].thread;
	in_ms = calls[slot].in_ms;
	out_ms = calls[slot].out_ms;
	_CPU_ISR_Restore(level);
	if (say && out_ms - in_ms >= SLOW_MS)
		hlog("Start-up: %s (%s) took %u ms (in at %u), rc %d\n", call,
			 thread_name(thread, buf, sizeof(buf)), (unsigned) (out_ms - in_ms),
			 (unsigned) in_ms, (int) rc);
}

void bootlog_out(int slot, s32 rc) {
	finish(slot, rc, true);
}

// ---- The probes ---------------------------------------------------------------

// Opened with no wait: an answer, even "no such device", shows that IOS
// module answers. One that never answers stays logged in.
// No USB node: requests waiting in a wedged USB module hold up every other
// module's (1.15.17's four USB probes stopped ES and NAND for as long as the
// drive stayed in). bootlog_usb_check sends USB its only one.
static const char *const probe_paths[] = {
	"/dev/fs", "/dev/es", "/dev/sdio/slot0", "/dev/net/ip/top",
};
#define PROBES (sizeof(probe_paths) / sizeof(*probe_paths))
static char probe_names[PROBES][32];

static s32 probe_closed(s32 result, void *arg) {
	(void) result;
	(void) arg;
	return 0;
}

static s32 probe_opened(s32 result, void *arg) {
	finish((int) (intptr_t) arg, result, false);
	if (result >= 0)
		IOS_CloseAsync(result, probe_closed, NULL);
	return 0;
}

static void probe(void) {
	u32 i;

	for (i = 0; i < PROBES; ++i) {
		int slot;

		snprintf(probe_names[i], sizeof(probe_names[i]), "probe %s", probe_paths[i]);
		slot = take_slot(probe_names[i], LWP_GetSelf());
		if (slot >= 0 && IOS_OpenAsync(probe_paths[i], 0, probe_opened, (void *) (intptr_t) slot) < 0)
			finish(slot, -1, false);
	}
}

static volatile bool usb_answered;
static volatile s32 usb_rc;
static bool usb_stuck, usb_reloaded;

static s32 usb_step_done(s32 result, void *arg) {
	finish((int) (intptr_t) arg, result, false);
	usb_rc = result;
	usb_answered = true;
	return 0;
}

// A request just sent (`sent` is its IOS_*Async result; its callback logs
// `slot` out): waits until `start` + `ms` for the answer. False: none came.
static bool usb_step(int slot, s32 sent, u32 start, u32 ms) {
	if (sent < 0) {
		finish(slot, sent, false);
		usb_rc = sent;
		usb_answered = true;
	}
	while (!usb_answered && devnet_boot_ms() - start < ms)
		usleep(5 * 1000);
	return usb_answered;
}

#define USB_STEP(call, request) ({ \
	int _slot = take_slot(call, LWP_GetSelf()); \
	usb_answered = false; \
	usb_step(_slot, request, start, ms); })

// The requests WPAD_Init makes first, in its order: libogc's USB_Initialize
// opens /dev/usb/ven (USB 2.0) and asks its version, then the Bluetooth
// device is opened. 1.15.18 opened only /dev/usb/oh1, which answered in 2 ms
// while the USB 2.0 side was stuck, and WPAD_Init then waited 67 s.
bool bootlog_usb_check(u32 ms) {
	static const char ven[] ATTRIBUTE_ALIGN(32) = "/dev/usb/ven";
	static const char bt[] ATTRIBUTE_ALIGN(32) = "/dev/usb/oh1/57e/305";
	static u32 version[8] ATTRIBUTE_ALIGN(32);
	u32 start = devnet_boot_ms();
	s32 ven_fd = -1, bt_fd = -1;
	bool answered;

	answered = USB_STEP("probe /dev/usb/ven", IOS_OpenAsync(ven, 0, usb_step_done,
					   (void *) (intptr_t) _slot));
	if (answered)
		ven_fd = usb_rc;
	if (answered && ven_fd >= 0)
		answered = USB_STEP("probe ven version", IOS_IoctlAsync(ven_fd, 0, NULL, 0, version,
							sizeof(version), usb_step_done, (void *) (intptr_t) _slot));
	if (answered)
		answered = USB_STEP("probe /dev/usb/oh1/57e/305", IOS_OpenAsync(bt, 0, usb_step_done,
							(void *) (intptr_t) _slot));
	if (answered)
		bt_fd = usb_rc;
	// Closed only when all answered: a request still in IOS keeps its fd.
	if (answered) {
		if (ven_fd >= 0)
			IOS_CloseAsync(ven_fd, probe_closed, NULL);
		if (bt_fd >= 0)
			IOS_CloseAsync(bt_fd, probe_closed, NULL);
	}
	usb_stuck = !answered;
#ifdef HBC_TEST_USB_STUCK
	// Test builds only: as if USB had not answered (Dolphin always does).
	usb_stuck = true;
#endif
	return !usb_stuck;
}

// ---- The software unplug ------------------------------------------------------

// Hollywood's EHCI (USB 2.0) controller, uncached; HBC reaches it with
// AHBPROT. Its registers read as plain big-endian words.
#define EHCI_BASE 0xcd040000
#define HW_AHBPROT 0x0d800064
#define PORTSC_CONNECT 0x0001
#define PORTSC_ENABLE 0x0004
#define PORTSC_W1C 0x002a	// connect, enable and over-current change: write 1 clears
#define PORTSC_RESET 0x0100
#define PORTSC_OWNER 0x2000	// 1: the port belongs to the companion (OHCI) controller
#define EHCI_PORTS_MAX 4

#define PORTSC_CHANGE 0x0002	// connect status change

static bool usb_unplugged, usb_replugged;
static char port_names[2 * EHCI_PORTS_MAX][40];
static u32 stuck_ports[EHCI_PORTS_MAX];	// PORTSC of each port bootlog_usb_unplug disabled

// One logged change to a port: `set` and `clear` bits on what it reads now.
static u32 port_write(u32 reg, u32 i, const char *what, u32 set, u32 clear, int name) {
	u32 before = read32(reg), after;
	int slot;

	snprintf(port_names[name], sizeof(port_names[name]), "ehci port %u %04x %s",
			 (unsigned) i, (unsigned) (before & 0xffff), what);
	slot = take_slot(port_names[name], LWP_GetSelf());
	write32(reg, ((before & ~PORTSC_W1C) | set) & ~clear);
	usleep(2 * 1000);
	after = read32(reg);
	finish(slot, (s32) after, false);
	hlog("Start-up: EHCI port %u %s: %08x -> %08x\n", (unsigned) i, what, (unsigned) before,
		 (unsigned) after);
	return after;
}

// The EHCI state at each step, for HBCS "ehci": the controller's command,
// status and async list head. (IOS's queue heads, in its MEM2, read back as
// ffffffff on the PPC, so they are not dumped.)
static char ehci_dump[512];
static int ehci_len;

static void ehci_state(u32 op, const char *when) {
	if (ehci_len >= (int) sizeof(ehci_dump) - 80)
		return;
	ehci_len += snprintf(ehci_dump + ehci_len, sizeof(ehci_dump) - ehci_len,
		"%s%s: cmd %08x sts %08x async %08x", ehci_len ? "; " : "", when,
		(unsigned) read32(op), (unsigned) read32(op + 4), (unsigned) read32(op + 0x18));
	hlog("Start-up: EHCI %s\n", ehci_dump);
}

int bootlog_ehci_json(char *buf, int size) {
	return ehci_len ? snprintf(buf, size, ",\"ehci\":\"%s\"", ehci_dump) : 0;
}

// Waits up to `ms` for the USB request bootlog_usb_check is still waiting on.
static bool usb_wait(const char *after, u32 ms) {
	u32 start = devnet_boot_ms();

	while (!usb_answered && devnet_boot_ms() - start < ms)
		usleep(5 * 1000);
	hlog("Start-up: after the port %s the stuck USB request %s (rc %d) in %u ms\n", after,
		 usb_answered ? "answered" : "did not answer", (int) usb_rc,
		 (unsigned) (devnet_boot_ms() - start));
	return usb_answered;
}

// 1.15.19 with the port owner hand-off (dev Wii, 2026-11-08): the port still
// read connected and enabled to EHCI, and nothing answered. Its connect change
// was never acknowledged, so IOS58's driver is not looking at port events: the
// open transfer itself has to fail. The drive most likely NAKs forever (not an
// error, so the transfer never ends); a pulled drive answers nothing, three
// errors halt the transfer and the driver wakes. Disabling the port should
// stop the packets reaching the drive the same way; a port reset is tried
// next. The port is left disabled: IOS58 does not see the drive again until it
// is replugged.
bool bootlog_usb_unplug(u32 ms) {
	u32 caps, op, ports, i, regs[EHCI_PORTS_MAX], n = 0;

	if (read32(HW_AHBPROT) != 0xffffffff) {
		hlog("Start-up: no AHBPROT: no USB unplug\n");
		return false;
	}
	caps = read32(EHCI_BASE);
	op = EHCI_BASE + (caps & 0xff);
	ports = read32(EHCI_BASE + 4) & 0xf;
	hlog("Start-up: EHCI caps %08x, hcsparams %08x, configflag %08x, usbcmd %08x, usbsts %08x\n",
		 (unsigned) caps, (unsigned) read32(EHCI_BASE + 4), (unsigned) read32(op + 0x40),
		 (unsigned) read32(op), (unsigned) read32(op + 4));
	ehci_state(op, "stuck");
	if (ports > EHCI_PORTS_MAX)
		ports = EHCI_PORTS_MAX;
	for (i = 0; i < ports; ++i) {
		u32 reg = op + 0x44 + 4 * i, v = read32(reg);

		regs[i] = 0;
		if (!(v & PORTSC_CONNECT) || (v & PORTSC_OWNER)) {
			hlog("Start-up: EHCI port %u %08x: left alone\n", (unsigned) i, (unsigned) v);
			continue;
		}
		regs[i] = reg;
		stuck_ports[i] = reg;
		// Its connect change is cleared too, so a later one means the drive
		// came out (bootlog_usb_replug_needed). IOS58 never acknowledged it.
		port_write(reg, i, "disable", PORTSC_CHANGE, PORTSC_ENABLE, i);
		n++;
	}
	if (!n)	// nothing to unplug: main_pre falls back to IOS80
		return false;
	bool freed = usb_wait("disable", ms);

	ehci_state(op, "after disable");
	if (!freed) {
		for (i = 0; i < ports; ++i) {
			if (!regs[i])
				continue;
			port_write(regs[i], i, "reset", PORTSC_RESET, PORTSC_ENABLE, EHCI_PORTS_MAX + i);
			usleep(50 * 1000);	// USB 2.0: at least 50 ms for a root port
			write32(regs[i], read32(regs[i]) & ~(PORTSC_W1C | PORTSC_RESET | PORTSC_ENABLE));
			usleep(2 * 1000);
			hlog("Start-up: EHCI port %u after the reset: %08x\n", (unsigned) i,
				 (unsigned) read32(regs[i]));
		}
		usb_wait("reset", ms);
		ehci_state(op, "after reset");
	}
	usb_unplugged = usb_answered;
	return usb_answered;
}

bool bootlog_usb_stuck(void) {
	return usb_stuck;
}

bool bootlog_usb_unplugged(void) {
	return usb_unplugged;
}

void bootlog_usb_reloaded(void) {
	usb_reloaded = true;
}

bool bootlog_remotes_off(void) {
	return usb_stuck && !usb_reloaded && !usb_unplugged;
}

// A connect change or no device on a port that held the stuck drive: it was
// pulled (and maybe plugged back in, as a new device). A re-enabled port is
// not taken as one: IOS may re-enable the stuck drive itself.
bool bootlog_usb_replug_needed(void) {
	u32 i;

	if (!usb_stuck || usb_replugged)
		return false;
	if (read32(HW_AHBPROT) != 0xffffffff)
		return true;
	for (i = 0; i < EHCI_PORTS_MAX; ++i) {
		u32 v;

		if (!stuck_ports[i])
			continue;
		v = read32(stuck_ports[i]);
		if ((v & PORTSC_CHANGE) || !(v & PORTSC_CONNECT)) {
			usb_replugged = true;
			hlog("USB: port %u %08x: the stuck drive was unplugged\n", (unsigned) i,
				 (unsigned) v);
			return false;
		}
	}
	return true;
}

bool bootlog_usb_replugged(void) {
	return usb_replugged;
}

// ---- The TV list --------------------------------------------------------------

extern unsigned char console_font_8x16[];

#define COLS 76

// YUY2: Y0 Cb Y1 Cr, white on black, or on dark red for a call still in.
static u32 pixel_pair(int on0, int on1, u32 bg) {
	u32 y0 = on0 ? 235 : bg >> 24, y1 = on1 ? 235 : (bg >> 8) & 0xff;
	u32 cb = on0 || on1 ? 128 : (bg >> 16) & 0xff, cr = on0 || on1 ? 128 : bg & 0xff;

	return (y0 << 24) | (cb << 16) | (y1 << 8) | cr;
}

static void draw_row(u32 *xfb, u32 stride, u32 y0, const char *s, u32 bg) {
	u32 c, y, x;

	for (c = 0; c < COLS; c++) {
		unsigned char ch = *s ? (unsigned char) *s++ : ' ';
		const unsigned char *p = &console_font_8x16[16 * ch];

		for (y = 0; y < 16; y++) {
			unsigned char v = *p++;

			for (x = 0; x < 4; x++, v <<= 2)
				xfb[(y0 + y) * stride + 8 + c * 4 + x] = pixel_pair(v & 0x80, v & 0x40, bg);
		}
	}
}

static void call_row(char *row, size_t size, int i, u32 now) {
	char buf[12];
	const char *t = thread_name(calls[i].thread, buf, sizeof(buf));

	if (calls[i].state == IN)
		snprintf(row, size, "%7u %-6.6s %-38.38s NO ANSWER %u ms", (unsigned) calls[i].in_ms, t,
				 calls[i].call, (unsigned) (now - calls[i].in_ms));
	else
		snprintf(row, size, "%7u %-6.6s %-38.38s %6u ms rc %d", (unsigned) calls[i].in_ms, t,
				 calls[i].call, (unsigned) (calls[i].out_ms - calls[i].in_ms), (int) calls[i].rc);
}

static void draw_list(bool first) {
	GXRModeObj *rm = gfx_video_mode();
	u32 *xfb = gfx_xfb();
	u32 now = devnet_boot_ms(), stride, top, rows, r = 0, mark_ms = 0, level;
	int order[CALLS], n = 0, i, j, open = 0, start;
	const char *mark;
	char row[COLS + 1];

	if (!rm || !xfb)
		return;
	stride = rm->fbWidth / 2;
	top = rm->xfbHeight > 500 ? 48 : 24;
	rows = (rm->xfbHeight - 2 * top) / 16;
	if (first) {
		VIDEO_ClearFrameBuffer(rm, xfb, COLOR_BLACK);
		VIDEO_SetBlack(FALSE);
		VIDEO_Flush();
	}

	// The calls in the order they began; those still in all shown, then as
	// many of the latest finished ones as fit.
	_CPU_ISR_Disable(level);
	for (i = 0; i < CALLS; ++i)
		if (calls[i].state != FREE)
			order[n++] = i;
	_CPU_ISR_Restore(level);
	for (i = 1; i < n; ++i)
		for (j = i; j > 0 && calls[order[j]].seq < calls[order[j - 1]].seq; --j) {
			int t = order[j];

			order[j] = order[j - 1];
			order[j - 1] = t;
		}
	for (i = 0; i < n; ++i)
		open += calls[order[i]].state == IN;

	mark = devnet_last_boot_mark(&mark_ms);
	snprintf(row, sizeof(row), "HBC %s: no menu %u.%u s after the start", CHANNEL_BUILD_STR,
			 (unsigned) (now / 1000), (unsigned) (now % 1000 / 100));
	draw_row(xfb, stride, top + 16 * r++, row, COLOR_BLACK);
	if (usb_stuck && !usb_unplugged)
		draw_row(xfb, stride, top + 16 * r++,
				 "A USB drive is not responding: unplug it and HBC will go on.", COLOR_MAROON);
	snprintf(row, sizeof(row), "Last start-up step: %s at %u ms. %d call%s with no answer:",
			 mark ? mark : "none", (unsigned) mark_ms, open, open == 1 ? "" : "s");
	draw_row(xfb, stride, top + 16 * r++, row, COLOR_BLACK);
	draw_row(xfb, stride, top + 16 * r++, "     in thread  call into IOS", COLOR_BLACK);

	// Finished calls to skip so the list ends with the latest.
	start = n - open - ((int) rows - (int) r - open);
	for (i = 0; i < n && r < rows; ++i) {
		int k = order[i];

		if (calls[k].state == OUT && start > 0) {
			start--;
			continue;
		}
		call_row(row, sizeof(row), k, now);
		draw_row(xfb, stride, top + 16 * r++, row, calls[k].state == IN ? COLOR_MAROON : COLOR_BLACK);
	}
	while (r < rows)
		draw_row(xfb, stride, top + 16 * r++, "", COLOR_BLACK);
}

static void *screen_func(void *arg) {
	bool drawn = false;

	(void) arg;
	while (!menu_up) {
		if (devnet_boot_ms() >= SCREEN_AFTER_MS) {
			LWP_MutexLock(draw_lock);
			if (!menu_up) {
				draw_list(!drawn);
				drawn = true;
			}
			LWP_MutexUnlock(draw_lock);
			usleep(500 * 1000);
		} else {
			usleep(100 * 1000);
		}
	}
	return NULL;
}

void bootlog_start(void) {
	bootlog_thread("main");
	probe();
	if (LWP_MutexInit(&draw_lock, false) < 0)
		return;
	// Above the main thread: it shows up even when start-up is busy, not
	// only when it waits on IOS. It sleeps between the draws.
	LWP_CreateThread(&screen_thread, screen_func, NULL, screen_stack, sizeof(screen_stack), 80);
}

void bootlog_menu_up(void) {
	menu_up = true;
	if (draw_lock != LWP_MUTEX_NULL) {
		LWP_MutexLock(draw_lock);
		LWP_MutexUnlock(draw_lock);
	}
	devnet_boot_mark("first_frame");
}

// ---- HBCS ---------------------------------------------------------------------

int bootlog_json(char *buf, int size) {
	int n, i, add;
	u32 first = 1;
	char tbuf[12];

	n = snprintf(buf, size, ",\"calls\":{\"total\":%u,\"dropped\":%u,\"list\":[",
				 (unsigned) call_seq, (unsigned) dropped);
	// In the order they began.
	for (;;) {
		int next = -1;

		for (i = 0; i < CALLS; ++i)
			if (calls[i].state != FREE && calls[i].seq >= first &&
					(next < 0 || calls[i].seq < calls[next].seq))
				next = i;
		// Room for the longest entry and the end, so the reply stays JSON.
		if (next < 0 || size - n < 160)
			break;
		first = calls[next].seq + 1;
		if (calls[next].state == IN)
			add = snprintf(buf + n, size - n, "%s{\"call\":\"%s\",\"thread\":\"%s\",\"in\":%u,"
						   "\"out\":null}", buf[n - 1] == '[' ? "" : ",", calls[next].call,
						   thread_name(calls[next].thread, tbuf, sizeof(tbuf)),
						   (unsigned) calls[next].in_ms);
		else
			add = snprintf(buf + n, size - n, "%s{\"call\":\"%s\",\"thread\":\"%s\",\"in\":%u,"
						   "\"out\":%u,\"rc\":%d}", buf[n - 1] == '[' ? "" : ",", calls[next].call,
						   thread_name(calls[next].thread, tbuf, sizeof(tbuf)),
						   (unsigned) calls[next].in_ms, (unsigned) calls[next].out_ms,
						   (int) calls[next].rc);
		n += add > 0 ? add : 0;
	}
	if (n < size)
		n += snprintf(buf + n, size - n, "]}");
	return n < size ? n : size - 1;
}
