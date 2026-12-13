/* slotled.h - the Wii's blue disc-slot light, for libogc programs. zlib
 * licence (the end of slotled.c).
 *
 * Three ways to drive it: directly (the PowerPC switches the light's pin
 * from a timer: 256 levels and effects), through IOS (its off/dim/bright
 * level and its flash patterns), and the Wii Menu's saved setting.
 * README.md has a quick start and the reference; examples/minimal is a
 * whole app.
 *
 * No AHBPROT needed: the direct way is the main one, not an extra for apps
 * with <ahb_access/>. It switches the pin through the GPIO bank the PowerPC
 * always reaches (0x0d0000c0), and it, the IOS level and the saved level
 * worked on the dev Wii with AHBPROT closed (README: What needs AHBPROT).
 *
 * Read it top-down: the direct calls in an app's order (init, an effect,
 * a flash over it, what is shown, shutdown), then IOS, the saved setting,
 * and the plain-C parts that also build on a PC (-DSLOTLED_NO_OGC).
 *
 * Threads: the direct calls switch interrupts off around what they change,
 * so any thread may make them (not an interrupt handler). The IOS and
 * saved-setting calls share static buffers: one thread at a time. The
 * plain-C parts keep no state.
 */

#ifndef SLOTLED_H
#define SLOTLED_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define SLOTLED_VERSION "1.2.0"

#define SLOTLED_MAX 255             /* full brightness; levels are 0..255 */
#define SLOTLED_PERIOD_US 4000      /* one modulation period, in microseconds: 250 Hz */
#define SLOTLED_MAX_STEPS 512       /* steps the direct effects can build */
#define SLOTLED_MAX_PLAY 4096       /* steps slotled_play takes */

/* Slot illumination, for the IOS level and the saved setting. */
enum {
	SLOTLED_ILLUM_OFF = 0,
	SLOTLED_ILLUM_DIM = 1,
	SLOTLED_ILLUM_BRIGHT = 2
};

#define SLOTLED_IOS_PATTERNS 30     /* IOS's built-in flash patterns: 0..29 */

enum {
	SLOTLED_OK = 0,
	SLOTLED_E_NO_PIN = -1,      /* the PowerPC cannot reach the light's pin */
	SLOTLED_E_ARG = -2,         /* a level, time or pattern out of range */
	SLOTLED_E_NOT_INIT = -3,    /* slotled_init() was not called or failed */
	SLOTLED_E_IOS = -4,         /* IOS refused (the IOS error is not kept) */
	SLOTLED_E_FORMAT = -5,      /* SYSCONF is not as the Wii makes it */
	SLOTLED_E_TOO_LONG = -6,    /* more steps than SLOTLED_MAX_STEPS (an effect
	                               built here) or SLOTLED_MAX_PLAY (slotled_play) */
	SLOTLED_E_NO_ALARM = -7     /* slotled_init: no system alarm free for the timer */
};

/* One step: go to `level` and stay for `ms` (at most 65535). With `fade`,
 * the level moves there evenly over the `ms` instead of jumping. */
typedef struct {
	uint8_t level;
	uint8_t fade;
	uint16_t ms;
} slotled_step;

/* Steps played in order, `repeat` times (0: until replaced). When it ends
 * the light holds the last step's level. */
typedef struct {
	const slotled_step *steps;
	uint32_t count;
	uint32_t repeat;
} slotled_effect;

/* ---- Directly ---------------------------------------------------------
 *
 * Every call returns at once (except slotled_wait); the effect runs from a
 * timer interrupt, with no thread. A new effect replaces the one running;
 * a call that fails leaves it running. Steps last whole 4 ms periods: a
 * step shorter than that may not show. Levels are perceived brightness:
 * the on-time is the level squared, so 128 looks about half of 255. A time
 * that would make a step over 65535 ms is SLOTLED_E_ARG. `count` is how
 * many times an effect plays, 0 until it is replaced. The effect calls
 * return SLOTLED_OK, SLOTLED_E_ARG, SLOTLED_E_TOO_LONG (slotled_morse's
 * text, slotled_play) or SLOTLED_E_NOT_INIT. */

/* Finds the light's pin and makes the timer's two alarms. Turns nothing
 * on. SLOTLED_OK (also when it was already done), SLOTLED_E_NO_PIN (the
 * pin is not an output of the PowerPC's GPIO bank) or SLOTLED_E_NO_ALARM. */
int slotled_init(void);

/* Steady at a level, 0..255. */
int slotled_set(int level);

/* On and off at `level`: `on_ms` (1..65535), then `off_ms` (0..65535). */
int slotled_blink(int level, uint32_t on_ms, uint32_t off_ms, uint32_t count);

/* Breathing: from `lo` up to `hi` and back down, once every `period_ms`
 * (2..131070). */
int slotled_pulse(int lo, int hi, uint32_t period_ms, uint32_t count);

/* Two quick beats, then rest, once every `period_ms` (600..66135). */
int slotled_heartbeat(int level, uint32_t period_ms, uint32_t count);

/* `text` in Morse code at `level`, `unit_ms` a dot (1..9362; WPM = 1200 /
 * unit_ms). Letters, digits and .,?'!/()&:;=+-_"$@ ; other characters are
 * a word gap. Returns the characters sent, or an error. */
int slotled_morse(const char *text, int level, uint32_t unit_ms, uint32_t count);

/* Plays your steps (at most SLOTLED_MAX_PLAY). They are read while it
 * plays: keep them until slotled_busy() is false or another effect
 * replaces them. */
int slotled_play(const slotled_effect *effect);

/* `level` for `ms` over whatever is running, which carries on beneath it
 * (its time keeps going). Call it again to extend it: for disc or network
 * activity, call it on each transfer. A flash takes the new level at once;
 * a shorter one does not cut a longer one short. */
int slotled_flash(int level, uint32_t ms);

/* The level shown now, 0..255 (0 before slotled_init). */
int slotled_get(void);

/* 1 while an effect, or a flash, is still running, else 0 (also before
 * slotled_init). An effect with count 0 runs until it is replaced, so it is
 * always busy. */
int slotled_busy(void);

/* Waits until slotled_busy() is false, sleeping 4 ms at a time: never
 * returns while a count-0 effect runs. */
void slotled_wait(void);

/* Stops the effect, leaves the light as slotled_init() found it and frees
 * the alarms. Call it before the app exits; slotled_init() works again. */
void slotled_shutdown(void);

/* ---- Through IOS (no slotled_init() needed) --------------------------- */

/* The slot illumination level, SLOTLED_ILLUM_OFF/DIM/BRIGHT: how bright
 * IOS's own flash patterns are. Not saved: the Wii Menu sets the saved one
 * again at boot. SLOTLED_OK, SLOTLED_E_ARG or SLOTLED_E_IOS. */
int slotled_ios_level(int illum);

/* One of IOS's built-in patterns, 0..29. A pattern runs only if its
 * priority (0..255) is higher than the one running. SLOTLED_OK,
 * SLOTLED_E_ARG or SLOTLED_E_IOS. */
int slotled_ios_flash(int pattern, int priority);

/* The raw ioctl (STM 0x6001), for patterns and flags not yet understood:
 * `in` is the 32-byte input buffer, `out` gets the 32-byte output (may be
 * NULL). Returns IOS's result as it is (negative: an IOS error), or
 * SLOTLED_E_ARG for a NULL `in`. */
int slotled_ios_flash_raw(const uint32_t in[8], uint32_t out[8]);

/* ---- The saved setting ------------------------------------------------- */

/* The Wii Menu's Slot illumination, 0..2, read from the file on the NAND,
 * or SLOTLED_E_IOS (unreadable) or SLOTLED_E_FORMAT. */
int slotled_saved_level(void);

/* Saves it in SYSCONF (and sets the IOS level to match). The Wii Menu
 * uses it from the next boot. Writes the NAND: only on the user's request.
 * It rewrites the file in place, as libogc's CONF_SaveChanges does, so the
 * file keeps its owner and permissions; only that one byte changes. Then it
 * reads the file back and returns SLOTLED_E_IOS if it differs. It changes
 * libogc's copy of SYSCONF too (CONF_Get), so libogc's own later writes
 * (WPAD_Shutdown's) keep the new value. SLOTLED_OK, SLOTLED_E_ARG,
 * SLOTLED_E_FORMAT (nothing written) or SLOTLED_E_IOS (the file could not
 * be read, written or read back, or, after a good save, the IOS level was
 * not set). */
int slotled_save_level(int illum);

/* ---- Plain C (also on a PC) -------------------------------------------- */

/* The level an effect shows `ms` into it; `*done` (may be NULL) is set
 * once a finite effect has ended. `start` is the level it fades from at
 * first, and what an empty effect (or NULL) shows. */
int slotled_effect_level(const slotled_effect *effect, uint64_t ms, int start, int *done);

/* The on-time, in microseconds, for a level in one SLOTLED_PERIOD_US: 0 for
 * 0 or less, at least 20, and the whole period from 255 or within 100 of
 * it. */
uint32_t slotled_duty_us(int level);

/* Builders: fill `steps` (room for `max`) and return how many, or
 * SLOTLED_E_ARG or SLOTLED_E_TOO_LONG. The direct calls above use these,
 * with the same limits. slotled_build_morse sets *chars (may be NULL) to
 * the characters it took, as slotled_morse returns. */
int slotled_build_blink(slotled_step *steps, size_t max, int level, uint32_t on_ms, uint32_t off_ms);
int slotled_build_pulse(slotled_step *steps, size_t max, int lo, int hi, uint32_t period_ms);
int slotled_build_heartbeat(slotled_step *steps, size_t max, int level, uint32_t period_ms);
int slotled_build_morse(slotled_step *steps, size_t max, const char *text, int level,
                        uint32_t unit_ms, int *chars);

/* Finds IPL.IDL in a SYSCONF image and reads or sets its Slot illumination
 * byte, in place. Returns the old value (0..2), or SLOTLED_E_FORMAT, also
 * when IPL.IDL is not 2 bytes (the Wii Menu reads no other size). */
int slotled_sysconf_illum(uint8_t *sysconf, size_t size, int set);

#ifdef __cplusplus
}
#endif

#endif
