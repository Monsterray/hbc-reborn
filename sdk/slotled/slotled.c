/* slotled: the Wii's blue disc-slot light (slotled.h).
 *
 * The pin. The slot light is Hollywood GPIO 5, active high, and IOS gives
 * the PowerPC that pin (HW_GPIO_OWNER), so the PowerPC's GPIO bank,
 * HW_GPIOB_OUT, switches it. slotled uses the bank at 0x0d0000c0, which the
 * PowerPC reaches with AHBPROT closed too: slotled needs no AHBPROT and
 * touches no 0x0d8xxxxx register. (0x0d8000c0 is the same bank, read the
 * same on the dev Wii with AHBPROT open and closed, RESEARCH.md item 1;
 * Priiloader and wiipax's stub use that address.) slotled_init() checks
 * that the direction register has the pin set as an output.
 *
 * Brightness. One periodic alarm fires at the start of each 4 ms period:
 * it works out the level the effect shows now, turns the light on and arms
 * a second, one-shot alarm for the moment it goes off again. So a level
 * costs two short interrupts a period, and a steady 0 or 255 costs nothing:
 * the alarms stop until the next change. The on-time is level squared, so
 * levels look evenly spaced to the eye.
 *
 * Time is counted in periods, not read from the clock, so an effect's
 * steps line up exactly with what slotled_effect_level() says on a PC.
 *
 * IOS. /dev/stm/immediate ioctl 0x6002 takes the illumination level
 * (0 off, 1 dim, 2 bright); 0x6001 starts one of 30 flash patterns, with
 * the pattern in bits 0-7 of the first word and the priority in bits 8-15
 * (WiiBrew, /dev/stm/immediate). Bit 16 loads a pattern of the caller's
 * own; its layout is not known, so slotled_ios_flash_raw() sends any
 * buffer for finding out.
 *
 * SYSCONF. Slot illumination is the last byte of IPL.IDL, a small array
 * of two: the standby mode, then Slot illumination (RESEARCH.md item 2).
 * The file is 0x4000 bytes: "SCv0", a big-endian count and offsets, then
 * entries of one byte (type << 5 | name length - 1), the name and the
 * value. slotled_sysconf_illum() finds it the way libogc's CONF_Get does
 * and changes that one byte, so nothing else in the file moves.
 */

#include <string.h>

#include "slotled.h"

#ifndef SLOTLED_NO_OGC
#include <stdio.h>
#include <unistd.h>
#include <gccore.h>
#include <ogc/conf.h>
#include <ogc/machine/processor.h>
#include <ogc/ipc.h>
#include <ogc/stm.h>
#endif

#define PIN 0x20u
#define MIN_ON_US 20u               /* shorter is not seen at all */
#define FULL_GAP_US 100u            /* nearer the period's end is full on */

/* ---- Pure parts ------------------------------------------------------- */

static int bad_level(int level)
{
	return level < 0 || level > SLOTLED_MAX;
}

uint32_t slotled_duty_us(int level)
{
	uint32_t us;

	if (level <= 0)
		return 0;
	if (level >= SLOTLED_MAX)
		return SLOTLED_PERIOD_US;
	us = ((uint32_t)level * (uint32_t)level * SLOTLED_PERIOD_US + 65024u) / 65025u;
	if (us < MIN_ON_US)
		us = MIN_ON_US;
	if (us > SLOTLED_PERIOD_US - FULL_GAP_US)
		us = SLOTLED_PERIOD_US;
	return us;
}

int slotled_effect_level(const slotled_effect *e, uint64_t ms, int start, int *done)
{
	uint64_t total = 0, cycle, t;
	uint32_t i;
	int prev;

	if (done)
		*done = 0;
	if (!e || !e->steps || !e->count) {
		if (done)
			*done = 1;
		return start;
	}
	for (i = 0; i < e->count; i++)
		total += e->steps[i].ms;
	if (!total) {
		if (done)
			*done = 1;
		return e->steps[e->count - 1].level;
	}
	cycle = ms / total;
	if (e->repeat && cycle >= e->repeat) {
		if (done)
			*done = 1;
		return e->steps[e->count - 1].level;
	}
	t = ms % total;
	prev = cycle ? e->steps[e->count - 1].level : start;
	for (i = 0; i < e->count; i++) {
		const slotled_step *s = &e->steps[i];

		if (t < s->ms) {
			if (!s->fade)
				return s->level;
			return prev + ((int)s->level - prev) * (int)t / (int)s->ms;
		}
		t -= s->ms;
		prev = s->level;
	}
	return prev;
}

/* Appends a step, joining it to the last one when both hold the same
 * level. */
static int add(slotled_step *steps, size_t max, size_t *n, int level, int fade, uint32_t ms)
{
	if (!ms)
		return 0;
	if (*n && !fade && !steps[*n - 1].fade && steps[*n - 1].level == level &&
	    ms <= 0xFFFFu - steps[*n - 1].ms) {
		steps[*n - 1].ms += ms;
		return 0;
	}
	if (ms > 0xFFFF)
		return SLOTLED_E_ARG;
	if (*n >= max)
		return SLOTLED_E_TOO_LONG;
	steps[*n].level = (uint8_t)level;
	steps[*n].fade = (uint8_t)(fade != 0);
	steps[*n].ms = (uint16_t)ms;
	(*n)++;
	return 0;
}

#define ADD(level, fade, ms) do { int r_ = add(steps, max, &n, level, fade, ms); \
	if (r_) return r_; } while (0)

int slotled_build_blink(slotled_step *steps, size_t max, int level, uint32_t on_ms, uint32_t off_ms)
{
	size_t n = 0;

	if (bad_level(level) || !on_ms)
		return SLOTLED_E_ARG;
	ADD(level, 0, on_ms);
	ADD(0, 0, off_ms);
	return (int)n;
}

int slotled_build_pulse(slotled_step *steps, size_t max, int lo, int hi, uint32_t period_ms)
{
	size_t n = 0;

	if (bad_level(lo) || bad_level(hi) || period_ms < 2)
		return SLOTLED_E_ARG;
	ADD(hi, 1, period_ms / 2);
	ADD(lo, 1, period_ms - period_ms / 2);
	return (int)n;
}

int slotled_build_heartbeat(slotled_step *steps, size_t max, int level, uint32_t period_ms)
{
	size_t n = 0;

	if (bad_level(level) || period_ms < 600)
		return SLOTLED_E_ARG;
	ADD(level, 0, 80);
	ADD(0, 1, 140);
	ADD(level, 0, 80);
	ADD(0, 1, 300);
	ADD(0, 0, period_ms - 600);
	return (int)n;
}

/* Dots and dashes for ' ' .. 'Z', 0 where there is no code. */
static const char *const morse[] = {
	/*   */ 0, /* ! */ "-.-.--", /* " */ ".-..-.", /* # */ 0, /* $ */ "...-..-",
	/* % */ 0, /* & */ ".-...", /* ' */ ".----.", /* ( */ "-.--.", /* ) */ "-.--.-",
	/* * */ 0, /* + */ ".-.-.", /* , */ "--..--", /* - */ "-....-", /* . */ ".-.-.-",
	/* / */ "-..-.",
	"-----", ".----", "..---", "...--", "....-", ".....", "-....", "--...", "---..", "----.",
	/* : */ "---...", /* ; */ "-.-.-.", /* < */ 0, /* = */ "-...-", /* > */ 0,
	/* ? */ "..--..", /* @ */ ".--.-.",
	".-", "-...", "-.-.", "-..", ".", "..-.", "--.", "....", "..", ".---", "-.-", ".-..",
	"--", "-.", "---", ".--.", "--.-", ".-.", "...", "-", "..-", "...-", ".--", "-..-",
	"-.--", "--.."
};

static const char *morse_code(char c)
{
	if (c >= 'a' && c <= 'z')
		c = (char)(c - 'a' + 'A');
	if (c == '_')
		return "..--.-";
	if (c < ' ' || c > 'Z')
		return 0;
	return morse[c - ' '];
}

int slotled_build_morse(slotled_step *steps, size_t max, const char *text, int level,
                        uint32_t unit_ms, int *chars)
{
	size_t n = 0;
	int sent = 0;
	int gap = 0;            /* units of dark owed before the next mark */

	if (chars)
		*chars = 0;
	if (!text || bad_level(level) || !unit_ms || unit_ms * 7 > 0xFFFF)
		return SLOTLED_E_ARG;
	for (; *text; text++) {
		const char *code = morse_code(*text);

		if (!code) {
			if (n)
				gap = 7;
			sent++;
			continue;
		}
		if (gap)
			ADD(0, 0, gap * unit_ms);
		for (; *code; code++) {
			ADD(level, 0, (*code == '-' ? 3 : 1) * unit_ms);
			if (code[1])
				ADD(0, 0, unit_ms);
		}
		gap = 3;
		sent++;
		if (chars)
			*chars = sent;
	}
	/* A word's gap after the end, so a repeat reads as a new word. */
	if (n)
		ADD(0, 0, 7 * unit_ms);
	if (chars)
		*chars = sent;
	return (int)n;
}

static uint32_t be16(const uint8_t *p)
{
	return (uint32_t)p[0] << 8 | p[1];
}

int slotled_sysconf_illum(uint8_t *sc, size_t size, int set)
{
	static const char name[] = "IPL.IDL";
	const size_t nlen = sizeof name - 1;
	uint32_t count, i;

	if (!sc || size < 8 || memcmp(sc, "SCv0", 4))
		return SLOTLED_E_FORMAT;
	count = be16(sc + 4);
	if (6 + 2 * (size_t)count > size)
		return SLOTLED_E_FORMAT;
	for (i = 0; i < count; i++) {
		size_t off = be16(sc + 6 + 2 * i), val;
		int old;

		if (off >= size || (size_t)(sc[off] & 0x1F) + 1 != nlen ||
		    off + 1 + nlen + 2 > size || memcmp(sc + off + 1, name, nlen))
			continue;
		/* A small array (type 2) of exactly 2 bytes (a length byte of 1),
		 * shutdown mode then Slot illumination: the Wii Menu reads no other
		 * size, and replaces one that is not 2 bytes. */
		if (sc[off] >> 5 != 2 || sc[off + 1 + nlen] != 1)
			return SLOTLED_E_FORMAT;
		val = off + 1 + nlen + 1 + sc[off + 1 + nlen];
		if (val >= size)
			return SLOTLED_E_FORMAT;
		old = sc[val];
		if (old > SLOTLED_ILLUM_BRIGHT)
			return SLOTLED_E_FORMAT;
		if (set >= SLOTLED_ILLUM_OFF && set <= SLOTLED_ILLUM_BRIGHT)
			sc[val] = (uint8_t)set;
		return old;
	}
	return SLOTLED_E_FORMAT;
}

/* ---- The timer's decisions, period by period ---------------------------
 *
 * Plain C, so tests/host/test_slotled.py runs them on a PC (slotled_host
 * includes this file). They give the levels slotled_effect_level gives
 * every 4 ms, but go forward from where they were: each period costs the
 * steps it passes, not a walk of all of them, and only 32-bit arithmetic. */

#define PERIOD_MS (SLOTLED_PERIOD_US / 1000)

typedef struct {
	slotled_effect e;
	uint32_t total;             /* e's steps' ms, summed once by start() */
	uint32_t i, in, cycle;      /* now: `in` ms into step i, in cycle `cycle` */
	int prev;                   /* the level step i fades from */
	int held;                   /* the level once ended */
	int under;                  /* the effect's level, beneath a flash */
	int flash_level;
	volatile uint32_t flash_left;   /* periods of flash still to show */
	volatile int ended;         /* over: the light holds `held` */
	volatile int shown;         /* the level this period */
} player;

/* An effect, from the level beneath any flash now. */
static void start(player *p, const slotled_step *steps, uint32_t n, uint32_t repeat)
{
	uint32_t i;

	p->e.steps = steps;
	p->e.count = n;
	p->e.repeat = repeat;
	for (p->total = 0, i = 0; i < n; i++)
		p->total += steps[i].ms;
	p->i = p->in = p->cycle = 0;
	p->prev = p->under;
	p->ended = 0;
}

/* `level` over the effect for `ms`; a shorter flash does not cut a longer
 * one short. */
static void flash(player *p, int level, uint32_t ms)
{
	uint32_t n = ms / PERIOD_MS + (ms % PERIOD_MS != 0);

	p->flash_level = level;
	if (n > p->flash_left)
		p->flash_left = n;
}

/* The effect's level now, then a period on. */
static int effect_now(player *p)
{
	const slotled_step *s;
	int level;

	if (!p->e.count || !p->total) {
		p->ended = 1;
		return p->held = p->e.count ? p->e.steps[p->e.count - 1].level : p->prev;
	}
	while (p->in >= p->e.steps[p->i].ms) {
		p->in -= p->e.steps[p->i].ms;
		p->prev = p->e.steps[p->i].level;
		if (++p->i == p->e.count) {
			p->i = 0;
			if (p->e.repeat && ++p->cycle >= p->e.repeat) {
				p->ended = 1;
				return p->held = p->prev;
			}
		}
	}
	s = &p->e.steps[p->i];
	level = s->fade ? p->prev + ((int)s->level - p->prev) * (int)p->in / (int)s->ms : s->level;
	p->in += PERIOD_MS;
	return level;
}

/* One period: sets p->shown. Returns 1 when the timer may stop after it:
 * the effect is over on a steady off or full, and no flash is left (a
 * flash's last period may be off or full while the level beneath is not). */
static int tick(player *p)
{
	int level = p->ended ? p->held : effect_now(p), flashing = 0;
	uint32_t us;

	p->under = level;
	if (p->flash_left) {
		p->flash_left--;
		level = p->flash_level;
		flashing = 1;
	}
	p->shown = level;
	us = slotled_duty_us(level);
	return p->ended && !flashing && (us == 0 || us == SLOTLED_PERIOD_US);
}

#ifndef SLOTLED_NO_OGC

/* ---- Directly --------------------------------------------------------- */

#ifndef SLOTLED_GPIOB               /* the host test gives its own */
#define SLOTLED_GPIOB 0xCD0000C0    /* HW_GPIOB_OUT, uncached */
#endif

static volatile u32 *gpio;          /* HW_GPIOB_OUT; [1] is HW_GPIOB_DIR */
static int was_on;
static syswd_t period_alarm, off_alarm;
static int alarms_made, ticking;

static slotled_step own[SLOTLED_MAX_STEPS];
static player pl;                   /* what plays */

static void pin(int on)
{
	if (on)
		gpio[0] |= PIN;
	else
		gpio[0] &= ~PIN;
}

static void off_edge(syswd_t alarm, void *arg)
{
	(void)alarm;
	(void)arg;
	pin(0);
}

static void stop_ticking(void)
{
	if (ticking) {
		SYS_CancelAlarm(period_alarm);
		SYS_CancelAlarm(off_alarm);
		ticking = 0;
	}
}

/* At the start of each period, with interrupts off. */
static void period_start(syswd_t alarm, void *arg)
{
	int stop = tick(&pl);
	u32 us = slotled_duty_us(pl.shown);

	(void)alarm;
	(void)arg;
	pin(us != 0);
	if (us && us < SLOTLED_PERIOD_US) {
		struct timespec t = { 0, (long)us * 1000 };
		SYS_SetAlarm(off_alarm, &t, off_edge, NULL);
	} else {
		/* A late period run back to back may leave the last one's off
		 * edge pending: it must not cut a full level. */
		SYS_CancelAlarm(off_alarm);
	}
	if (stop) {
		SYS_CancelAlarm(period_alarm);
		ticking = 0;
	}
}

static void start_ticking(void)
{
	struct timespec p = { 0, SLOTLED_PERIOD_US * 1000 };
	struct timespec now = { 0, 1000 };

	if (ticking)
		return;
	ticking = 1;
	SYS_SetPeriodicAlarm(period_alarm, &now, &p, period_start, NULL);
}

int slotled_init(void)
{
	volatile u32 *const bank = (volatile u32 *)SLOTLED_GPIOB;

	if (gpio)
		return SLOTLED_OK;
	if (!(bank[1] & PIN))
		return SLOTLED_E_NO_PIN;
	gpio = bank;
	if (!alarms_made) {
		if (SYS_CreateAlarm(&period_alarm) < 0)
			return gpio = NULL, SLOTLED_E_NO_ALARM;
		if (SYS_CreateAlarm(&off_alarm) < 0) {
			SYS_RemoveAlarm(period_alarm);
			return gpio = NULL, SLOTLED_E_NO_ALARM;
		}
		alarms_made = 1;
	}
	was_on = (gpio[0] & PIN) != 0;
	pl = (player){ .held = was_on ? SLOTLED_MAX : 0, .ended = 1 };
	pl.under = pl.shown = pl.held;
	return SLOTLED_OK;
}

void slotled_shutdown(void)
{
	u32 isr;

	if (!gpio)
		return;
	_CPU_ISR_Disable(isr);
	stop_ticking();
	pin(was_on);
	_CPU_ISR_Restore(isr);
	if (alarms_made) {
		SYS_RemoveAlarm(period_alarm);
		SYS_RemoveAlarm(off_alarm);
		alarms_made = 0;
	}
	gpio = NULL;
}

/* Starts `n` steps already in own[] (or the caller's), from the effect's
 * level now (beneath any flash). */
static int run(const slotled_step *steps, u32 n, u32 repeat)
{
	u32 isr;

	if (!gpio)
		return SLOTLED_E_NOT_INIT;
	_CPU_ISR_Disable(isr);
	start(&pl, steps, n, repeat);
	start_ticking();
	_CPU_ISR_Restore(isr);
	return SLOTLED_OK;
}

int slotled_get(void)
{
	return pl.shown;
}

/* The builders fill next[]; only a good build replaces own[], so a bad
 * argument leaves the running effect alone. */
static slotled_step next[SLOTLED_MAX_STEPS];

static int take(int n, u32 repeat)
{
	u32 isr;

	if (n < 0)
		return n;
	_CPU_ISR_Disable(isr);
	stop_ticking();
	memcpy(own, next, (size_t)n * sizeof own[0]);
	_CPU_ISR_Restore(isr);
	return run(own, (u32)n, repeat);
}

#define BUILD(call, repeat) do { \
	if (!gpio) return SLOTLED_E_NOT_INIT; \
	return take(call, repeat); } while (0)

int slotled_set(int level)
{
	/* One period at the level, once: then it holds. */
	BUILD(slotled_build_blink(next, SLOTLED_MAX_STEPS, level, PERIOD_MS, 0), 1);
}

int slotled_blink(int level, uint32_t on_ms, uint32_t off_ms, uint32_t count)
{
	BUILD(slotled_build_blink(next, SLOTLED_MAX_STEPS, level, on_ms, off_ms), count);
}

int slotled_pulse(int lo, int hi, uint32_t period_ms, uint32_t count)
{
	BUILD(slotled_build_pulse(next, SLOTLED_MAX_STEPS, lo, hi, period_ms), count);
}

int slotled_heartbeat(int level, uint32_t period_ms, uint32_t count)
{
	BUILD(slotled_build_heartbeat(next, SLOTLED_MAX_STEPS, level, period_ms), count);
}

int slotled_morse(const char *text, int level, uint32_t unit_ms, uint32_t count)
{
	int chars, r;

	if (!gpio)
		return SLOTLED_E_NOT_INIT;
	r = take(slotled_build_morse(next, SLOTLED_MAX_STEPS, text, level, unit_ms, &chars), count);
	return r < 0 ? r : chars;
}

int slotled_play(const slotled_effect *e)
{
	if (!e || (e->count && !e->steps))
		return SLOTLED_E_ARG;
	/* run() sums the steps with interrupts off, in 32 bits. */
	if (e->count > SLOTLED_MAX_PLAY)
		return SLOTLED_E_TOO_LONG;
	return run(e->steps, e->count, e->repeat);
}

int slotled_flash(int level, uint32_t ms)
{
	u32 isr;

	if (bad_level(level))
		return SLOTLED_E_ARG;
	if (!gpio)
		return SLOTLED_E_NOT_INIT;
	_CPU_ISR_Disable(isr);
	flash(&pl, level, ms);
	start_ticking();
	_CPU_ISR_Restore(isr);
	return SLOTLED_OK;
}

int slotled_busy(void)
{
	return gpio && (!pl.ended || pl.flash_left);
}

void slotled_wait(void)
{
	while (slotled_busy())
		usleep(SLOTLED_PERIOD_US);
}

/* ---- Through IOS ------------------------------------------------------- */

static int stm(u32 ioctl, const u32 in[8], u32 out[8])
{
	static u32 bin[8] ATTRIBUTE_ALIGN(32), bout[8] ATTRIBUTE_ALIGN(32);
	static const char dev[] ATTRIBUTE_ALIGN(32) = "/dev/stm/immediate";
	s32 fd, r;

	fd = IOS_Open(dev, 0);
	if (fd < 0)
		return fd;
	memcpy(bin, in, sizeof bin);
	memset(bout, 0, sizeof bout);
	r = IOS_Ioctl(fd, ioctl, bin, sizeof bin, bout, sizeof bout);
	IOS_Close(fd);
	if (out)
		memcpy(out, bout, sizeof bout);
	return r;
}

int slotled_ios_level(int illum)
{
	u32 in[8] = { 0 };

	if (illum < SLOTLED_ILLUM_OFF || illum > SLOTLED_ILLUM_BRIGHT)
		return SLOTLED_E_ARG;
	in[0] = (u32)illum;
	if (stm(0x6002, in, NULL) >= 0)
		return SLOTLED_OK;
	/* If IOS keeps to one handle, libogc's (when it opened one). */
	return STM_SetLedMode((u32)illum) < 0 ? SLOTLED_E_IOS : SLOTLED_OK;
}

int slotled_ios_flash(int pattern, int priority)
{
	u32 in[8] = { 0 };

	if (pattern < 0 || pattern >= SLOTLED_IOS_PATTERNS || priority < 0 || priority > 255)
		return SLOTLED_E_ARG;
	in[0] = (u32)pattern | (u32)priority << 8;
	return stm(0x6001, in, NULL) < 0 ? SLOTLED_E_IOS : SLOTLED_OK;
}

int slotled_ios_flash_raw(const uint32_t in[8], uint32_t out[8])
{
	if (!in)
		return SLOTLED_E_ARG;
	return stm(0x6001, in, out);
}

/* ---- The saved setting ------------------------------------------------- */

/* libogc's, not in conf.h: it changes libogc's copy of SYSCONF. */
extern s32 CONF_Set(const char *name, const void *buffer, u32 length);

static u8 sc[0x4000] ATTRIBUTE_ALIGN(32);
static const char sc_path[] ATTRIBUTE_ALIGN(32) = "/shared2/sys/SYSCONF";

/* Opens SYSCONF and reads all of it into sc[]: the handle, or an error. */
static s32 sysconf_read(u32 mode)
{
	s32 fd = IOS_Open(sc_path, mode);

	if (fd < 0)
		return SLOTLED_E_IOS;
	if (IOS_Read(fd, sc, sizeof sc) != (s32)sizeof sc) {
		IOS_Close(fd);
		return SLOTLED_E_IOS;
	}
	return fd;
}

/* The file on the NAND, not libogc's copy (CONF_Get), which is the one
 * libogc read at start-up. */
int slotled_saved_level(void)
{
	s32 fd = sysconf_read(1);

	if (fd < 0)
		return fd;
	IOS_Close(fd);
	return slotled_sysconf_illum(sc, sizeof sc, -1);
}

/* Reads the file back after closing it, in blocks, and compares it with sc[]. */
static int sysconf_matches(void)
{
	static u8 blk[0x200] ATTRIBUTE_ALIGN(32);
	s32 fd = IOS_Open(sc_path, 1);
	u32 at;

	if (fd < 0)
		return 0;
	for (at = 0; at < sizeof sc; at += sizeof blk)
		if (IOS_Read(fd, blk, sizeof blk) != (s32)sizeof blk || memcmp(blk, sc + at, sizeof blk))
			break;
	IOS_Close(fd);
	return at >= sizeof sc;
}

/* libogc writes its whole start-up copy of SYSCONF back on its next
 * CONF_SaveChanges (WPAD_Shutdown makes one, and WPAD's pairing thread):
 * the new byte goes into that copy too, or the save is undone. */
static void conf_copy(int illum)
{
	u8 idl[2];  /* 2 bytes, as slotled_sysconf_illum takes it */

	if (CONF_GetLength("IPL.IDL") != 2 || CONF_Get("IPL.IDL", idl, 2) != 2 || idl[1] == illum)
		return;
	idl[1] = (u8)illum;
	CONF_Set("IPL.IDL", idl, 2);
}

int slotled_save_level(int illum)
{
	s32 fd;
	int old;

	if (illum < SLOTLED_ILLUM_OFF || illum > SLOTLED_ILLUM_BRIGHT)
		return SLOTLED_E_ARG;
	fd = sysconf_read(3);
	if (fd < 0)
		return fd;
	old = slotled_sysconf_illum(sc, sizeof sc, -1);
	if (old < 0 || memcmp(sc + sizeof sc - 4, "SCed", 4)) {
		IOS_Close(fd);
		return SLOTLED_E_FORMAT;
	}
	if (old != illum) {
		slotled_sysconf_illum(sc, sizeof sc, illum);
		if (IOS_Seek(fd, 0, SEEK_SET) < 0 || IOS_Write(fd, sc, sizeof sc) != (s32)sizeof sc) {
			IOS_Close(fd);
			return SLOTLED_E_IOS;
		}
	}
	IOS_Close(fd);
	if (old != illum && !sysconf_matches())
		return SLOTLED_E_IOS;
	conf_copy(illum);
	return slotled_ios_level(illum);
}

#endif /* SLOTLED_NO_OGC */

/*
 * Copyright (C) 2026 the hbc-reborn authors
 *
 * This software is provided 'as-is', without any express or implied
 * warranty. In no event will the authors be held liable for any damages
 * arising from the use of this software.
 *
 * Permission is granted to anyone to use this software for any purpose,
 * including commercial applications, and to alter it and redistribute it
 * freely, subject to the following restrictions:
 *
 * 1. The origin of this software must not be misrepresented; you must not
 *    claim that you wrote the original software. If you use this software
 *    in a product, an acknowledgment in the product documentation would be
 *    appreciated but is not required.
 * 2. Altered source versions must be plainly marked as such, and must not be
 *    misrepresented as being the original software.
 * 3. This notice may not be removed or altered from any source distribution.
 */
