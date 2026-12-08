/* wiispk: clean sound on the Wii Remote's speaker, for libogc programs.
 * README.md has a quick start and the design notes; examples/minimal is a
 * whole app.
 *
 *     WPAD_Init();
 *     wiispk_init();                                         // after WPAD_Init
 *     s16 *pcm = wiispk_load_wav("sd:/beep.wav", 10, &n);    // 6 kHz mono
 *     wiispk_play(0, pcm, n, WIISPK_ADPCM);
 *     while (running) {
 *         WPAD_ScanPads();
 *         wiispk_update();                                   // once a frame
 *         ...
 *     }
 *     wiispk_shutdown();                                     // before exit
 *     free(pcm);
 *
 * Sounds are mono signed 16-bit at WIISPK_ADPCM_RATE (6000 Hz) for
 * WIISPK_ADPCM, the format to use, or WIISPK_PCM_RATE (3000 Hz) for
 * WIISPK_PCM, which is there to compare with. wiispk_play reads the samples
 * while the sound plays: keep them until wiispk_busy() is false.
 *
 * Playing needs wiiuse's per-remote handles, which libogc does not export;
 * wiispk.c finds them by reading WPAD_Rumble's code. Without them
 * wiispk_init and wiispk_play return -1, the other speaker calls do nothing,
 * and the WAV and resampling calls still work.
 *
 * zlib licence: see the end of wiispk.c.
 */

#ifndef WIISPK_H
#define WIISPK_H

#include <gctypes.h>

#ifdef __cplusplus
extern "C" {
#endif

#define WIISPK_VERSION "1.2.0"

#define WIISPK_ADPCM 0x00       /* 4-bit Yamaha ADPCM, 6 kHz: the clean one */
#define WIISPK_PCM 0x40         /* signed 8-bit PCM, 3 kHz */
#define WIISPK_ADPCM_RATE 6000
#define WIISPK_PCM_RATE 3000
#define WIISPK_VOLUME_DEFAULT 0x40

/* Remotes (chan) are 0 to 3; a call given another number does nothing, or
 * returns -1, false or NULL. */

/* Call after WPAD_Init. Finds the remote handles: 0, or -1 if they are not
 * there yet (before WPAD_Init) or this libogc's layout is unknown. Calls
 * that need them look again until they are found. */
int wiispk_init(void);

/* Reads a PCM WAV file (8, 16, 24 or 32-bit integer, or 32-bit float; any
 * rate from 1000 Hz; mono or more channels, which are mixed), keeping at
 * most max_s seconds, as 6 kHz mono scaled so its peak is about three
 * quarters of full scale. Returns a malloc'd buffer (free it) and its
 * sample count, or NULL with errno set: EINVAL for a file it cannot read or
 * max_s <= 0, ENOMEM, or fopen's error. Slow for a long file: call it from
 * a thread. */
s16 *wiispk_load_wav(const char *path, int max_s, u32 *out_count);
/* Resamples mono signed 16-bit audio from in_rate to out_rate with a
 * windowed-sinc low-pass. Returns a malloc'd buffer (free it), or NULL with
 * errno EINVAL (a rate <= 0) or ENOMEM. */
s16 *wiispk_resample(const s16 *in, u32 count, int in_rate, int out_rate, u32 *out_count);

/* The speaker's volume byte, 0 to 127 (WIISPK_VOLUME_DEFAULT, 0x40, is the
 * Wii's usual level); applied from the next wiispk_play. */
void wiispk_set_volume(int chan, int volume);
/* Plays a sound on a connected remote, starting its speaker if needed;
 * format is WIISPK_ADPCM or WIISPK_PCM. Replaces whatever that remote was
 * playing. 0, or -1 (no samples, no such remote, no handles). */
int wiispk_play(int chan, const s16 *samples, u32 count, int format);
/* Moves each speaker's start-up on and drops remotes that went away; call
 * once a frame. The sound itself is sent from a timer, which runs while
 * any remote plays and stops itself when none does. */
void wiispk_update(void);
/* Whether a sound is starting or playing. */
bool wiispk_busy(int chan);
/* Stops the sound; the speaker stays on for the next one. */
void wiispk_stop(int chan);
/* Turns a remote's speaker off (or hands it back to libogc, set up as it
 * was, if libogc's speaker was on first). */
void wiispk_off(int chan);
/* Turns every speaker off and stops the timer; before exit. */
void wiispk_shutdown(void);

typedef struct {
	u32 sent;               /* reports sent */
	u32 skipped;            /* blocks skipped: the controller was full or the send failed */
	u32 wrapped;            /* timer ticks where lwbt's buffer count had wrapped */
	u32 gap_max_us;         /* longest time between two timer ticks */
	u16 free_min, free_max; /* the controller's free ACL buffers seen */
	bool sniff;             /* the link was put in sniff mode */
} wiispk_stats;

/* Counters for one remote since the program started (zeros for a bad chan);
 * HBC's agent reports them in its remote diagnostics. */
void wiispk_get_stats(int chan, wiispk_stats *out);

/* wiiuse's handle for a connected remote, or NULL: useful for LEDs and IR
 * settings libogc's WPAD calls do not reach. */
struct wiimote_t;
struct wiimote_t *wiispk_wiimote(int chan);

#ifdef __cplusplus
}
#endif

#endif
