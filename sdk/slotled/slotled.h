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
 */

#ifndef SLOTLED_H
#define SLOTLED_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define SLOTLED_VERSION "1.1.3"

#define SLOTLED_MAX 255             /* full brightness */
#define SLOTLED_PERIOD_US 4000      /* one modulation period: 250 Hz */
#define SLOTLED_MAX_STEPS 512       /* steps the builders can make */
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
	SLOTLED_E_TOO_LONG = -6     /* more steps than SLOTLED_MAX_STEPS (an effect
	                               built here) or SLOTLED_MAX_PLAY (slotled_play) */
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
 * many times an effect plays, 0 until it is replaced. */

/* Finds the light's pin and sets up the timer. Turns nothing on. */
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
 * activity, call it on each transfer. */
int slotled_flash(int level, uint32_t ms);

/* The level shown now. */
int slotled_get(void);

/* Whether an effect, or a flash, is still running. An effect with count 0
 * runs until it is replaced, so it is always busy. */
int slotled_busy(void);

/* Waits until slotled_busy() is false: never, while a count-0 effect runs. */
void slotled_wait(void);

/* Stops the effect and leaves the light as slotled_init() found it. Call it
 * before the app exits. */
void slotled_shutdown(void);

/* ---- Through IOS (no slotled_init() needed) --------------------------- */

/* The slot illumination level, off/dim/bright: how bright IOS's own flash
 * patterns are. Not saved: the Wii Menu sets the saved one again at boot. */
int slotled_ios_level(int illum);

/* One of IOS's built-in patterns, 0..29. A pattern runs only if its
 * priority (0..255) is higher than the one running. */
int slotled_ios_flash(int pattern, int priority);

/* The raw ioctl (STM 0x6001), for patterns and flags not yet understood:
 * `in` is the 32-byte input buffer, `out` gets the 32-byte output (may be
 * NULL). Returns IOS's result. */
int slotled_ios_flash_raw(const uint32_t in[8], uint32_t out[8]);

/* ---- The saved setting ------------------------------------------------- */

/* The Wii Menu's Slot illumination, 0..2, or an error: read from the file
 * on the NAND. */
int slotled_saved_level(void);

/* Saves it in SYSCONF (and sets the IOS level to match). The Wii Menu
 * uses it from the next boot. Writes the NAND: only on the user's request.
 * It rewrites the file in place, as libogc's CONF_SaveChanges does, so the
 * file keeps its owner and permissions; only that one byte changes. Then it
 * reads the file back and returns SLOTLED_E_IOS if it differs. It changes
 * libogc's copy of SYSCONF too (CONF_Get), so libogc's own later writes
 * (WPAD_Shutdown's) keep the new value. */
int slotled_save_level(int illum);

/* ---- Plain C (also on a PC) -------------------------------------------- */

/* The level an effect shows `ms` into it; `*done` (may be NULL) is set
 * once a finite effect has ended. `start` is the level it fades from at
 * first. */
int slotled_effect_level(const slotled_effect *effect, uint64_t ms, int start, int *done);

/* The on-time, in microseconds, for a level in one SLOTLED_PERIOD_US. */
uint32_t slotled_duty_us(int level);

/* Builders: fill `steps` (room for `max`) and return how many, or an
 * error. The direct calls above use these, with the same limits. */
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
