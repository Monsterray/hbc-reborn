# wiispk: clean sound on the Wii Remote's speaker

wiispk plays sound on a Wii Remote's speaker without the stutter and noise
of libogc's `WPAD_SendStreamData`, and loads any PCM WAV file as the 6 kHz
mono sound the speaker plays. It is the speaker driver HBC's HOME menu uses,
as two files that need only libogc (libwiiuse, libbte). Since HBC 1.8.0.
Version 1.2.2 (`WIISPK_VERSION`); the history is in [Versions](#versions).

zlib licence: use it in anything, including closed apps (see
[Licence](#licence)).

## Quick start

Build the library (`make -C sdk/wiispk`), then link it before libogc's:

```make
CFLAGS  += -I<hbc-reborn>/sdk/wiispk
LDFLAGS += -L<hbc-reborn>/sdk/wiispk
LIBS     = -lwiispk -lfat -lwiiuse -lbte -logc -lm
```

Or copy `wiispk.h` and `wiispk.c` into your project. `-lfat` is only for
`fatInitDefault()`, which `sd:/` paths need.

```c
#include <stdlib.h>
#include <fat.h>
#include <gccore.h>
#include <wiiuse/wpad.h>
#include "wiispk.h"

// sd:/beep.wav on remote 1's speaker each time A is pressed, until HOME.
void beep_on_a(void)
{
    u32 n = 0;
    s16 *sound;

    WPAD_Init();                          // first: wiispk finds wiiuse's remotes
    wiispk_init();                        // -1: no remotes found (see Limits)
    fatInitDefault();                     // for sd:/
    sound = wiispk_load_wav("sd:/beep.wav", 10, &n);   // any PCM WAV, to 6 kHz mono

    for (;;) {
        u32 down;

        WPAD_ScanPads();
        down = WPAD_ButtonsDown(0);
        if (down & WPAD_BUTTON_HOME)
            break;
        if ((down & WPAD_BUTTON_A) && sound)
            wiispk_play(0, sound, n, WIISPK_ADPCM);   // -1: remote 1 is not connected
        wiispk_update();                  // once a frame
        VIDEO_WaitVSync();
    }
    wiispk_shutdown();                    // before exiting: the timer stops reading sound
    free(sound);
}
```

[`examples/minimal`](examples/minimal/main.c) is that as a whole app
(`make -C sdk/wiispk/examples/minimal`): it plays `sd:/wiispk.wav`, or a
tone when there is none, each time A is pressed on remote 1.

- **Samples:** mono signed 16-bit at 6 kHz (`WIISPK_ADPCM_RATE`). The
  timer reads them while the sound plays: keep the buffer until
  `wiispk_busy()` returns false.
- **Converting:** `wiispk_load_wav()` reads a WAV file, resamples it and
  sets its level. `wiispk_resample()` converts audio already in memory.
- **Volume:** `wiispk_set_volume(chan, 0..127)` takes effect from the next
  sound. 0x40 is the Wii's usual level.
- **PCM:** `WIISPK_PCM`, 8-bit at 3 kHz, is there for comparison. ADPCM at
  6 kHz measures about 7 dB cleaner on a real remote.

## Reference

In `wiispk.h`'s order. Remotes are numbered 0 to 3 (`chan`); given another
number a call does nothing, or returns -1, false or NULL. Make the speaker
calls from one thread, the one that calls `WPAD_ScanPads`, never from an
interrupt; the sound goes out from an alarm interrupt every 6.67 ms. The
WAV and resampling calls keep no state and work from any thread.

| Name | What it does |
| --- | --- |
| `int wiispk_init(void)` | Call after `WPAD_Init`. Finds wiiuse's per-remote handles: 0, or -1 if they are not there yet (before `WPAD_Init`) or this libogc's layout is unknown. Calls that need them look again until they are found. Without them `wiispk_play` returns -1 and the other speaker calls do nothing; the WAV and resampling calls still work. |
| `s16 *wiispk_load_wav(path, max_s, &out_count)` | Reads a PCM WAV file (8, 16, 24 or 32-bit integer, or 32-bit float; plain or `WAVE_FORMAT_EXTENSIBLE`; any rate from 1000 Hz; mono or more channels, which are mixed), keeping at most `max_s` seconds. Returns 6 kHz mono scaled so its peak is about three quarters of full scale, as a malloc'd buffer (free it), or NULL with `errno`: `EINVAL` for a file it cannot read, `max_s <= 0` or a NULL argument, `ENOMEM`, or `fopen`'s error. Slow for a long file: call it from a thread. |
| `s16 *wiispk_resample(in, count, in_rate, out_rate, &out_count)` | Resamples mono signed 16-bit audio with a windowed-sinc low-pass. Returns a malloc'd buffer (free it), or NULL with `errno` `EINVAL` (a rate <= 0, a NULL `out_count`, or `in` NULL with `count` > 0) or `ENOMEM`. |
| `void wiispk_set_volume(chan, volume)` | The speaker's volume byte, 0 to 127, applied from the next `wiispk_play`. `WIISPK_VOLUME_DEFAULT` is 0x40. |
| `int wiispk_play(chan, samples, count, format)` | Plays a sound on a connected remote, starting its speaker if needed; it starts from `wiispk_update` once the set-up is acknowledged. Replaces whatever that remote was playing. `format` is `WIISPK_ADPCM` (0x00, 4-bit Yamaha ADPCM, 6 kHz, the clean one) or `WIISPK_PCM` (0x40, signed 8-bit, 3 kHz); any other value is ADPCM. Keep `samples` until `wiispk_busy(chan)` is false. 0, or -1 (no samples, no such remote, no handles). |
| `void wiispk_update(void)` | Moves each speaker's start-up on and drops remotes that went away. Call once a frame. |
| `bool wiispk_busy(chan)` | Whether a sound is starting or playing. |
| `void wiispk_stop(chan)` | Stops the sound. The speaker stays on for the next one. |
| `void wiispk_off(chan)` | Turns one remote's speaker off, or hands it back to libogc set up as it was if libogc's speaker was on first. |
| `void wiispk_shutdown(void)` | Turns every speaker off and frees the timer's alarm. Call before exiting; `wiispk_play` works again afterwards. |
| `void wiispk_get_stats(chan, wiispk_stats *out)` | Counters since the program started (zeros for a bad `chan`; nothing for a NULL `out`): `sent` (reports sent), `skipped` (blocks skipped because the controller was full or the send failed), `wrapped` (timer ticks where lwbt's buffer count had wrapped), `gap_max_us` (longest time between two timer ticks), `free_min` and `free_max` (the controller's free ACL buffers seen), and `sniff` (the link was put in sniff mode). |
| `struct wiimote_t *wiispk_wiimote(chan)` | wiiuse's handle for a connected remote, or NULL. Useful for LEDs and IR settings libogc's WPAD calls do not reach. |

Constants: `WIISPK_VERSION` (this library's version, a string),
`WIISPK_ADPCM` 0x00 and `WIISPK_PCM` 0x40 (the formats),
`WIISPK_ADPCM_RATE` 6000 and `WIISPK_PCM_RATE` 3000 (Hz),
`WIISPK_VOLUME_DEFAULT` 0x40.

**Files and tests:** `wiispk.h` and `wiispk.c`; `Makefile` builds
`libwiispk.a`. HBC's agent library (`sdk/hbc_agent`) already contains
wiispk: an app that links `-lhbcagent` does not link `-lwiispk` too.
[`tests/host/test_wiispk.py`](../../tests/host/test_wiispk.py) checks the
WAV reader, the resampler, the encoder against its own model of the
speaker's decoder, the timer's reports to a fake remote, the alarm's life
(none free, freed by `wiispk_shutdown`) and NULL arguments, on the PC.

### What it changes on the Wii

| Part | What changes | How long it lasts |
| --- | --- | --- |
| The remote's Bluetooth link | Put in sniff mode with a 5 ms interval. | Stays on once set, as it does on the Wii itself. |
| The remote's speaker | Switched on, set up and fed sound. | Until `wiispk_off()` or `wiispk_shutdown()`. |
| A timer | A 6.67 ms timer (one system alarm) sends the speaker reports. | While any remote plays: it stops itself when none does, and `wiispk_play` starts it again. `wiispk_shutdown` frees the alarm. |

It writes no files, uses no network, and installs nothing.

## Design notes

### Why libogc's streaming sounds bad, and what this does instead

| libogc | wiispk |
| --- | --- |
| The remote's Bluetooth link is left in active mode (about 100 reports a second). The speaker needs 150 a second, so reports are late or lost and every held note is chopped. | Puts the link in sniff mode with a 5 ms interval, as the Wii's own software does. |
| Each 20-byte chunk is queued as a command that waits for an acknowledgement. Speaker reports are never acknowledged, so the queue stalls: no LEDs, no rumble, no extension handshake. | Sends raw 0x18 reports from its own 6.67 ms timer, outside the command queue, each with the remote's rumble bit. |
| The whole sound is encoded in advance. One lost report leaves the speaker's ADPCM decoder at a different step size from the encoder, and the rest of the sound turns to noise. | Encodes each report just before sending it. If the Bluetooth controller already holds more than 3 packets, or the send fails, the block is skipped and the encoder keeps (or goes back to) the state the decoder has, so the two stay in step and the listener hears a 6.67 ms gap. |
| Set-up writes 0x08 to 0xa20001 and sends "play" at once. | Writes 0x80, then sends "play" only after the rest of the set-up is acknowledged. |

**Rates:** both formats play at 12,000,000 / rate samples a second. Value 0x07d0
is 6 kHz for ADPCM; recordings put ADPCM an octave high when paced for 3 kHz.

**Encoder:** it models the speaker's shift-and-add Yamaha ADPCM decoder, and for
each sample chooses the magnitude whose result lands closest to the input. The
speaker decodes whole bytes, so a block with an odd number of samples ends on a
nibble the encoder fills (with the last sample again) and counts.

**Encoder state across sounds:** a fresh set-up starts the speaker's decoder
from rest, and the encoder with it; after that the state carries on from sound
to sound, as the decoder's does.

**Measured on a real remote:** notes on pitch to within 1 Hz. On a held tone,
the worst dip is 0.9 dB with wiispk against 30 dB with libogc. ADPCM carries
22 dB more tone than everything else; PCM carries 15 dB.

### Limits

- It finds wiiuse's per-remote handles by reading `WPAD_Rumble`'s code. If a
  future libogc changes that code, `wiispk_init()` returns -1 and nothing plays.
- It reads lwbt's count of free controller buffers at `hci_dev + 10`, which
  depends on that struct's layout.
- Sniff mode stays on once set, as it does on the Wii itself.
- Sounds are mono signed 16-bit. Keep the samples until `wiispk_busy()` says
  the sound is done.
- With no system alarm free when a sound starts, that sound is dropped
  (`wiispk_busy` turns false); the next `wiispk_play` tries again.

## Versions

| Version | HBC | Changes |
| --- | --- | --- |
| 1.2.2 | 1.16.13 | A sound with no alarm free is dropped instead of leaving the timer marked on, which stopped every later sound; `wiispk_shutdown` frees the alarm; NULL arguments to `wiispk_load_wav`, `wiispk_resample` and `wiispk_get_stats` are refused; the header says each call's thread, units and lifetimes |
| 1.2.0, 1.2.1 | 1.16.5 | This README, `examples/minimal`, the timer's alarm made where it starts |
| 1.1.x | 1.16.5 | Keeps the decoder in step after odd blocks and failed sends; refuses WAV files it cannot read |
| none | 1.8.0 to 1.16.4 | The speaker driver inside HBC, without a version |

## Licence

zlib: use it in anything, including closed apps. Don't claim you wrote the
original, mark changed copies as changed, and keep the licence notice at the
end of `wiispk.c`. Credit in your app's documentation is welcome but not
required. The other SDKs and their licences are listed in the
[SDK catalog](../README.md).
