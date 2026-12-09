/* The agent's code that needs no libogc, so tests/host/test_hbc_agent.py
 * builds it on the PC (under AddressSanitizer). */

#ifndef AGENT_PORTABLE_H
#define AGENT_PORTABLE_H

/* A thread's priority on libogc's LWP_* scale (0-255 on libogc2, 0-127 on
 * libogc 1.x) from the scheduler's core priority (lwp_cntrl.cur_prio):
 * libogc2's __lwp_priofromcore(), which 1.x's 0-127 also follow. */
static inline int agent_prio_from_core(unsigned core) {
	return core & 128 ? 255 ^ core : 128 ^ core;
}

/* Appends printf text at buf + *n and moves *n past it, stopping at size - 1
 * (the text is cut there, and buf stays NUL-terminated), so a reply built
 * from many calls never runs past its buffer. Returns the new *n. A JSON
 * part another file adds (safety_json, the overlay's) is built with it from
 * its own 0, so it returns at most its size - 1. */
int agent_jcat(char *buf, int *n, int size, const char *fmt, ...)
	__attribute__((format(printf, 4, 5)));

/* A JSON reply (HBCS, HBCH) built in parts that may not fit its buffer: the
 * parts go in with agent_jcat up to size - AGENT_JSON_TAIL, keeping that
 * much back. After each part that leaves the object complete but for its
 * closing brace, agent_json_mark records the place. agent_json_end then
 * returns the reply's length: n as it is when everything fit (the last part
 * closed the object), or else the object cut back to the last mark and
 * closed with ,"truncated":true} ({"truncated":true} without a mark), so a
 * reply that does not fit still parses and says so. */
#define AGENT_JSON_TAIL 19   /* ,"truncated":true} and its NUL */
static inline void agent_json_mark(int n, int size, int *mark) {
	if (n < size - AGENT_JSON_TAIL - 1)
		*mark = n;
}
int agent_json_end(char *buf, int n, int size, int mark);

/* HBCL's first line, the same as HBC's kept log starts with:
 * "HBCL 1 live <uptime ms> <name>\n", the name cut (and any control
 * character in it made '?') so the line and its NUL fit AGENT_HBCL_HEADER
 * bytes. Returns the line's length. */
#define AGENT_HBCL_HEADER 64
int agent_hbcl_header(char *out, unsigned uptime_ms, const char *name);

/* Writes len bytes into a ring of size bytes at head, as a byte-by-byte
 * copy would leave it but with at most two memcpy: only the last size bytes
 * of a longer write are copied. Returns the new head. */
unsigned agent_ring_put(char *ring, unsigned size, unsigned head, const char *p, unsigned len);

/* Reset (1) or Power (2) pressed, from the interrupt: the first press is
 * kept until it is taken, as the Wii Menu's cbReset and cbPowerOff keep a
 * request already pending. */
static inline void agent_button_press(volatile unsigned *button, unsigned which) {
	if (!*button)
		*button = which;
}

/* DEV > Info's Console row: a Wii U in Wii mode when HW_CHIPREVID says so
 * (chip, which needs AHBPROT and is false without it), or when the Wii
 * Menu's installed version (its TMD's title version, 0 when unread) is the
 * vWii's 4.3J, 4.3U or 4.3E (608-610), which no Wii has. */
static inline int agent_console_vwii(int chip, unsigned menu) {
	return chip || (menu >= 608 && menu <= 610);
}

/* A slot menu's item count as the overlay takes it: 0 to 12. */
#define AGENT_MENU_ITEMS 12
static inline int agent_menu_count(int count) {
	return count < 0 ? 0 : count > AGENT_MENU_ITEMS ? AGENT_MENU_ITEMS : count;
}

/* An item press from the overlay's slot menus, arg = slot * 16 + item
 * (ov_ui.c; slot 0 or 1): the item's index in that slot's menu of count
 * items, or -1 when arg names no item there. */
static inline int agent_menu_item(int arg, int count) {
	return arg >= 0 && arg < 32 && arg % 16 < count ? arg % 16 : -1;
}

/* An analogue stick (GameCube main stick, Classic left stick, Nunchuk) as
 * D-pad presses for the HOME overlay's menus. x and y are its offset from
 * the centre in GameCube units (about -100 to 100, right and up positive).
 * Going past AGENT_STICK_ON presses the direction it is furthest out in,
 * once; held there it repeats after AGENT_STICK_DELAY frames, then every
 * AGENT_STICK_REPEAT. It lets go when it comes back inside AGENT_STICK_OFF
 * along that direction, so a stick resting near the threshold does not
 * chatter. A state set to AGENT_STICK_HELD (a stick held as the overlay
 * opens) presses nothing until the stick is centred. frames: sixtieths since
 * the last call. Returns the direction pressed, or AGENT_STICK_NONE. */
enum {
	AGENT_STICK_HELD = -1, AGENT_STICK_NONE, AGENT_STICK_UP, AGENT_STICK_DOWN, AGENT_STICK_LEFT,
	AGENT_STICK_RIGHT
};
#define AGENT_STICK_ON 56
#define AGENT_STICK_OFF 32
#define AGENT_STICK_DELAY 24   /* 0.4 s, then */
#define AGENT_STICK_REPEAT 8   /* 7.5 a second */

typedef struct {
	int dir;    /* the direction held, AGENT_STICK_NONE or AGENT_STICK_HELD */
	int wait;   /* frames to its next repeat */
} agent_stick;

int agent_stick_step(agent_stick *s, int x, int y, int frames);

/* The HOME overlay copies the app's output (up to 8 KiB, interrupts off)
 * for its Log page only while DEV is open and the log has been written
 * since the last copy. copied holds the log's write count + 1 at that copy,
 * 0 before the first. Returns whether to copy now, and records it. */
static inline int agent_log_recopy(int dev_open, unsigned writes, unsigned long long *copied) {
	if (!dev_open || *copied == writes + 1ull)
		return 0;
	*copied = writes + 1ull;
	return 1;
}

/* hbc_agent_home_fb()'s check of the framebuffers an app lends, by address
 * (cached or uncached alias alike): fb0 is needed, each must be in MEM1 or
 * MEM2 (the Wii's video interface scans either; Wii64 shows its game from
 * MEM2), and neither may be the one on screen, shown, whose picture the
 * overlay reads while it draws. */
static inline int agent_vi_ram(unsigned a) {
	a &= 0x1fffffff;
	return a < 0x01800000 || (a >= 0x10000000 && a < 0x14000000);
}

static inline int agent_fb_lendable(unsigned fb0, unsigned fb1, unsigned shown) {
	shown &= 0x1fffffff;
	return fb0 && agent_vi_ram(fb0) && (fb0 & 0x1fffffff) != shown &&
		(!fb1 || (agent_vi_ram(fb1) && (fb1 & 0x1fffffff) != shown));
}

#endif
