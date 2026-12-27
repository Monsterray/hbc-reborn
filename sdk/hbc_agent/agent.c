// The in-app agent: HBC's developer protocol (docs/devnet.md) inside a
// running app, plus a crash recorder. See hbc_agent.h for the API.
//
// One thread, below the app's, accepts connections on the Wiiload port and
// answers HBCV, HBCS, HBCF (the same file requests as HBC, from
// channel/channelapp/source/devfile.c), HBCN and HBCX (exit to HBC). A
// Wiiload upload (HAXX) cannot run here; the agent answers it by exiting to
// HBC, so the client's next attempt reaches HBC itself. `hbc.py run` does
// that sequence for you. It also keeps the app's recent output for the
// overlay's Log page (overlay.c, which is linked only by apps that call
// hbc_agent_home()).

#include <errno.h>
#include <stdarg.h>
#include <malloc.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <sys/iosupport.h>

#include <ogcsys.h>
#include <ogc/cache.h>
#include <ogc/lwp_watchdog.h>
#include <ogc/machine/processor.h>
#include <network.h>

#include "ogc_flavor.h"
#if AGENT_TUXEDO
#include <tuxedo/ppc/exception.h>
#include <tuxedo/thread.h>
#else
#include <stddef.h>
#include <ogc/context.h>
#include <ogc/libversion.h>
#include <ogc/machine/asm.h>   // C sees only its frame offsets and SPR numbers
// libogc2 r1 (September 2026, the first to define _LIBOGC2_REVISION_) names
// frame_context's fields in lower case; the layout is unchanged.
#endif

#include "../../channel/channelapp/config.h"
#include "devfile.h"
#include "devstream.h"
#include "tcp.h"
#include "discover.h"
#include "agent_int.h"

#define HBC_NETLOG_LAYOUT_ONLY
#include "../hbc_netlog/hbc_netlog.h"
#include "../netjoin/netjoin.h"
#include "hbc_agent.h"

#define AGENT_STACK (12 * 1024)
#define AGENT_PROTO 5
#define AGENT_DEFAULT_PRIO 40
// Transfers run a little above the agent's idle priority, still below the
// app's main thread.
#define AGENT_TRANSFER_BOOST 8
#define AGENT_ACCEPT_POLL_MS 200
#define AGENT_RETRY_MS 1000
// After the network went away under the agent. An app that closes it is
// usually on its way out, and a start then would run into the IOS reload.
#define AGENT_RESTART_MS 5000

_Static_assert(HBC_CRASH_ADDR >= HBC_NETLOG_KEEP_ADDR + sizeof(hbc_netlog_block),
			   "the crash block must not overlap the kept log target");
_Static_assert(HBC_LASTLOG_ADDR >= HBC_CRASH_ADDR + sizeof(hbc_crash_block),
			   "the kept log must not overlap the crash block");
_Static_assert(__builtin_offsetof(hbc_crash_block, kind) == 4 * HBC_CRASH_V1_WORDS,
			   "a version 1 crash block ended where kind starts");

// libogc: seconds its crash screen shows before returning to the loader.
extern void __exception_setreload(int t);

static const char *device_names[] = { "sd", "usb", "carda", "cardb", "usb2" };
#define DEVICES (sizeof(device_names) / sizeof(device_names[0]))

static hbc_agent_config cfg;
static lwp_t thread = LWP_THREAD_NULL;
static u8 *stack;
static u64 start_ticks;

#define EXIT_S 15   // hbc_agent_fatal()'s exit() may take this long

// Set by hbc_agent_fatal() as it calls exit(): the time by which exit() has
// reloaded HBC, or the monitor takes the way out.
static volatile u64 exit_by;
static volatile bool exit_requested;
// The app is on its way out: the agent's thread ends, and starts no network.
volatile bool agent_exiting;

// hbc_agent_stop(). Each agent thread runs while the generation it started
// with is current; a stop moves to the next, and the thread ends as it next
// wakes, touching nothing. One that stop gave up waiting for (blocked in
// IOS) finds its generation in `abandoned` and leaves even its sockets.
enum { AGENT_OFF, AGENT_RUNNING, AGENT_STOPPED };
static volatile int state;
static volatile u32 gen, abandoned = ~0u;
static volatile u32 agent_ended = ~0u, monitor_ended = ~0u;   // the last generation that ended
static volatile s32 listen_sock = -1;
// UDP discovery (HBCU) on the same port. Kept here, like listen_sock, so a
// stop that gives up on the thread can still free the port for the app.
static volatile s32 discover_sock = -1;
static volatile bool in_request;
#if AGENT_TUXEDO
static PPCExcptPanicFn prev_panic;
#endif

volatile int hbc_agent_log_muted;

// The agent thread's own cost, for the status reply: its wake-ups while
// idle and the time they took (checking for a connection), and the time
// spent answering requests.
static u32 idle_wakes;
static u64 idle_ticks, request_ticks;
// overlay.c's, when the app links it (agent_int.h): weak, so NULL without it.
int agent_wpad_handles(void) __attribute__((weak));
int agent_remote_diag(char *buf, int size) __attribute__((weak));
int agent_overlay_state(char *buf, int size) __attribute__((weak));
int agent_overlay_cost_json(char *buf, int size) __attribute__((weak));
void agent_overlay_stop(void) __attribute__((weak));
volatile bool agent_crash_stay;
volatile bool agent_listen_enabled = true;

// ---- The app's recent output, for the overlay's Log page ----------------

#define LOG_SIZE AGENT_LOG_SIZE

// Kept static: log_write runs at any time and the crash path reads it, so
// neither may malloc.
static char log_ring[LOG_SIZE];
static u32 log_head, log_len;
static u32 log_writes;   // how many writes so far: the overlay copies only after a new one
static const devoptab_t *log_prev_out, *log_prev_err;

static ssize_t log_write(const devoptab_t *prev, struct _reent *r, void *fd, const char *ptr,
						 size_t len) {
	u32 level;

	// Interrupts off for two memcpy of at most LOG_SIZE bytes in all.
	_CPU_ISR_Disable(level);
	log_head = agent_ring_put(log_ring, LOG_SIZE, log_head, ptr, len);
	log_len = len >= LOG_SIZE || log_len + len > LOG_SIZE ? LOG_SIZE : log_len + len;
	log_writes++;
	_CPU_ISR_Restore(level);
	if (prev && prev->write_r)
		prev->write_r(r, fd, ptr, len);
	return len;
}

void agent_log_raw(const char *s, u32 len) {
	log_write(NULL, NULL, NULL, s, len);
}

static ssize_t log_write_out(struct _reent *r, void *fd, const char *ptr, size_t len) {
	return log_write(log_prev_out, r, fd, ptr, len);
}

static ssize_t log_write_err(struct _reent *r, void *fd, const char *ptr, size_t len) {
	return log_write(log_prev_err, r, fd, ptr, len);
}

static devoptab_t log_dotab_out = { .name = "hbcagent", .write_r = log_write_out };
static devoptab_t log_dotab_err = { .name = "hbcagent", .write_r = log_write_err };

// ---- The kept log: the ring's end, in MEM2 for HBC after the reload -------

static volatile bool lastlog_done;
static u32 lastlog_why;

// The app's name for a record, unless the app's crash took the pointer.
static const char *record_name(void) {
	return cfg.name && agent_ram((u32) cfg.name, 1) ? cfg.name : "app";
}

// Runs wherever the app stops, in an exception too (FP off): integer only.
static void lastlog_write(u32 why) {
	hbc_lastlog_block *b = (hbc_lastlog_block *) HBC_LASTLOG_ADDR;
	u32 n = log_len < HBC_LASTLOG_SIZE ? log_len : HBC_LASTLOG_SIZE;
	u32 start = (log_head + LOG_SIZE - n) % LOG_SIZE, i;

	// The log target reaches HBC's MEM2 copy only now: while the app runs,
	// that MEM2 is the app's (hbc_netlog.h). Every way out comes here.
	memcpy((void *) HBC_NETLOG_KEEP_ADDR, (void *) HBC_NETLOG_ADDR, sizeof(hbc_netlog_block));
	DCFlushRange((void *) HBC_NETLOG_KEEP_ADDR, sizeof(hbc_netlog_block));
	if (lastlog_done)
		return;
	lastlog_done = true;
	lastlog_why = why;
	memset(b, 0, sizeof(*b));
	b->magic = HBC_LASTLOG_MAGIC;
	b->version = HBC_LASTLOG_VERSION;
	b->why = why;
	b->len = n;
	b->uptime_ms = start_ticks ? agent_uptime_ms() : 0;
	strncpy(b->app, record_name(), sizeof(b->app) - 1);
	for (i = 0; i < n; ++i)
		b->text[i] = log_ring[(start + i) % LOG_SIZE];
	b->check = hbc_lastlog_check(b);
	DCFlushRange(b, sizeof(*b));
}

void agent_lastlog(u32 why) {
	lastlog_write(why);
}

// The Wii's clock in seconds, for the crash block's reset_s. The time base
// starts over at a reset, so it is anchored to the RTC (time()) once, at
// hbc_agent_init(); the way out, with interrupts off, reads only the time base.
static u32 clock_base;

static u32 clock_s(void) {
	return clock_base + (u32) ticks_to_secs(gettime());
}

// way_out.c, with interrupts off: the step into the log ring (no stdout:
// libogc's IPC is not to be used now), the crash block's way out (after its
// version 2 check, which it leaves alone) and the kept log. A reset also
// records when, for the next agent's reset-loop guard.
void agent_way_out_note(u32 way, const char *text) {
	hbc_crash_block *b = (hbc_crash_block *) HBC_CRASH_ADDR;

	agent_log_raw(text, strlen(text));
	if (b->magic == HBC_CRASH_MAGIC && b->version == HBC_CRASH_VERSION &&
			b->check == hbc_crash_check(b)) {
		b->way_magic = HBC_CRASH_WAY_MAGIC;
		b->way_out = way;
		if (way == HBC_WAY_RESET || way == HBC_WAY_STM_RESET)
			b->reset_s = clock_s();
		b->way_check = hbc_crash_way_check(b);
		DCFlushRange(b, sizeof(*b));
	}
	if (lastlog_done) {
		lastlog_done = false;
		lastlog_write(lastlog_why);
	}
}

// The reset-loop guard. A crash block that outlived a reset the last agent
// chose is still there when the app the console booted next starts (HBC
// takes it as it starts, so this is an autoboot into another agent app):
// if that reset was under 10 minutes ago, this agent tries no reset of its
// own, so a Wii whose autoboot wedges at once stops instead of looping.
// Read at hbc_agent_init(), before the app's MEM2 may cover the block.
static bool reset_recent;

static void note_last_reset(void) {
	const hbc_crash_block *b = (const hbc_crash_block *) HBC_CRASH_ADDR;
	u32 now = clock_s();

	DCInvalidateRange((void *) b, sizeof(*b));
	reset_recent = b->magic == HBC_CRASH_MAGIC && b->version == HBC_CRASH_VERSION &&
				   b->check == hbc_crash_check(b) && b->way_magic == HBC_CRASH_WAY_MAGIC &&
				   b->way_check == hbc_crash_way_check(b) &&
				   (b->way_out == HBC_WAY_RESET || b->way_out == HBC_WAY_STM_RESET) &&
				   now - b->reset_s < 600;
}

bool agent_reset_recently(void) {
	return reset_recent;
}

static void lastlog_at_exit(void) {
	agent_exiting = true;
	if (state == AGENT_RUNNING)
		lastlog_write(HBC_LASTLOG_EXIT);
}

u32 agent_log_text(char *dst, u32 size) {
	u32 level, start, n, i;

	if (!dst || !size)
		return 0;
	_CPU_ISR_Disable(level);
	n = log_len < size - 1 ? log_len : size - 1;
	start = (log_head + LOG_SIZE - n) % LOG_SIZE;
	for (i = 0; i < n; ++i)
		dst[i] = log_ring[(start + i) % LOG_SIZE];
	dst[n] = 0;
	_CPU_ISR_Restore(level);
	return n;
}

u32 agent_log_writes(void) {
	return log_writes;
}

// ---- App slots beside Exit ------------------------------------------------

static struct {
	char label[16];
	void (*press)(void *user);
	void *user;
	char title[40];
	const hbc_agent_item *items;
	int count;
} slots[2];

void hbc_agent_set_slot(int slot, const char *label, void (*press)(void *user), void *user) {
	if (slot < 0 || slot > 1)
		return;
	snprintf(slots[slot].label, sizeof(slots[slot].label), "%s", label ? label : "");
	slots[slot].press = label ? press : NULL;
	slots[slot].user = user;
}

void hbc_agent_set_slot_menu(int slot, const char *label, const char *title,
							 const hbc_agent_item *items, int count) {
	if (slot < 0 || slot > 1)
		return;
	hbc_agent_set_slot(slot, label, NULL, NULL);
	snprintf(slots[slot].title, sizeof(slots[slot].title), "%s", title ? title : "");
	slots[slot].items = label ? items : NULL;
	slots[slot].count = label && items ? agent_menu_count(count) : 0;
}

const hbc_agent_item *agent_slot_menu(int slot, const char **title, int *count) {
	*title = slots[slot].title;
	*count = slots[slot].count;
	return slots[slot].items;
}

const char *agent_slot_label(int slot) {
	if (slot == 1 && !slots[1].press && !slots[1].count)
		return "Shot";
	return slots[slot].label;
}

void agent_slot_press(int slot) {
	if (slots[slot].press)
		slots[slot].press(slots[slot].user);
}

void agent_slot_item_press(int arg) {
	int slot = arg / 16, i;

	if (slot < 0 || slot > 1)
		return;
	i = agent_menu_item(arg, slots[slot].count);
	if (i >= 0 && slots[slot].items[i].press)
		slots[slot].items[i].press(slots[slot].items[i].user);
}

// ---- Keys from the PC (HBCK), for driving the overlay without hands ------

#define KEYS 64

static char keys[KEYS];
static u32 key_head, key_count;

int agent_key_pop(void) {
	u32 level;
	int k = 0;

	_CPU_ISR_Disable(level);
	if (key_count) {
		k = keys[key_head];
		key_head = (key_head + 1) % KEYS;
		key_count--;
	}
	_CPU_ISR_Restore(level);
	return k;
}

// Drop every queued key. The overlay takes one key per 12 frames, so keys
// typed faster than that are still queued when it closes, and a queued 'h'
// would open HOME again.
void agent_key_clear(void) {
	u32 level;

	_CPU_ISR_Disable(level);
	key_head = key_count = 0;
	_CPU_ISR_Restore(level);
}

bool hbc_agent_home_pending(void) {
	u32 level;
	bool home = false;

	if (state == AGENT_STOPPED)
		return false;

	// The overlay is closed, so only HOME means anything: drop whatever
	// comes before it, or a stray key would block every HOME behind it.
	_CPU_ISR_Disable(level);
	while (key_count && !home) {
		home = keys[key_head] == 'h';
		key_head = (key_head + 1) % KEYS;
		key_count--;
	}
	_CPU_ISR_Restore(level);
	return home;
}

static void push_keys(const u8 *k, u32 n) {
	u32 level, i;

	_CPU_ISR_Disable(level);
	for (i = 0; i < n && key_count < KEYS; ++i)
		if (strchr("udlrabh12w", k[i])) {
			keys[(key_head + key_count) % KEYS] = k[i];
			key_count++;
		}
	_CPU_ISR_Restore(level);
}

void hbc_agent_push_keys(const char *k) {
	if (k)
		push_keys((const u8 *) k, strlen(k));
}

// ---- The picture on the TV (HBCP) ----------------------------------------

static u16 screen_w, screen_h;

void agent_set_screen_size(u16 w, u16 h) {
	screen_w = w;
	screen_h = h;
}

// Reply: u32 width, u32 height, then the YUYV framebuffer VI is showing.
static void send_screen(s32 s) {
	const u8 *fb = VIDEO_GetCurrentFramebuffer();
	u32 size;
	u8 dims[8];

	if (!screen_w) {
		GXRModeObj *m = VIDEO_GetPreferredMode(NULL);

		screen_w = m->fbWidth;
		screen_h = m->xfbHeight;
	}
	size = screen_w * screen_h * 2;

	if (!fb) {
		devfile_reply(s, -ENODEV, NULL, 0);
		return;
	}
	// Read through the cache, after writing back and dropping its lines:
	// uncached, every byte is a bus transaction (about 30 ms a frame).
	fb = agent_cached((void *) fb);
	DCFlushRange((void *) fb, size);
	dims[0] = dims[1] = dims[4] = dims[5] = 0;
	dims[2] = screen_w >> 8;
	dims[3] = screen_w;
	dims[6] = screen_h >> 8;
	dims[7] = screen_h;
	{
		u8 hdr[8] = { 0, 0, 0, 0, (8 + size) >> 24, (8 + size) >> 16, (8 + size) >> 8, 8 + size };

		if (devfile_send_all(s, hdr, 8) && devfile_send_all(s, dims, 8))
			devfile_send_all(s, fb, size);
	}
}

static u16 get_u16(const u8 *p);
static int lasting_json(char *buf, int size);

bool hbc_agent_handle(s32 s, const u8 *hdr) {
	if (!memcmp(hdr, "HBCK", 4)) {
		u8 k[KEYS];
		u32 n = get_u16(hdr + 4);

		if (n > KEYS || (n && !tcp_read(s, k, n, NULL, NULL))) {
			devfile_reply(s, -EINVAL, NULL, 0);
		} else {
			push_keys(k, n);
			devfile_reply(s, 0, NULL, 0);
		}
		return true;
	}
	if (!memcmp(hdr, "HBCP", 4)) {
		send_screen(s);
		return true;
	}
	if (!memcmp(hdr, "HBCH", 4)) {
		// The hardware and settings DEV > Info shows, as JSON (info.c).
		char *json = malloc(8192);
		s32 n = json ? agent_info_json(json, 8192, get_u16(hdr + 4)) : -ENOMEM;

		devfile_reply(s, n < 0 ? n : 0, json, n < 0 ? 0 : n);
		free(json);
		return true;
	}
	return false;
}

const hbc_agent_config *agent_cfg(void) {
	return &cfg;
}

u32 agent_uptime_ms(void) {
	return ticks_to_millisecs(diff_ticks(start_ticks, gettime()));
}

static u16 get_u16(const u8 *p) {
	return (p[0] << 8) | p[1];
}

// Copy src into dst (size bytes) with anything JSON would need to quote
// replaced by '?'.
static void json_safe(char *dst, const char *src, size_t size) {
	size_t i;

	for (i = 0; i + 1 < size && src && src[i]; ++i)
		dst[i] = src[i] >= 0x20 && src[i] < 0x7f && src[i] != '"' && src[i] != '\\'
				? src[i] : '?';
	dst[i] = 0;
}

// The stack was zeroed before the thread started; the lowest byte still zero
// marks how deep it has reached. libogc2 and libogc 1.x write 0xDEADBABE into
// the lowest word when the thread starts, so the scan starts above it.
static u32 stack_used(void) {
	u32 i = 0;

	if (*(u32 *) stack == 0xdeadbabe)
		i = 4;
	for (; i < AGENT_STACK && !stack[i]; ++i)
		;
	return AGENT_STACK - i;
}

// Each part is added with agent_jcat up to lim, so a reply that would not fit
// never runs past buf: it ends at the last whole member instead, with
// "truncated":true (agent_json_end).
static int status_json(char *buf, int size) {
	hbc_netlog_block *block = (hbc_netlog_block *) HBC_NETLOG_ADDR;
	const devfile_transfer *last = &devfile_last;
	struct mallinfo heap = mallinfo();
	char name[48], version[32], dev[8];
	u32 ip = net_gethostip();
	bool first = true;
	int n = 0, lim = size - AGENT_JSON_TAIL, mark = 0;
	u32 i;

	json_safe(name, cfg.name, sizeof(name));
	json_safe(version, cfg.version, sizeof(version));

	agent_jcat(buf, &n, lim,
			"{\"agent\":true,\"version\":\"%s\",\"agent_version\":\"%d.%d.%d\",\"proto\":%d,\"app\":\"%s\","
			"\"app_version\":\"%s\",\"uptime_ms\":%u,\"ios\":%d,\"ios_revision\":%d,"
			"\"ahbprot\":%s,\"arena1_free\":%u,\"arena2_free\":%u,\"heap_free\":%u,\"heap_arena\":%u,"
			"\"agent_stack_used\":%u,\"agent_stack_size\":%u,"
			"\"ip\":\"%u.%u.%u.%u\",\"exit_requested\":%s,\"inserted\":[",
			CHANNEL_VERSION_STR, HBC_AGENT_VERSION_MAJOR, HBC_AGENT_VERSION_MINOR,
			HBC_AGENT_VERSION_PATCH, AGENT_PROTO, name, version, agent_uptime_ms(),
			IOS_GetVersion(), IOS_GetRevision(),
			agent_ahbprot_open() ? "true" : "false",
			SYS_GetArena1Size(), SYS_GetArena2Size(), heap.fordblks, heap.arena,
			stack_used(), AGENT_STACK,
			ip >> 24, (ip >> 16) & 0xff, (ip >> 8) & 0xff, ip & 0xff,
			exit_requested ? "true" : "false");

	// The devices the app has mounted; the first is the "device".
	dev[0] = 0;
	for (i = 0; i < DEVICES; ++i) {
		char probe[8];

		snprintf(probe, sizeof(probe), "%s:", device_names[i]);
		if (FindDevice(probe) < 0)
			continue;
		agent_jcat(buf, &n, lim, "%s\"%s\"", first ? "" : ",", device_names[i]);
		if (first)
			strcpy(dev, device_names[i]);
		first = false;
	}
	if (dev[0])
		agent_jcat(buf, &n, lim, "],\"device\":\"%s\"", dev);
	else
		agent_jcat(buf, &n, lim, "],\"device\":null");
	agent_json_mark(n, size, &mark);

	DCInvalidateRange(block, sizeof(*block));
	if (hbc_netlog_valid(block))
		agent_jcat(buf, &n, lim, ",\"log\":\"%u.%u.%u.%u:%u\"",
				block->ip >> 24, (block->ip >> 16) & 0xff, (block->ip >> 8) & 0xff,
				block->ip & 0xff, block->port);
	else
		agent_jcat(buf, &n, lim, ",\"log\":null");
	agent_json_mark(n, size, &mark);

	if (last->op)
		agent_jcat(buf, &n, lim, ",\"last\":{\"op\":\"%c\",\"bytes\":%u,"
				"\"wire\":%u,\"ms\":%u,\"net_ms\":%u,\"disk_ms\":%u,\"cpu_ms\":%u}",
				last->op, last->bytes, last->st.wire,
				(u32) ticks_to_millisecs(last->total),
				(u32) ticks_to_millisecs(last->st.net),
				(u32) ticks_to_millisecs(last->st.disk),
				(u32) ticks_to_millisecs(last->st.cpu));
	agent_json_mark(n, size, &mark);
	if (agent_wpad_handles)
		agent_jcat(buf, &n, lim, ",\"wpad_handles\":%s",
				agent_wpad_handles() ? "true" : "false");
	agent_json_mark(n, size, &mark);
	if (agent_remote_diag) {
		agent_jcat(buf, &n, lim, ",\"remotes\":");
		n += agent_remote_diag(buf + n, lim - n);
	}
	agent_json_mark(n, size, &mark);
	// What the HOME overlay cost the last time it was open.
	if (agent_overlay_cost_json)
		n += agent_overlay_cost_json(buf + n, lim - n);
	agent_json_mark(n, size, &mark);
	agent_jcat(buf, &n, lim, ",\"agent_idle_wakes\":%u,\"agent_idle_us\":%u,"
			"\"agent_request_ms\":%u", idle_wakes, (u32) ticks_to_microsecs(idle_ticks),
			(u32) ticks_to_millisecs(request_ticks));
	agent_json_mark(n, size, &mark);
	if (agent_overlay_state)
		n += agent_overlay_state(buf + n, lim - n);
	agent_json_mark(n, size, &mark);
	n += safety_json(buf + n, lim - n);
	agent_json_mark(n, size, &mark);
	n += lasting_json(buf + n, lim - n);
	agent_json_mark(n, size, &mark);
	// The Wii's clock, the one file times (op L, S) come from.
	agent_jcat(buf, &n, lim, ",\"time\":%lld", (long long) time(NULL));
	agent_json_mark(n, size, &mark);
	agent_jcat(buf, &n, lim, ",\"tcp_last_failure\":\"%s\"}", tcp_last_failure());
	return agent_json_end(buf, n, size, mark);
}

// HBCN: the log target for the apps after this one, in low memory, where
// HBC reads it. Its MEM2 copy, which HBC restores after its title launch, is
// written as the app stops (lastlog_write): nothing of the agent's touches
// the app's MEM2 while it runs.
static void set_log_target(u32 ip, u16 port) {
	hbc_netlog_block *block = (hbc_netlog_block *) HBC_NETLOG_ADDR;

	hbc_netlog_fill(block, ip, port);
	DCFlushRange(block, sizeof(*block));
}

// Leaves the app for HBC, through the reload stub like any other exit().
void agent_exit(void) {
	exit_requested = agent_exiting = true;

	if (cfg.app_polls_exit) {
		u64 t = gettime();

		while (ticks_to_millisecs(diff_ticks(t, gettime())) < cfg.exit_grace_ms)
			usleep(50 * 1000);
	}

	// The app did not exit by itself (or does not poll): do it here, above
	// the app's threads so they cannot run into a half-shut-down system.
	LWP_SetThreadPriority(LWP_GetSelf(), LWP_PRIO_HIGHEST);
	if (cfg.on_exit)
		cfg.on_exit(cfg.user);
	exit(0);
}

// The Power button (safety.c): the app's on_exit, then libogc powers off,
// writing back SD and USB on the way (safety.c's reset function).
void agent_power_off(void) {
	exit_requested = agent_exiting = true;
	LWP_SetThreadPriority(LWP_GetSelf(), LWP_PRIO_HIGHEST);
	if (cfg.on_exit)
		cfg.on_exit(cfg.user);
	lastlog_write(HBC_LASTLOG_POWER);
	SYS_ResetSystem(SYS_POWEROFF, 0, 0);
	__reload();
}

static void handle(s32 s, const u8 *hdr, u32 client_ip) {
	if (!memcmp(hdr, "HBCV", 4)) {
		static const char version[] = CHANNEL_VERSION_STR " agent";

		tcp_write(s, (const u8 *) version, sizeof(version), NULL, NULL);
	} else if (!memcmp(hdr, "HBCS", 4)) {
		// Taken for this reply only (4 KB), not kept static.
		char *json = malloc(4096);

		if (json)
			devfile_reply(s, 0, json, status_json(json, 4096));
		else
			devfile_reply(s, -ENOMEM, NULL, 0);
		free(json);
	} else if (!memcmp(hdr, "HBCF", 4)) {
		devfile_handle(s, hdr, cfg.priority + AGENT_TRANSFER_BOOST, cfg.priority, NULL);
		devstream_release();
	} else if (!memcmp(hdr, "HBCN", 4)) {
		set_log_target(client_ip, get_u16(hdr + 4));
		devfile_reply(s, 0, NULL, 0);
	} else if (!memcmp(hdr, "HBCL", 4)) {
		// The log so far: the same header line as HBC's kept log, "live".
		char *reply = malloc(AGENT_HBCL_HEADER + HBC_LASTLOG_SIZE + 1);

		if (reply) {
			int n = agent_hbcl_header(reply, agent_uptime_ms(), record_name());

			// the newest HBC_LASTLOG_SIZE bytes
			n += agent_log_text(reply + n, HBC_LASTLOG_SIZE + 1);
			devfile_reply(s, 0, reply, n);
		} else {
			devfile_reply(s, -ENOMEM, NULL, 0);
		}
		free(reply);
	} else if (hbc_agent_handle(s, hdr)) {
	} else if (!memcmp(hdr, "HBCX", 4)) {
		devfile_reply(s, 0, NULL, 0);
		tcp_close(s);
		if (state == AGENT_RUNNING)
			agent_exit();
		return;
	} else if (!memcmp(hdr, "HAXX", 4)) {
		// Uploads need HBC's loader. Close without reading, so the client
		// sees the upload fail, and go back to HBC for the retry.
		net_close(s);
		if (state == AGENT_RUNNING)
			agent_exit();
		return;
	} else {
		devfile_reply(s, -ENOSYS, NULL, 0);
	}
	tcp_close(s);
}

// The agent thread runs: its generation is current and the app is not leaving.
static bool may_run(u32 my) {
	return my == gen && !agent_exiting;
}

// It may use the network: listening is on too (hbc_agent_listen(), the
// overlay's switch).
static bool may_listen(u32 my) {
	return may_run(my) && agent_listen_enabled;
}

// Sleeps ms in short steps, ending early once listening may not go on, so a
// stop or hbc_agent_listen(false) never waits out a retry's second.
static void nap(u32 my, u32 ms) {
	for (; ms && may_listen(my); ms -= ms < 50 ? ms : 50)
		usleep((ms < 50 ? ms : 50) * 1000);
}

// Starts the network unless it is up or starting; 0 once it is up.
static s32 net_start(u32 my) {
	s32 res = netjoin_status();

	if (res < 0 && res != -EBUSY && (res = netjoin_start()) < 0)
		return res;
	while ((res = netjoin_status()) == -EBUSY && may_listen(my))
		usleep(50 * 1000);
	return res < 0 ? res : 0;
}

// tcp_listen(), but on every address: a listener bound to the Wii's own hears
// nothing once that has changed.
static s32 listen_open(void) {
	struct sockaddr_in sa;
	u32 reuse = 1;
	s32 s = tcp_socket(), res;

	if (s < 0)
		return s;
	net_setsockopt(s, SOL_SOCKET, SO_REUSEADDR, &reuse, sizeof(reuse));
	memset(&sa, 0, sizeof(sa));
	sa.sin_family = AF_INET;
	sa.sin_len = sizeof(sa);
	sa.sin_port = htons(LD_TCP_PORT);
	sa.sin_addr.s_addr = INADDR_ANY;
	if ((res = net_bind(s, (struct sockaddr *) &sa, sizeof(sa))) < 0 ||
			(res = net_listen(s, 3)) < 0) {
		net_close(s);
		return res;
	}
	return s;
}

static void *agent_thread(void *arg) {
	struct sockaddr_in sa;
	u32 len_sa, mask = 0, my = (u32) arg;
	s32 ls = -1, udp = -1, s;
	u8 hdr[16];

	while (may_run(my)) {
		safety_poll(false);
		// hbc_agent_listen(false) or the overlay's "hbc.py connection" switch.
		if (!may_listen(my)) {
			if (ls >= 0) {
				net_close(ls);
				ls = listen_sock = -1;
			}
			if (udp >= 0) {
				net_close(udp);
				udp = discover_sock = -1;
			}
			usleep(AGENT_ACCEPT_POLL_MS * 1000);
			continue;
		}
		if (ls < 0) {
			if (net_start(my) < 0) {
				nap(my, AGENT_RETRY_MS);
				continue;
			}
			if (!may_listen(my))
				continue;
			mask = net_gethostip() & 0xffff0000;
			ls = listen_sock = listen_open();
			if (ls < 0) {
				if (ls == -ENETRESET && may_run(my))
					netjoin_stop();
				nap(my, net_get_status() ? AGENT_RESTART_MS : AGENT_RETRY_MS);
				continue;
			}
			s = discover_open();
			if (s >= 0)
				udp = discover_sock = s;
		}

		// Wait for a connection without spinning. IOS may not report a
		// pending connection as readable, so try accept after each wait.
		{
			struct pollsd sd = { ls, 0x0003, 0 };  // POLLIN

			net_poll(&sd, 1, AGENT_ACCEPT_POLL_MS);
		}
		if (udp >= 0 && discover_poll(udp, mask, record_name(), true) < 0) {
			net_close(udp);
			udp = discover_sock = -1;
		}
		if (!may_listen(my))
			continue;

		u64 woke = gettime();
		memset(&sa, 0, sizeof(sa));
		sa.sin_family = AF_INET;
		sa.sin_len = sizeof(sa);
		len_sa = sizeof(sa);
		s = net_accept(ls, (struct sockaddr *) &sa, &len_sa);
		if (s == -EAGAIN && netjoin_lost()) {
			printf("agent: the Wii lost its network address: starting the network again\n");
			s = -ENETRESET;
		}
		if (s == -EAGAIN) {
			idle_wakes++;
			idle_ticks += diff_ticks(woke, gettime());
			continue;
		}
		if (s < 0) {
			net_close(ls);
			ls = listen_sock = -1;
			if (s == -ENETRESET && may_run(my))
				netjoin_stop();
			if (udp >= 0) {
				// netjoin_stop has already dropped it.
				if (s != -ENETRESET)
					net_close(udp);
				udp = discover_sock = -1;
			}
			nap(my, AGENT_RESTART_MS);
			continue;
		}

		// Like HBC, answer only the Wii's own /16.
		in_request = true;
		if ((sa.sin_addr.s_addr & 0xffff0000) != mask ||
				!tcp_read_timeout(s, hdr, sizeof(hdr), NULL, NULL, LD_HEADER_TIMEOUT))
			net_close(s);
		else
			handle(s, hdr, sa.sin_addr.s_addr);
		in_request = false;
		request_ticks += diff_ticks(woke, gettime());
	}
	// Stopped. The sockets are ours to close unless stop gave up on us, or the
	// app is leaving: IOS may be reloading, which drops them (a stop closes them).
	if (ls >= 0 && my != abandoned && !agent_exiting) {
		net_close(ls);
		listen_sock = -1;
	}
	if (udp >= 0 && my != abandoned && !agent_exiting) {
		net_close(udp);
		discover_sock = -1;
	}
	agent_ended = my;
	return NULL;
}

// Runs inside the exception, with floating point off: integer code only.
static void agent_record_kind(u32 kind, u32 code, const char *reason, u32 exid, u32 pc, u32 msr,
							  u32 lr, u32 cr, u32 ctr, u32 sp, u32 dar, u32 dsisr) {
	hbc_crash_block *b = (hbc_crash_block *) HBC_CRASH_ADDR;
	u32 i;

	memset(b, 0, sizeof(*b));
	b->magic = HBC_CRASH_MAGIC;
	b->version = HBC_CRASH_VERSION;
	b->exception = exid;
	b->pc = pc;
	b->msr = msr;
	b->lr = lr;
	b->cr = cr;
	b->ctr = ctr;
	b->dar = dar;
	b->dsisr = dsisr;
	b->sp = sp;
	b->uptime_ms = start_ticks ? agent_uptime_ms() : 0;
	b->kind = kind;
	b->code = code;
	if (reason)
		strncpy(b->reason, reason, sizeof(b->reason) - 1);
	// Return addresses up the stack chain: each frame's back chain at 0(sp),
	// and the saved LR of the frame it called at 4(back chain).
	for (i = 0; i < HBC_CRASH_FRAMES && agent_ram_word(sp); ++i) {
		u32 next = *(u32 *) sp;

		if ((next & 3) || !agent_ram(next, 8) || next <= sp)
			break;
		b->frames[i] = *(u32 *) (next + 4);
		sp = next;
	}
	strncpy(b->app, record_name(), sizeof(b->app) - 1);
	b->check = hbc_crash_check(b);
	DCFlushRange(b, sizeof(*b));
}

// The crash hook, for both libogc designs. A fault inside it (in the record,
// safety_on_death() or the crash screen after them) is taken with MSR[RI]
// clear. libogc 3 then runs its handler on the stack it faulted on and calls
// the hook again, below itself: a hook that faults every time recurses down
// through MEM1 into the vectors with no crash screen at all (USB Loader GX
// froze so). libogc2 and 1.x send that fault to their own crash screen
// instead. So the app's crash is recorded once; a fault inside the hook is
// noted beside it, and the caller shows the app's crash again (hook_enter()
// puts its DAR and DSISR back first); a fault in that too leaves only HBC.
// hook_depth and the caller's copy of the first frame are written before
// anything can fault. What the hook reads, it checks with agent_ram().
static volatile u32 hook_depth;
static u32 hook_dar, hook_dsisr, hook_why;

static void put_hex8(char *p, u32 v) {
	int i;

	for (i = 0; i < 8; ++i)
		p[i] = "0123456789abcdef"[(v >> (28 - 4 * i)) & 15];
}

// The fault inside the hook: into the crash block's reason, after whatever
// it said, and into the log; the kept log goes out too, if the hook faulted
// before it.
static void hook_fault(u32 pc, u32 dar) {
	hbc_crash_block *b = (hbc_crash_block *) HBC_CRASH_ADDR;
	char note[] = "agent crash hook faulted: pc 00000000 dar 00000000\n";
	u32 len = strnlen(b->reason, sizeof(b->reason) - 1), n;

	put_hex8(note + 29, pc);
	put_hex8(note + 42, dar);
	agent_log_raw(note, sizeof(note) - 1);
	if (len) {
		b->reason[len++] = ';';
		if (len < sizeof(b->reason) - 1)
			b->reason[len++] = ' ';
	}
	n = sizeof(b->reason) - 1 - len;
	if (n > sizeof(note) - 2)   // not the newline
		n = sizeof(note) - 2;
	memcpy(b->reason + len, note, n);
	b->reason[len + n] = 0;
	b->check = hbc_crash_check(b);
	DCFlushRange(b, sizeof(*b));
	lastlog_write(hook_why);
}

static void hook_enter(u32 exid, u32 pc, u32 msr, u32 lr, u32 cr, u32 ctr, u32 sp) {
	u32 depth = hook_depth;
	bool overflow;

	hook_depth = depth + 1;
	if (depth == 1) {
		hook_fault(pc, mfspr(19));
		mtspr(19, hook_dar);
		mtspr(18, hook_dsisr);
		return;
	}
	if (depth > 1)
		__reload();

	hook_dar = mfspr(19);
	hook_dsisr = mfspr(18);
	overflow = safety_stack_hit(exid, hook_dsisr, hook_dar);
	hook_why = overflow ? HBC_LASTLOG_STACK : HBC_LASTLOG_EXCEPTION;
	agent_record_kind(overflow ? HBC_CRASH_STACK : HBC_CRASH_EXCEPTION, 0,
					  overflow ? "main thread stack overflow" : NULL, exid, pc, msr, lr, cr, ctr,
					  sp, hook_dar, hook_dsisr);
	safety_on_death();
	lastlog_write(hook_why);
}

void agent_stop_record(u32 kind, u32 code, const char *reason, u32 pc, u32 lr, u32 sp) {
	agent_record_kind(kind, code, reason, 0, pc, mfmsr(), lr, 0, 0, sp, 0, 0);
}

// ---- hbc_agent_fatal() ----------------------------------------------------

static void __attribute__((noinline)) fatal_record(u32 code, const char *fmt, va_list ap, u32 pc) {
	char reason[HBC_CRASH_REASON];
	u32 sp;

	vsnprintf(reason, sizeof(reason), fmt, ap);
	printf("%s: fatal (%u): %s\n", record_name(), (unsigned) code, reason);
#ifdef AGENT_HOST
	sp = 0;   // tests/host/hbc_agent_host: a PC has no r1, and no back chain to walk
#else
	__asm__ volatile ("mr %0,1" : "=r" (sp));
#endif
	agent_record_kind(HBC_CRASH_FATAL, code, reason, 0, pc, mfmsr(), pc, 0, 0, sp, 0, 0);
	safety_on_death();
	lastlog_write(HBC_LASTLOG_FATAL);
}

void hbc_agent_fatal(u32 code, const char *fmt, ...) {
	va_list ap;

	va_start(ap, fmt);
	fatal_record(code, fmt, ap, (u32) __builtin_return_address(0));
	va_end(ap);
	// exit() flushes SD and USB and shuts libogc down, all through IOS. If
	// a device has wedged it, it never returns: the monitor then leaves the
	// way out (watchdog(), exit_by). No monitor (before hbc_agent_init()):
	// exit() alone, as before.
	if (agent_monitor_start() || agent_monitor_running())
		exit_by = gettime() + secs_to_ticks(EXIT_S);
	exit(0);
}

void hbc_agent_fatal_now(u32 code, const char *fmt, ...) {
	va_list ap;

	va_start(ap, fmt);
	fatal_record(code, fmt, ap, (u32) __builtin_return_address(0));
	va_end(ap);
	agent_leave();
}

// ---- Lasting memory, from the top of MEM2 -----------------------------------
//
// What the agent keeps for the app's whole run (its two threads' stacks, and
// safety.c's copy of the reload stub) comes from the top of the MEM2 arena,
// taken once, the way libogc takes its WPAD and network buffers: an app that
// builds its heap from the arena keeps it in one piece, and leaves room at
// the top for these as it does for libogc's. When the arena has no room (the
// app took it all), the heap gives it instead. Never given back: a stop and
// a new hbc_agent_init() reuse it.

#define WATCHDOG_STACK (4 * 1024)   // the monitor's, below

static const u32 lasting_size[AGENT_MEM_SLOTS] = { AGENT_STACK, WATCHDOG_STACK,
												   AGENT_STUB_COPY };
static u8 *lasting;
static bool lasting_arena, lasting_lost[AGENT_MEM_SLOTS];

static u32 lasting_total(void) {
	u32 i, total = 0;

	for (i = 0; i < AGENT_MEM_SLOTS; ++i)
		total += lasting_size[i];
	return total;
}

void *agent_lasting(int slot) {
	u32 level, total = lasting_total(), off = 0;
	int i;

	if (slot < 0 || slot >= AGENT_MEM_SLOTS)
		return NULL;
	// ponytail: a slice whose thread a stop abandoned (blocked in IOS) may
	// still be in use: that slot comes from the heap from then on.
	if (lasting_lost[slot])
		return memalign(32, lasting_size[slot]);
	if (!lasting) {
		_CPU_ISR_Disable(level);
		u32 hi = (u32) SYS_GetArena2Hi(), lo = (u32) SYS_GetArena2Lo();

		if (hi >= lo + total + 32) {
			lasting = (u8 *) ((hi - total) & ~31u);
			SYS_SetArena2Hi(lasting);
			lasting_arena = true;
		}
		_CPU_ISR_Restore(level);
		if (!lasting && !(lasting = memalign(32, total)))
			return NULL;
	}
	for (i = 0; i < slot; ++i)
		off += lasting_size[i];
	return lasting + off;
}

static void lasting_lose(int slot) {
	lasting_lost[slot] = true;
}

// HBCS: ,"agent_mem":{...}, where the lasting block is.
static int lasting_json(char *buf, int size) {
	return agent_jcat(buf, &(int) { 0 }, size,
					  ",\"agent_mem\":{\"addr\":\"%08x\",\"bytes\":%u,\"from\":\"%s\"}",
					  (unsigned) (u32) lasting, (unsigned) lasting_total(),
					  !lasting ? "none" : lasting_arena ? "arena2_top" : "heap");
}

// ---- The monitor: the hang watchdog and the safety tools' checks ----------

volatile bool agent_overlay_open;
static volatile u64 alive_at;
static volatile s32 hold_count;
static lwp_t wd_thread = LWP_THREAD_NULL;
static u8 *wd_stack;
static void *alive_thread; // the thread that armed it: KThread* or lwp_cntrl*

#if !AGENT_TUXEDO
#include <ogc/lwp_threads.h>
#endif

bool agent_paused(void) {
	return agent_overlay_open || hold_count > 0;
}

static void *watchdog(void *arg) {
	u64 limit = secs_to_ticks(cfg.hang_s ? cfg.hang_s : 60);
	u32 my = (u32) arg, i;

	while (my == gen) {
		// A second, in quarters, so a stop does not wait long for it.
		for (i = 0; i < 4 && my == gen; ++i)
			usleep(250 * 1000);
		if (my != gen)
			break;
		safety_poll(true);
		if (exit_by && gettime() > exit_by) {
			// hbc_agent_fatal()'s exit() is stuck (a device unmount waiting
			// on a wedged IOS). The crash block and kept log are written.
			static const char text[] = "agent: exit() did not finish in 15 s: the way out\n";
			u32 level;

			_CPU_ISR_Disable(level);
			(void) level;
			agent_log_raw(text, sizeof(text) - 1);
			agent_leave();
		}
		if (!alive_thread)
			continue;   // not armed: the safety checks alone
		if (hold_count > 0 || agent_overlay_open) {
			alive_at = gettime();
			continue;
		}
		if (diff_ticks(alive_at, gettime()) <= limit)
			continue;

		// Above every app thread, so the one that hung was switched out
		// and its saved registers say where it is. No exit(): it may hold
		// a lock exit() needs (the SD card's, for one).
		{
			char reason[HBC_CRASH_REASON];
			u32 level, pc, lr, sp;
#if AGENT_TUXEDO
			KThread *t = alive_thread;
			pc = t->ctx.pc;
			lr = t->ctx.lr;
			sp = t->ctx.gpr[1];
#else
			lwp_cntrl *t = alive_thread;
			pc = t->context.FC_LR;
			lr = t->context.FC_LR;
			sp = t->context.FC_GPR[1];
#endif
			snprintf(reason, sizeof(reason), "no hbc_agent_alive() for %u s",
					 (unsigned) (cfg.hang_s ? cfg.hang_s : 60));
			_CPU_ISR_Disable(level);
			if (my != gen) {   // stopped meanwhile: nothing to report
				_CPU_ISR_Restore(level);
				break;
			}
			printf("%s: hang: %s\n", record_name(), reason);
			agent_record_kind(HBC_CRASH_HANG, 0, reason, 0, pc, 0, lr, 0, 0, sp, 0, 0);
			safety_on_death();
			lastlog_write(HBC_LASTLOG_HANG);
			(void) level;
			agent_leave();
		}
	}
	monitor_ended = my;
	return NULL;
}

// Only while the agent runs: it reads cfg (hang_s) as it starts, which
// hbc_agent_init() sets.
u32 agent_monitor_start(void) {
	if (state != AGENT_RUNNING || wd_thread != LWP_THREAD_NULL || wd_stack)
		return 0;
	wd_stack = agent_lasting(AGENT_MEM_WATCHDOG);
	if (!wd_stack || LWP_CreateThread(&wd_thread, watchdog, (void *) gen, wd_stack,
									  WATCHDOG_STACK, LWP_PRIO_HIGHEST) < 0) {
		wd_thread = LWP_THREAD_NULL;  // no monitor; wd_stack stops a retry
		return 0;
	}
	return WATCHDOG_STACK;
}

bool agent_monitor_running(void) {
	return wd_thread != LWP_THREAD_NULL;
}

void hbc_agent_alive(void) {
	if (state != AGENT_RUNNING)
		return;
	alive_at = gettime();
	if (alive_thread)
		return;
#if AGENT_TUXEDO
	alive_thread = KThreadGetSelf();
#else
	alive_thread = _thr_executing;
#endif
	agent_monitor_start();
}

void agent_alive_reset(void) {
	alive_at = gettime();
}

void hbc_agent_hold(bool hold) {
	u32 level;

	if (state == AGENT_STOPPED)
		return;
	_CPU_ISR_Disable(level);
	hold_count += hold ? 1 : -1;
	if (hold_count < 0)
		hold_count = 0;
	if (!hold_count)
		alive_at = gettime();
	_CPU_ISR_Restore(level);
}

#if AGENT_TUXEDO
static void agent_panic(unsigned exid, PPCContext *ctx) {
	static unsigned first_exid;
	static PPCContext *first;

	if (!hook_depth) {
		first_exid = exid;
		first = ctx;
	}
	hook_enter(exid, ctx->pc, ctx->msr, ctx->lr, ctx->cr, ctx->ctr, ctx->gpr[1]);
	// The app's crash, also after a fault inside the hook: its frame is
	// still there, above the nested one.
	if (prev_panic)
		prev_panic(first_exid, first);
}

static void install_crash_hook(void) {
	prev_panic = PPCExcptCurPanicFn;
	PPCExcptCurPanicFn = agent_panic;
}

static void remove_crash_hook(void) {
	if (PPCExcptCurPanicFn == agent_panic)
		PPCExcptCurPanicFn = prev_panic;
}
#else
// libogc2 and libogc 1.x: _exceptionhandlertable[] holds assembly entry
// points, not C functions (ogc_exc.S says what they receive). The agent's
// entry, agent_exc_entry, builds libogc's frame and calls agent_exc(), which
// records the crash and then shows libogc's own crash screen.
_Static_assert(offsetof(frame_context, FC_SRR0) == AGENT_EXC_SRR0 - AGENT_EXC_NUMBER &&
			   offsetof(frame_context, FC_SRR1) == AGENT_EXC_SRR1 - AGENT_EXC_NUMBER &&
			   offsetof(frame_context, FC_GPR[1]) == AGENT_EXC_GPR(1) - AGENT_EXC_NUMBER &&
			   offsetof(frame_context, FC_GQR[0]) == AGENT_EXC_GQR(0) - AGENT_EXC_NUMBER &&
			   offsetof(frame_context, FC_CR) == AGENT_EXC_CR - AGENT_EXC_NUMBER &&
			   offsetof(frame_context, FC_LR) == AGENT_EXC_LR - AGENT_EXC_NUMBER &&
			   offsetof(frame_context, FC_CTR) == AGENT_EXC_CTR - AGENT_EXC_NUMBER &&
			   offsetof(frame_context, FC_XER) == AGENT_EXC_XER - AGENT_EXC_NUMBER,
			   "ogc_exc.S's frame offsets must match this libogc's frame_context");
// And libogc's own assembly view of the frame (ogc_flavor.h keeps a copy:
// asm.h's register names break ogc_exc.S's %r1).
_Static_assert(AGENT_EXC_FRAME == EXCEPTION_FRAME_END && AGENT_EXC_NUMBER == EXCEPTION_NUMBER &&
			   AGENT_EXC_SRR0 == SRR0_OFFSET && AGENT_EXC_SRR1 == SRR1_OFFSET &&
			   AGENT_EXC_GPR(1) == GPR1_OFFSET && AGENT_EXC_GQR(0) == GQR0_OFFSET &&
			   AGENT_EXC_CR == CR_OFFSET && AGENT_EXC_LR == LR_OFFSET &&
			   AGENT_EXC_CTR == CTR_OFFSET && AGENT_EXC_XER == XER_OFFSET,
			   "ogc_flavor.h's frame must match this libogc's ogc/machine/asm.h");

typedef void (*agent_exc_fn)(frame_context *);
extern agent_exc_fn _exceptionhandlertable[NUM_EXCEPTIONS];
extern void default_exceptionhandler(frame_context *);
extern void c_default_exceptionhandler(frame_context *);
extern void agent_exc_entry(frame_context *);
void agent_exc(frame_context *ctx);

// libogc's exception index to the vector number tuxedo's PPC_EXCPT_* use
// (vector / 0x100), which is what the crash block and hbc.py report.
static const u8 exc_vector[NUM_EXCEPTIONS] = {
	1, 2, 3, 4, 5, 6, 7, 8, 9, 0x0c, 0x0d, 0x0f, 0x13, 0x14, 0x17
};

void agent_exc(frame_context *ctx) {
	static frame_context *first;
	u32 n = ctx->FC_NUMBER;

	if (!hook_depth)
		first = ctx;
	hook_enter(n < NUM_EXCEPTIONS ? exc_vector[n] : n, ctx->FC_SRR0, ctx->FC_SRR1, ctx->FC_LR,
			   ctx->FC_CR, ctx->FC_CTR, ctx->FC_GPR[1]);
	c_default_exceptionhandler(first);
}

// Take over only the exceptions that would reach libogc's crash screen; the
// FPU, interrupt and decrementer handlers, and any a debugger (libdb) or the
// app put in, stay.
static void install_crash_hook(void) {
	u32 level, i;

	_CPU_ISR_Disable(level);
	for (i = 0; i < NUM_EXCEPTIONS; ++i)
		if (_exceptionhandlertable[i] == default_exceptionhandler)
			_exceptionhandlertable[i] = agent_exc_entry;
	_CPU_ISR_Restore(level);
}

static void remove_crash_hook(void) {
	u32 level, i;

	_CPU_ISR_Disable(level);
	for (i = 0; i < NUM_EXCEPTIONS; ++i)
		if (_exceptionhandlertable[i] == agent_exc_entry)
			_exceptionhandlertable[i] = default_exceptionhandler;
	_CPU_ISR_Restore(level);
}
#endif

s32 hbc_agent_init(const hbc_agent_config *config) {
	static bool at_exit_set;
	s32 res;

	if (state == AGENT_RUNNING)
		return -EALREADY;

	memset(&cfg, 0, sizeof(cfg));
	if (config)
		cfg = *config;
	if (!cfg.name)
		cfg.name = "app";
	if (!cfg.version)
		cfg.version = "";
	if (cfg.priority <= 0 || cfg.priority > LWP_PRIO_HIGHEST - AGENT_TRANSFER_BOOST)
		cfg.priority = AGENT_DEFAULT_PRIO;
	if (!cfg.crash_reload_s)
		cfg.crash_reload_s = 3;
	if (!cfg.exit_grace_ms)
		cfg.exit_grace_ms = 5000;
	start_ticks = gettime();
	clock_base = (u32) time(NULL) - (u32) ticks_to_secs(start_ticks);
	note_last_reset();
	devfile_keep_free_count();
	exit_requested = agent_exiting = false;
	agent_listen_enabled = true;
	state = AGENT_RUNNING;
	if (!at_exit_set)   // once: atexit() has no undo, and a stop makes it a no-op
		atexit(lastlog_at_exit);
	at_exit_set = true;

	if (!cfg.no_crash_handler) {
		if (cfg.crash_reload_s > 0)
			__exception_setreload(cfg.crash_reload_s);
		install_crash_hook();
	}
	safety_init(&cfg);

	// Keep the app's output for the Log page, still passing it on.
	log_prev_out = devoptab_list[STD_OUT];
	log_prev_err = devoptab_list[STD_ERR];
	devoptab_list[STD_OUT] = &log_dotab_out;
	devoptab_list[STD_ERR] = &log_dotab_err;

	// A host with its own server wants only the overlay.
	if (cfg.no_network)
		return 0;

	// Start the network now, so hbc_agent_net_wait() and hbc_netlog_init()
	// see a start-up in progress rather than none. Each of them, and the
	// agent's thread, moves it on.
	netjoin_start();

	stack = agent_lasting(AGENT_MEM_STACK);
	if (stack)
		memset(stack, 0, AGENT_STACK);   // stack_used() finds the lowest non-zero byte
	res = stack ? LWP_CreateThread(&thread, agent_thread, (void *) gen, stack, AGENT_STACK,
								   cfg.priority) : -ENOMEM;
	if (res) {
		thread = LWP_THREAD_NULL;
		hbc_agent_stop();   // undo the rest; the stack's slice is kept for a new init
		return res < 0 ? res : -EAGAIN;
	}
	return 0;
}

// Waits up to a second from start for a thread of generation `old` to end,
// then joins it and lets go of its stack (a lasting slice, kept for a new
// hbc_agent_init()). False if it did not end (blocked in IOS): it is left to
// end by itself, and that slice comes from the heap from then on.
static bool end_thread(lwp_t *t, u8 **stk, int slot, volatile u32 *ended, u32 old, u64 start) {
	bool done;

	if (*t == LWP_THREAD_NULL)
		done = true;
	else {
		while (*ended != old && ticks_to_millisecs(diff_ticks(start, gettime())) < 1000)
			usleep(10 * 1000);
		done = *ended == old;
		if (done)
			LWP_JoinThread(*t, NULL);
		*t = LWP_THREAD_NULL;
	}
	if (!done)
		lasting_lose(slot);   // its stack may still be in use
	*stk = NULL;
	return done;
}

s32 hbc_agent_stop(void) {
	lwp_t self = LWP_GetSelf();
	u32 old = gen;
	u64 start = gettime();
	netjoin_report net;
	s32 res = 0;

	if (state != AGENT_RUNNING)
		return 0;
	if ((thread != LWP_THREAD_NULL && self == thread) ||
			(wd_thread != LWP_THREAD_NULL && self == wd_thread))
		return -EDEADLK;
	state = AGENT_STOPPED;
	gen = old + 1;
	agent_listen_enabled = false;
	devfile_abort();   // a transfer in progress ends; its client sees an error

	if (!end_thread(&thread, &stack, AGENT_MEM_STACK, &agent_ended, old, start)) {
		abandoned = old;
		res = -ETIMEDOUT;
	}
	// Left by a thread we gave up on, or one that saw the app leaving: closed
	// here, so the app can bind the port.
	if (listen_sock >= 0)
		net_close(listen_sock);
	listen_sock = -1;
	if (discover_sock >= 0)
		net_close(discover_sock);
	discover_sock = -1;
	if (!end_thread(&wd_thread, &wd_stack, AGENT_MEM_WATCHDOG, &monitor_ended, old, start))
		res = -ETIMEDOUT;
	alive_thread = NULL;
	hold_count = 0;
	// Nothing moves an unfinished start on any more, and an IOS reload would
	// leave it with handles of the old IOS.
	netjoin_info(&net);
	if (net.step > NETJOIN_OTHER && net.step < NETJOIN_LIBOGC)
		netjoin_stop();

	safety_stop();
	if (agent_overlay_stop)
		agent_overlay_stop();
	remove_crash_hook();
	// The app's own stdout and stderr stay if it replaced ours since.
	if (devoptab_list[STD_OUT] == &log_dotab_out)
		devoptab_list[STD_OUT] = log_prev_out;
	if (devoptab_list[STD_ERR] == &log_dotab_err)
		devoptab_list[STD_ERR] = log_prev_err;
	exit_requested = false;
	key_count = 0;
	return res;
}

s32 hbc_agent_listen(bool on) {
	u64 start = gettime();

	if (state != AGENT_RUNNING || cfg.no_network)
		return 0;
	agent_listen_enabled = on;
	if (on)
		return 0;
	devfile_abort();   // a transfer in progress ends; its client sees an error
	// The agent thread closes the socket within one accept poll.
	while ((listen_sock >= 0 || in_request) &&
		   ticks_to_millisecs(diff_ticks(start, gettime())) < 1000)
		usleep(10 * 1000);
	return listen_sock >= 0 || in_request ? -ETIMEDOUT : 0;
}

bool agent_stopped(void) {
	return state == AGENT_STOPPED;
}

bool hbc_agent_exit_requested(void) {
	return state == AGENT_RUNNING && exit_requested;
}

s32 hbc_agent_net_wait(u32 ms) {
	u64 t = gettime();
	s32 res;

	while ((res = netjoin_status()) == -EBUSY) {
		if (ticks_to_millisecs(diff_ticks(t, gettime())) >= ms)
			return -ETIMEDOUT;
		usleep(20 * 1000);
	}
	return res < 0 ? res : 0;
}
