/* Shared between agent.c and overlay.c. */

#ifndef AGENT_INT_H
#define AGENT_INT_H

#include <stddef.h>
#include <gctypes.h>

#include "hbc_agent.h"
#include "ogc_flavor.h"
#include "portable.h"

const hbc_agent_config *agent_cfg(void);
u32 agent_uptime_ms(void);
// Set while the HOME overlay runs: the hang watchdog pauses.
extern volatile bool agent_overlay_open;
// Restarts the watchdog's count, if it is armed (after the overlay).
void agent_alive_reset(void);

/* The DEV menu's switches. */
extern volatile int hbc_agent_log_muted;
#define agent_log_to_pc (!hbc_agent_log_muted)
extern volatile bool agent_crash_stay;
extern volatile bool agent_listen_enabled;

/* The app's recent stdout and stderr, oldest first, copied into dst (size
 * bytes, NUL-terminated; the newest text if it does not fit). Returns the
 * length. The overlay's buffer is taken while it is open, not kept. */
#define AGENT_LOG_SIZE 8192
u32 agent_log_text(char *dst, u32 size);
/* How many writes the log has taken: a new count means new text. */
u32 agent_log_writes(void);

/* App slots beside Exit: 0 left, 1 right ("Shot" unless the app set it). */
const char *agent_slot_label(int slot);
void agent_slot_press(int slot);
/* The slot's menu, if it has one (count 0 otherwise). */
const hbc_agent_item *agent_slot_menu(int slot, const char **title, int *count);
/* Presses item arg % 16 of slot arg / 16's menu (OVA_SLOT_ITEM's arg), if
 * it has that item. */
void agent_slot_item_press(int arg);

/* Keys the PC sent (HBCK): one of "udlrabh12w", or 0. */
int agent_key_pop(void);
void agent_key_clear(void);
/* The framebuffer size HBCP reports; the overlay sets it from its mode. */
void agent_set_screen_size(u16 w, u16 h);

/* For safety.c: the log ring (no stdout; safe in an exception), a stop
 * recorded like a fatal, the kept log, and the ways out. */
void agent_log_raw(const char *s, u32 len);
void agent_stop_record(u32 kind, u32 code, const char *reason, u32 pc, u32 lr, u32 sp);
void agent_lastlog(u32 why);
/* Set as the app leaves (agent_exit(), the Power button, exit(), a system
 * reset): the agent's thread ends and starts no network from then on. */
extern volatile bool agent_exiting;
void agent_exit(void) __attribute__((noreturn));
void agent_power_off(void) __attribute__((noreturn));
extern void __reload(void) __attribute__((noreturn));
/* way_out.c: leaves for HBC once the crash block and kept log are written,
 * checking IOS answers first (hbc_agent.h, "The way out"). */
void agent_leave(void) __attribute__((noreturn));
/* way_out.c: when a reset libogc tried returned (hbc_leave()), STM's hot
 * reset, then HW_RESETS with AHBPROT open; no closes, no launch. Returns
 * only when neither reset the Wii. */
void agent_reset_only(void);
/* way_out.c: AHBPROT is open (HW_AHBPROT reads ffffffff); a Wii U in Wii
 * mode (false without AHBPROT); and the way out may reset through
 * HW_RESETS (AHBPROT open, not a vWii). No other file reads 0x0d8xxxxx. */
bool agent_ahbprot_open(void);
bool agent_vwii(void);
bool agent_hw_reset_open(void);
/* agent.c: a way out into the log, the crash block and the kept log; and
 * whether the last agent chose a reset under 10 minutes ago. */
void agent_way_out_note(u32 way, const char *text);
bool agent_reset_recently(void);
/* The overlay is open, or the app holds the hang watchdog (a load). */
bool agent_paused(void);
/* The 1 s monitor thread (the hang watchdog's): starts it if it is not
 * running and returns the bytes that took (its stack), else 0. */
u32 agent_monitor_start(void);
bool agent_monitor_running(void);
/* The agent's lasting memory, from the top of the MEM2 arena (agent.c):
 * one slice per user, kept for the app's whole run. */
enum { AGENT_MEM_STACK, AGENT_MEM_WATCHDOG, AGENT_MEM_STUB, AGENT_MEM_SLOTS };
#define AGENT_STUB_COPY 0x1800   /* safety.c's copy of the reload stub */
void *agent_lasting(int slot);
/* hbc_agent_stop() ran (and no hbc_agent_init() since). */
bool agent_stopped(void);
/* overlay.c, linked only by an app that calls hbc_agent_home() (agent.c
 * declares these weak and checks each for NULL): its speaker, threads and
 * sounds, for the stop; whether it found libogc's remote handles; and its
 * HBCS members (the remotes, the overlay's state, what it cost when last
 * open), each at most size - 1 bytes (agent_jcat). */
void agent_overlay_stop(void);
int agent_wpad_handles(void);
int agent_remote_diag(char *buf, int size);
int agent_overlay_state(char *buf, int size);
int agent_overlay_cost_json(char *buf, int size);

/* safety.c */
void safety_init(const hbc_agent_config *cfg);
/* Undoes safety_init (hbc_agent_stop). */
void safety_stop(void);
/* From the agent thread as it wakes, and from the monitor each second. */
void safety_poll(bool from_monitor);
/* The app is stopping (exception, fatal, hang, abort): guards down, and the
 * stack, memory and thread notes into the log. Integer code only. */
void safety_on_death(void);
/* A DSI from the stack guard's breakpoint. */
bool safety_stack_hit(u32 exid, u32 dsisr, u32 dar);
/* HBCS: ,"safety":{...}, at most size - 1 bytes (agent_jcat) */
int safety_json(char *buf, int size);

/* info.c: DEV > Info's pages (rmode NULL for the preferred mode), and the
 * same as JSON for HBCH. One caller at a time: busy returns false / -EBUSY. */
struct _gx_rmodeobj;
bool agent_info_gather(void *pages, const struct _gx_rmodeobj *rmode, u32 mask);
s32 agent_info_json(char *buf, int size, u32 mask);
// "125.1 GB" or "58.7 MB" (info.c).
void agent_size_text(char *buf, size_t size, u64 bytes);
// The Wii's address, 0 while it has none. For code that runs every frame:
// libogc's net_gethostip() sleeps 5 x 100 ms when there is no address, so the
// overlay drew under 2 frames a second while the Wii was joining the network.
u32 agent_ip(void);

/* alloc_wrap.c, linked only with -Wl,--wrap=malloc,... */
typedef struct {
	u32 count, last_size, last_from;
} agent_alloc_stats;

/* len bytes at a lie in MEM1 or MEM2, where the app's mapping can read them
 * without a fault. What runs as an app stops checks every address it did not
 * just make itself: the app may have written over the pointers it follows. */
static inline bool agent_ram(u32 a, u32 len) {
	return (a >= 0x80000000 && a < 0x81800000 && len <= 0x81800000 - a) ||
		   (a >= 0x90000000 && a < 0x94000000 && len <= 0x94000000 - a);
}

static inline bool agent_ram_word(u32 a) {
	return !(a & 3) && agent_ram(a, 4);
}

/* VIDEO_GetCurrentFramebuffer() gives the VI's physical address; this is the
 * same memory, uncached, whatever form the address took. */
static inline void *agent_uncached(void *p) {
	return (void *) (((u32) p & 0x1fffffff) | 0xc0000000);
}

/* The same memory through the data cache (0x8.../0x9...). Reading memory a
 * DMA wrote (the GPU's frame copies) this way needs DCFlushRange first, so
 * no stale line is read; writing it for a DMA needs DCFlushRange after. */
static inline void *agent_cached(void *p) {
	return (void *) (((u32) p & 0x1fffffff) | 0x80000000);
}

#endif
