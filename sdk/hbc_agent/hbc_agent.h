/*
 * hbc_agent.h - keep the Homebrew Channel's developer tools working inside
 * a running app.
 *
 * Link libhbcagent.a (build it with `make -C sdk/hbc_agent`) and call
 * hbc_agent_init() once at startup. A low-priority thread then answers
 * `tools/hbc.py` on TCP port 4299 while the app runs:
 *
 *   hbc.py status              the app's name, uptime and memory
 *   hbc.py ls/get/put/rm/sync  files on any device the app has mounted
 *   hbc.py run new.dol         asks the app to exit to HBC, then sends new.dol
 *   hbc.py exit                asks the app to exit to HBC
 *   hbc.py crash               after a crash: exception, registers, backtrace
 *   hbc.py key / screen        drive the HOME overlay, grab the TV picture
 *
 * hbc_agent_home() (below) adds a HOME overlay in HBC's style: a status
 * strip with DEV, Exit, Shot and WiiMote menus over the game's last frame.
 * HBC's own HOME menu is built on it: channel/channelapp/source/home.c is a
 * commented example of every step.
 *
 * In the app (README.md's quick start, examples/minimal):
 *
 *     hbc_agent_config cfg = { .name = "myapp", .app_polls_exit = true };
 *
 *     // ... video setup, WPAD_Init() ...
 *     fatInitDefault();           // before the agent, for file access
 *     hbc_netlog_init();          // optional: stdout to the PC (hbc_netlog.h)
 *     hbc_agent_init(&cfg);
 *     while (!hbc_agent_exit_requested()) {
 *         WPAD_ScanPads();
 *         if ((WPAD_ButtonsDown(0) & WPAD_BUTTON_HOME) || hbc_agent_home_pending())
 *             hbc_agent_home(rmode);
 *         // ... one frame ...
 *         VIDEO_WaitVSync();      // block each frame, or the agent never runs
 *     }
 *     // ... save and clean up ...
 *     return 0;                   // back to HBC
 *
 * The agent costs one thread, 22 KiB of lasting memory and about 1 KiB of
 * heap. The lasting memory (two thread stacks, 12 and 4 KiB, and 6 KiB for
 * guard_reload_stub's copy of the reload stub, kept whether or not that is
 * on) comes from the top of the MEM2 arena at hbc_agent_init(), the way
 * libogc takes WPAD's and the network's buffers, so an app that builds its
 * heap from the arena keeps it in one piece; leave room for it at the top as
 * for libogc's (HBCS agent_mem says where it went). It is never given back.
 * A file transfer borrows up to about 560 KiB (less without zlib) through
 * malloc() and frees it at the end; so does the HOME overlay while open.
 *
 * MEM2 is the app's: while it runs the agent writes nothing into it. HBC's
 * records at 0x91800000-0x91801140 (the log target's copy, the crash block,
 * the kept log) are written only as the app stops, so an app's heap may
 * cover them.
 *
 * AHBPROT (meta.xml <ahb_access/>) is needed only for the way out's last
 * reset (HW_RESETS, step 4 of "The way out" below). Without it everything
 * else works; the way out stops at STM's reset or the stub, and DEV > Info
 * tells a Wii U by its Wii Menu version instead. README.md, "What needs
 * AHBPROT".
 *
 * The thread runs below the app's main thread, so it never takes frame time
 * from a thread that waits for the next frame; an app that never blocks
 * starves it, and the tools time out.
 *
 * Networking: the agent starts the network in its thread if the app has not.
 * libogc's net_init() hangs if it runs while another thread's start-up is in
 * progress, so an app that calls net_init() itself must call it before
 * hbc_agent_init(), or first call hbc_agent_net_wait(). hbc_netlog.h already
 * waits for a start-up in progress.
 *
 * Crashes: the agent records the exception, registers and a backtrace in a
 * small low-memory block, shows libogc's crash screen for a few seconds, and
 * returns to HBC, which reports it (`hbc.py crash`). hbc_agent_fatal() and
 * the hang watchdog (hbc_agent_alive()) report the other ways an app stops
 * the same way, and the app's last output is kept for `hbc.py lastlog`.
 *
 * Safety tools, on unless the app turns them off (no_safety below), each
 * costing nothing until it fires: a guard on the main thread's stack (the
 * CPU's data breakpoint stops the first write past it, and a marker below it
 * is checked as the agent wakes), reports for assert() and abort(), the
 * Reset button returning to HBC and Power switching off when the app does
 * not handle them, the SD and USB caches written back at exit, frame pacing
 * in `hbc.py status`, and every thread's state in the kept log after a
 * crash or hang. Opt-in, as they cost a little time every second: a guard
 * on the reload stub, and the lowest free memory seen. Linking with
 * -Wl,--wrap=malloc,--wrap=calloc,--wrap=realloc,--wrap=memalign also
 * reports failed allocations. HBCS "safety" says what each costs.
 *
 * Leaving another way: an app that leaves other than through exit() (a
 * loader that reloads IOS and jumps to a game, a channel or another .dol)
 * calls hbc_agent_stop() first, so nothing of the agent's runs or points at
 * its code afterwards. An app that runs its own server on the Wiiload port
 * for a while calls hbc_agent_listen(false) first, and true after.
 *
 * Define HBC_AGENT_LAYOUT_ONLY to get only the layouts HBC reads back after
 * the app stops: the crash block and the kept log (at the end of this file).
 */

#ifndef HBC_AGENT_H
#define HBC_AGENT_H

#include <gctypes.h>

/* This SDK's version: the major number changes when an app must change, the
 * minor for new calls, the patch for fixes. 1.0.0 is the first numbered one
 * (HBC 1.16.5); before it, HBC_AGENT_HAS_STOP and HBC_AGENT_HAS_PUSH_KEYS
 * marked new calls. HBCS "agent_version" reports it. */
#define HBC_AGENT_VERSION_MAJOR 1
#define HBC_AGENT_VERSION_MINOR 1
#define HBC_AGENT_VERSION_PATCH 7

#ifndef HBC_AGENT_LAYOUT_ONLY

#ifdef __cplusplus
extern "C" {
#endif

/* hbc_agent_init() copies the struct but not what its pointers point at:
   keep name and version alive while the agent runs. Callbacks get user. */
typedef struct {
	/* Shown by `hbc.py status`, and the crash report's and screenshots'
	   name; default "app". */
	const char *name;
	const char *version;
	/* The agent thread's priority, 0-127 (higher runs first). Keep it below
	   the app's threads; default 40 (libogc's main thread runs at 64). */
	s32 priority;
	/* Seconds libogc's crash screen stays up before returning to HBC;
	   default (0) 3. Negative keeps libogc's own setting, which without
	   __exception_setreload() leaves the screen up for good. */
	s32 crash_reload_s;
	/* Set when the app calls hbc_agent_exit_requested() in its main loop:
	   an exit request then waits up to exit_grace_ms (default 5000) for the
	   app to exit by itself before the agent calls exit(0). Without it, the
	   agent calls on_exit and exit(0) at once. Leave any field 0 for its
	   default. */
	bool app_polls_exit;
	u32 exit_grace_ms;
	/* Runs in the agent's thread before it calls exit(0); save state here. */
	void (*on_exit)(void *user);
	void *user;
	/* Leave the crash handler out. */
	bool no_crash_handler;
	/* The overlay's DEV > Save and Restart app; each is greyed out when
	   NULL. on_save returns whether it saved. on_restart runs in the app's
	   thread once the overlay has closed. */
	bool (*on_save)(void *user);
	void (*on_restart)(void *user);

	/* For a host with its own network server, such as HBC: no listener
	   thread and no network start-up. DEV then leaves out the hbc.py
	   connection and Log to PC switches; hand HBCK, HBCP and HBCH requests
	   to hbc_agent_handle() to keep `hbc.py key`, `screen` and `hw` working. */
	bool no_network;
	/* Also read GameCube controllers in the overlay (START closes it, as
	   HOME does). Set it only if the app called PAD_Init(). On a GameCube
	   controller HBC opens HOME with Z and START together, leaving START
	   alone to the app; an app can do the same, see hbc_agent_home(). */
	bool gc_pads;
	/* Start with HOME's Controller settings > Sideways remote on (see
	   hbc_agent_remote_buttons()). */
	bool sideways_remotes;
	/* Show HOME's Controller settings > GameCube rumble, for an app that
	   rumbles a GameCube controller where it rumbles a remote and asks
	   hbc_agent_gc_rumble() first (HBC does). gc_rumble starts it on. */
	bool gc_rumble_setting;
	bool gc_rumble;
	/* Exit's choices, HBC_AGENT_EXIT_*. hide_exit_choices is a mask of
	   (1 << choice) to leave out. on_exit_choice, if set, runs in the app's
	   thread once the overlay has closed; returning true means the app took
	   care of it (for example through its own shutdown), false lets the
	   agent do it. */
	unsigned hide_exit_choices;
	bool (*on_exit_choice)(int choice, void *user);
	/* Runs once per overlay frame in the app's thread, for work the app's
	   own loop would otherwise do each frame (HBC keeps its network
	   server accepting). Keep it short. */
	void (*on_frame)(void *user);
	/* The hang watchdog's limit, once the app has called hbc_agent_alive():
	   seconds without another call before the agent reports a hang and
	   returns to HBC. Default (0) 60. */
	u32 hang_s;

	/* Opt-in safety tools, each checked once a second by a 4 KiB thread at
	   the highest priority (the hang watchdog's):
	   guard_reload_stub keeps a 6 KiB copy of the loader's reload stub
	   (0x80001800, how exit() gets back to HBC) and puts it back before
	   the app exits or crashes, so the app still returns to HBC after
	   overwriting it; HBCS "safety" says when it was first found changed.
	   Leave it off for an app that installs a stub of its own on purpose.
	   track_memory keeps the lowest free MEM1, MEM2 and heap seen, for
	   HBCS and the end of the kept log. */
	bool guard_reload_stub;
	bool track_memory;
	/* HBC_AGENT_NO_* bits: default safety tools to leave out. */
	u32 no_safety;
	/* The main thread's stack, for its guard: libogc's 128 KiB unless the
	   app gives main() its own (__ppc_main_sp with libogc 3); then its
	   size here, or HBC_AGENT_NO_STACK_GUARD. */
	u32 main_stack_size;
} hbc_agent_config;

enum {
	HBC_AGENT_NO_STACK_GUARD = 1,  /* the breakpoint and marker under main's stack */
	HBC_AGENT_NO_BUTTONS = 2,      /* Reset and Power stay libogc's */
	HBC_AGENT_NO_FLUSH = 4,        /* leave SD and USB mounted at exit */
	HBC_AGENT_NO_FRAMES = 8,       /* no frame pacing (a vertical blank callback) */
	HBC_AGENT_NO_THREADS = 16,     /* no thread list in the kept log */
	HBC_AGENT_NO_IOS_CHECK = 32    /* leave through the reload stub unchecked,
	                                  as agents before HBC 1.10.18 did: no
	                                  descriptor closes, no ES launch, no reset */
};

enum {
	HBC_AGENT_EXIT_HBC,         /* exit(0): back through the reload stub */
	HBC_AGENT_EXIT_SYSTEM_MENU,
	HBC_AGENT_EXIT_RESTART,     /* restart the Wii */
	HBC_AGENT_EXIT_POWER_OFF
};

/* Starts the agent. cfg may be NULL for the defaults. Returns 0, or a
   negative error when the thread cannot start (then nothing of it stays).
   -EALREADY while it runs; after hbc_agent_stop() it starts again. */
s32 hbc_agent_init(const hbc_agent_config *cfg);

/* Undoes hbc_agent_init(), completely, before the app hands the console to
   something else without exit(): reloads IOS, shuts the network down,
   overwrites memory or jumps to another program. When it returns, the
   agent's threads have ended (the listening socket and any connection are
   closed, a transfer in progress fails for its client), the hang watchdog
   is off, and the hooks it set are back as they were: the vertical blank
   callback, the stack guard's breakpoint, Reset and Power, the reset
   function, stdout and stderr, the crash handler. A hook the app replaced
   since keeps the app's. The overlay's speaker sounds and threads go too.
   It does not unmount, flush or shut down the network (the app decides),
   write a crash report or kept log, or return to HBC; crashes from here on
   show libogc's own screen, and exit() writes no kept log.
   Call it from any of the app's threads with interrupts on, never from the
   overlay's callbacks (on_frame, on_exit, slot presses). It returns within
   about a second: 0, or -ETIMEDOUT when an agent thread was blocked in IOS
   (everything else is still undone, and the thread does nothing more when
   it wakes); -EDEADLK, undoing nothing, from one of the agent's own
   threads (on_exit runs in one). Calling it twice, before hbc_agent_init()
   or after a failed one returns 0. Afterwards hbc_agent_alive() and hbc_agent_hold() do
   nothing, hbc_agent_exit_requested() and hbc_agent_home_pending() are
   false, hbc_agent_home() returns -ENODEV, until hbc_agent_init() again.
   Usage:
       hbc_agent_stop();
       IOS_ReloadIOS(...);  // or boot the game */
s32 hbc_agent_stop(void);

/* The overlay's DEV "hbc.py connection" switch, for the app: false closes
   the agent's listening socket on the Wiiload port (TCP 4299), ending a
   transfer in progress with an error for its client, and keeps the network
   as the app leaves it (the agent starts nothing) until true. It returns
   once the port is free for the app to bind: 0, or -ETIMEDOUT after about
   a second if the agent thread did not let go. true listens again on the
   agent's next loop and returns at once. The overlay's switch shows the
   same state, and the user can turn it back on there. Does nothing and
   returns 0 before hbc_agent_init(), after hbc_agent_stop(), or with
   no_network. */
s32 hbc_agent_listen(bool on);

/* True once `hbc.py exit` or `hbc.py run` asked the app to exit. */
bool hbc_agent_exit_requested(void);

/* Waits up to ms for a network start-up in progress (the agent's, or the
 * app's own net_init_async()). 0 when the network is up; -ETIMEDOUT when the
 * start-up is still going after ms; else net_get_status()'s error, at once
 * when none is in progress (no_network, or a start-up that failed). */
s32 hbc_agent_net_wait(u32 ms);

/* Stop the app on a failure that is not a CPU exception, and report it like
 * one: HBC shows it with `hbc.py crash`, with the caller's backtrace, the
 * app's code (any number; HBC never interprets it) and the reason, a
 * printf-style message cut to 63 characters. The reason is also printed, so
 * it ends the kept log. hbc_agent_fatal() then calls exit(0), so the app's
 * own clean-up still runs (atexit, SD and USB caches); if exit() has not
 * reloaded HBC 15 s later (a device unmount waiting on a wedged IOS), the
 * agent's monitor thread leaves the way out, below. hbc_agent_fatal_now()
 * goes straight to the way out, for when the app's state cannot be trusted
 * (a lock may be held, or IOS may be stuck). Both work before
 * hbc_agent_init(); before it there is no monitor, and hbc_agent_fatal()'s
 * exit() runs alone.
 *
 * The way out. hbc_agent_fatal_now(), the hang watchdog, assert(), abort()
 * and the stack guard's marker check all leave the same way. HBC's reload
 * stub (0x80001800) closes every IOS descriptor and launches HBC through ES,
 * waiting on each step for good, so an IOS that stopped answering used to
 * leave the Wii frozen until someone pulled the power. The agent now does
 * the stub's closes itself first, with interrupts off and a time limit on
 * each (0.5 s for IOS's ack, 1 s for the reply), and then, in this order:
 *   1. IOS acked every close, whether or not each got its reply: HBC
 *      launched through ES here, with time limits, by the stub's title, then
 *      OHBC's, then LULZ's; IOS reloads and the Wii is back in HBC, with the
 *      crash block and kept log (HBC_WAY_ES_LAUNCH). Not the stub: its own
 *      launch has no time limit, and a real wedge (a 1 MiB DIP read through
 *      d2x cIOS, 2026-10-25) answered every close and then froze it;
 *   2. every close answered and ES refused every title at once (no HBC
 *      installed): IOS is well, so the reload stub (HBC_WAY_STUB);
 *   3. no launch went ahead, while IOS still acks: /dev/stm/immediate's hot
 *      reset, which IOS takes, so it can end a NAND write (HBC_WAY_STM_RESET);
 *   4. still here, or IOS acked nothing: with AHBPROT open (the app's
 *      meta.xml has <ahb_access/>, and any IOS it reloaded kept it), and not
 *      on a vWii, a system reset through HW_RESETS bit 0, which needs no IOS
 *      and cuts off any NAND write (HBC_WAY_RESET);
 *   5. the reload stub anyway, which may wait for good (HBC_WAY_STUB_ANYWAY).
 * A reset reboots the whole console as a power-on does: boot2, then the
 * System Menu, or Priiloader and what it is set to boot (the agent asks it
 * for nothing). Without Priiloader the Wii stops in the System Menu: the
 * resets are the last resort, for a Wii that would otherwise stay frozen.
 * No reset is tried within 10 minutes of the last one (the crash block's
 * reset_s, read at hbc_agent_init()), so a Wii whose autoboot wedges at once
 * stops instead of looping. The kept log outlived an HW_RESETS reset on the
 * bench Wii (2026-10-24); the crash block across a reset is not shown yet.
 * Where no stub was found and nothing reset the Wii, the agent stops,
 * its kept log written.
 * Each step is written to the crash block's way_out and to the kept log
 * before it is taken, and drawn on the TV in a black panel at the top left
 * of the picture the VI shows, which a power cycle does not lose (HBC
 * 1.10.24 on). A healthy IOS answers the 32 closes in about 25 ms.
 * An exception still leaves through libogc's crash screen and the stub,
 * unchecked: interrupts are off there. HBC_AGENT_NO_IOS_CHECK turns the
 * check off. */
void hbc_agent_fatal(u32 code, const char *fmt, ...)
		__attribute__((noreturn, format(printf, 2, 3)));
void hbc_agent_fatal_now(u32 code, const char *fmt, ...)
		__attribute__((noreturn, format(printf, 2, 3)));

/* The hang watchdog. The first call arms it: from then on, a gap of more
 * than hang_s seconds (default 60) between two calls is a hang, reported
 * like a crash (HBC_CRASH_HANG, with the backtrace of the thread that called
 * hbc_agent_alive()) before the agent returns to HBC (the way out, above).
 * Call it wherever the app makes progress, once a frame is fine: it stores a
 * time. The watchdog is a thread at LWP_PRIO_HIGHEST (127), so a spinning
 * app thread cannot hold it off, except on libogc2, whose priorities run to
 * 255: a thread above 127 that spins starves it. A hang with interrupts
 * disabled stops it too.
 * It pauses while the HOME overlay is open, and while hbc_agent_hold(true)
 * is in force, for a long wait the app expects (a load, a network listing).
 * Holds nest. Before hbc_agent_init() hbc_agent_alive() does nothing: the
 * first call after it arms the watchdog. */
void hbc_agent_alive(void);
void hbc_agent_hold(bool hold);

/* The HOME overlay (link with -lwiiuse -lbte, which WPAD apps already use).
 * Call it from the app's main thread when HOME is pressed, between frames;
 * it pauses the app's loop by running its own until the user closes it with
 * HOME (or B at the top), and returns 0 then. It opens nothing and returns
 * -ENOMEM when the heap has no room for its state (16 KiB) or the frame's
 * copy (600 KiB at 640x480; hbc_agent_home_fb() needs none); -EBUSY when it
 * is already open or no framebuffer is on screen; -ENODEV after
 * hbc_agent_stop(). It borrows a copy of the frame and two framebuffers,
 * about 1.8 MB at 640x480, while open, from MEM1 or MEM2; with no room for
 * the framebuffers it draws over the app's own and puts its picture back.
 * It reads the Wii Remotes itself, so the app needs WPAD_Init(). rmode may
 * be NULL for the preferred video mode. Exit's choices leave the app from
 * inside.
 * On a GameCube controller, open it with Z and START together, as HBC
 * does, so START alone stays the app's:
 *   (PAD_ButtonsDown(0) & PAD_BUTTON_START) && (PAD_ButtonsHeld(0) & PAD_TRIGGER_Z) */
struct _gx_rmodeobj;
s32 hbc_agent_home(const struct _gx_rmodeobj *rmode);

/* The same, drawing into framebuffers the app lends it instead of
 * allocating two: each at least fbWidth * xfbHeight * 2 bytes, 32-byte
 * aligned, in MEM1 or MEM2 (the Wii's video interface scans either), and not
 * the one on screen: it returns -EINVAL, opening nothing, if either is
 * outside MEM1 and MEM2 or is the framebuffer the VI shows now. fb1 may be
 * NULL (one buffer: the menus may tear while they slide). The overlay then
 * reads the app's frame in place instead of copying it, so it needs no
 * memory but its 16 KiB of state. Otherwise as hbc_agent_home(). */
s32 hbc_agent_home_fb(const struct _gx_rmodeobj *rmode, void *fb0, void *fb1);

/* True once when `hbc.py key h` asked for the overlay: check it next to the
 * HOME button, `if ((down & WPAD_BUTTON_HOME) || hbc_agent_home_pending())`. */
bool hbc_agent_home_pending(void);

/* Press overlay keys as `hbc.py key` does: each of "udlrabh12w" is up, down,
 * left, right, A, B, HOME, 1, 2 and WAV, taken one every 12 frames; other
 * characters are skipped (keys may be NULL). The queue holds 64; more are
 * dropped. For another input device, such as a USB keyboard read from
 * on_frame while the overlay is open. Any thread. */
void hbc_agent_push_keys(const char *keys);

/* Show a short message (copied, up to 63 characters) at the top of the HOME
 * overlay for a few seconds. From on_save or a slot item, it replaces the
 * overlay's own "Saved" or "Couldn't save", so an app can say what
 * happened. Does nothing while the overlay is closed. */
void hbc_agent_toast(const char *msg);

/* The two bar buttons beside Exit: slot 0 on its left (blank by default),
 * slot 1 on its right (Shot, a screenshot to sd:/screenshots, by default).
 * The label is copied, up to 15 characters. press runs in the app's thread
 * after the overlay closes. A NULL label restores the default; a slot other
 * than 0 or 1 is ignored. */
void hbc_agent_set_slot(int slot, const char *label, void (*press)(void *user), void *user);

/* A menu for a slot instead of a single action: pressing the button slides
 * it in from the button's side, like DEV and WiiMote. label and title are
 * copied (up to 15 and 39 characters); a NULL label restores the default.
 * Items show in order; info rows (value set) take a whole row, buttons pair
 * up two to a row. The overlay reads items[] and each label and value every
 * frame, so keep them alive and update the strings in place. Up to 12
 * items; more are left out. */
enum {
	HBC_AGENT_ITEM_CLOSE = 1,     /* close the overlay first, then run press */
	HBC_AGENT_ITEM_DISABLED = 2   /* greyed out */
};

typedef struct {
	const char *label;
	const char *value;            /* non-NULL: an info row showing this text */
	void (*press)(void *user);    /* buttons; runs in the app's thread */
	void *user;
	unsigned flags;
} hbc_agent_item;

void hbc_agent_set_slot_menu(int slot, const char *label, const char *title,
							 const hbc_agent_item *items, int count);

/* For hosts with their own server (no_network): answers HBCK (`hbc.py key`),
 * HBCP (`hbc.py screen`) and HBCH (`hbc.py hw`, which borrows 8 KiB for its
 * reply) on an accepted connection whose 16-byte header is hdr, returning
 * false for any other request. The caller closes s. */
bool hbc_agent_handle(s32 s, const u8 *hdr);

/* Calibration measured by WiiMote > More > Calibrate, for this session:
 * hbc_agent_calibration() copies remote chan's (0-3) into out and returns
 * true, or returns false when that remote has none. */
typedef struct {
	bool valid, motionplus;
	int accel[3];      /* raw accelerometer at rest */
	int gyro[3];       /* raw MotionPlus rates at rest (its zero offsets) */
	int stick[2];      /* raw Nunchuk stick centre */
} hbc_agent_cal;

bool hbc_agent_calibration(int chan, hbc_agent_cal *out);

/* Controller settings > Sideways remote (off unless cfg.sideways_remotes):
 * a Wii Remote held sideways with its D-pad at the left gets its D-pad
 * turned to match, Up acting as Left and so on, in the overlay and in any
 * menu of the app's that asks. Call hbc_agent_remotes_scanned() after each
 * WPAD_ScanPads(), then pass a remote's buttons (down, held or up) through
 * hbc_agent_remote_buttons(); the remote's data format needs the
 * accelerometer (WPAD_FMT_BTNS_ACC or _ACC_IR). The setting lasts until the
 * app exits; read it with hbc_agent_sideways_remotes() to keep it longer.
 * Like hbc_agent_toast() and hbc_agent_calibration(), these and the rumble
 * calls below are in the HOME overlay's object: using one links the overlay
 * in, which needs -lwiiuse -lbte. */
void hbc_agent_remotes_scanned(void);
u32 hbc_agent_remote_buttons(int chan, u32 buttons);
bool hbc_agent_sideways_remotes(void);
/* Whether remote chan's D-pad is being turned now (HBC shows it). */
bool hbc_agent_remote_sideways(int chan);

/* Whether Controller settings let remote chan rumble: Rumble, all and the
 * remote's own WiiMote > Rumble turn it off for the session, and the agent
 * then stops its motor whenever the app starts it. Ask before starting a
 * motor to know whether one will run. */
bool hbc_agent_remote_rumble(int chan);
/* Controller settings > GameCube rumble (shown only with
 * cfg.gc_rumble_setting; off unless cfg.gc_rumble): whether the app should
 * rumble a GameCube controller where it rumbles a remote. The agent never
 * runs a GameCube controller's motor itself. Lasts until the app exits; read
 * it to keep it longer. False when cfg.gc_rumble_setting is not set. */
bool hbc_agent_gc_rumble(void);

#ifdef __cplusplus
}
#endif

#endif /* HBC_AGENT_LAYOUT_ONLY */

/* ---- Layouts: what HBC reads back after the app stops ---------------------
 * The crash block and the kept log, all an app gets with
 * HBC_AGENT_LAYOUT_ONLY (HBC itself includes this header that way). */

/* The crash block sits in MEM2 next to hbc_netlog.h's kept copy: IOS clears
 * low memory when the reload stub boots the installed channel, and HBC reads
 * this before its own allocations could reach it. It is written only as the
 * app stops, like the kept log and the log target's copy: the app's MEM2 may
 * cover these addresses while it runs. */
#define HBC_CRASH_ADDR 0x91800020
#define HBC_CRASH_MAGIC 0x48424343 /* 'HBCC' */
#define HBC_CRASH_VERSION 2
#define HBC_CRASH_FRAMES 12
#define HBC_CRASH_REASON 64

/* What stopped the app. */
enum {
	HBC_CRASH_EXCEPTION = 0, /* a CPU exception; `exception` says which */
	HBC_CRASH_FATAL = 1,     /* hbc_agent_fatal(): the app's code and reason */
	HBC_CRASH_HANG = 2,      /* no hbc_agent_alive() for hang_s seconds */
	HBC_CRASH_ASSERT = 3,    /* assert() failed; the reason is file:line: expression */
	HBC_CRASH_ABORT = 4,     /* abort() */
	HBC_CRASH_STACK = 5      /* the main thread overran its stack */
};

/* How the agent left the app (hbc_crash_block.way_out; see "The way out"
 * below hbc_agent_fatal()). */
enum {
	HBC_WAY_NOT_CHECKED = 0, /* the reload stub, unchecked: an exception, a
	                            check turned off, or an agent before HBC 1.10.18 */
	HBC_WAY_STUB = 1,        /* IOS closed every descriptor and ES refused every
	                            HBC title at once: the reload stub */
	HBC_WAY_ES_LAUNCH = 2,   /* IOS acked every close: HBC launched through ES
	                            directly, with time limits (HBC 1.10.24 on;
	                            before, only when a close got no reply) */
	HBC_WAY_RESET = 3,       /* a system reset through HW_RESETS (AHBPROT;
	                            needs no IOS) */
	HBC_WAY_STM_RESET = 4,   /* a system reset through /dev/stm/immediate
	                            (while IOS still answers) */
	HBC_WAY_STUB_ANYWAY = 5  /* no launch and no reset worked, or a reset
	                            came in the last 10 minutes: the reload stub
	                            anyway, which may wait for good */
};

typedef struct {
	u32 magic;
	u32 version;
	u32 exception;   /* PPC_EXCPT_*, e.g. 3 for DSI; 0 for a fatal or a hang */
	u32 pc, msr, lr, cr, ctr;
	u32 dar, dsisr;  /* data address and cause, for DSI and alignment */
	u32 sp;
	u32 uptime_ms;   /* since hbc_agent_init() */
	u32 frames[HBC_CRASH_FRAMES]; /* return addresses from the stack */
	char app[20];
	/* Version 2 on; a version 1 block had its check here. */
	u32 kind;        /* HBC_CRASH_* */
	u32 code;        /* the app's own, for a fatal; never interpreted */
	char reason[HBC_CRASH_REASON]; /* ASCII, NUL-terminated */
	u32 check;       /* hbc_crash_check(): the words above */
	/* HBC 1.10.18 on: the way out, after version 2's check, so an older HBC
	 * still reads the block as version 2 and stops at its check. Valid when
	 * way_magic is HBC_CRASH_WAY_MAGIC and way_check matches. */
	u32 way_magic;   /* HBC_CRASH_WAY_MAGIC */
	u32 way_out;     /* HBC_WAY_* */
	u32 reset_s;     /* when the agent chose a reset: seconds by the Wii's
	                    clock (libogc's gettime()), for the reset-loop guard */
	u32 way_check;   /* hbc_crash_way_check() */
} hbc_crash_block;

#define HBC_CRASH_WAY_MAGIC 0x57415931 /* 'WAY1' */
#define HBC_CRASH_V1_WORDS 29 /* words before a version 1 block's check */
#define HBC_CRASH_V2_WORDS 47 /* words before a version 2 block's check */

static inline u32 hbc_check_words(const void *p, u32 words) {
	const u32 *w = (const u32 *) p;
	u32 i, x = 0x5a17c0de;

	for (i = 0; i < words; ++i)
		x = ((x << 5) | (x >> 27)) ^ w[i];
	return x;
}

static inline u32 hbc_crash_check(const hbc_crash_block *b) {
	return hbc_check_words(b, HBC_CRASH_V2_WORDS);
}

static inline u32 hbc_crash_way_check(const hbc_crash_block *b) {
	return hbc_check_words(&b->way_magic, 3);
}

/* The app's last output, kept for HBC across the reload (`hbc.py lastlog`):
 * the end of what it printed to stdout and stderr, written as it stops (an
 * exception, hbc_agent_fatal(), a hang, or exit() and returning from main).
 * Like the crash block it is written only then, since the app's own MEM2
 * may cover this address while it runs. */
#define HBC_LASTLOG_ADDR 0x91800100
#define HBC_LASTLOG_MAGIC 0x4842434c /* 'HBCL' */
#define HBC_LASTLOG_VERSION 1
#define HBC_LASTLOG_SIZE 4096

/* Why the log was kept. */
enum {
	HBC_LASTLOG_EXIT = 0,      /* exit() or a return from main */
	HBC_LASTLOG_EXCEPTION = 1,
	HBC_LASTLOG_FATAL = 2,
	HBC_LASTLOG_HANG = 3,
	HBC_LASTLOG_ABORT = 4,     /* assert() or abort() */
	HBC_LASTLOG_STACK = 5,     /* a stack overflow */
	HBC_LASTLOG_POWER = 6      /* the Power button */
};

typedef struct {
	u32 magic;
	u32 version;
	u32 why;         /* HBC_LASTLOG_* */
	u32 len;         /* bytes of text */
	u32 uptime_ms;   /* since hbc_agent_init() */
	char app[20];
	char text[HBC_LASTLOG_SIZE];
	u32 check;       /* hbc_lastlog_check() */
} hbc_lastlog_block;

static inline u32 hbc_lastlog_check(const hbc_lastlog_block *b) {
	return hbc_check_words(b, (sizeof(*b) - sizeof(b->check)) / 4);
}

#endif /* HBC_AGENT_H */
