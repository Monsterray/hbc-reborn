# slotled: the Wii's disc-slot light for homebrew

slotled drives the Wii's blue disc-slot light every way the Wii allows:

- **Directly:** the PowerPC switches the light's pin from a timer
  interrupt, with no thread: 256 levels of brightness, blink, pulse,
  heartbeat, Morse code, your own steps, and short flashes over any of them
  for disc or network activity.
- **Through IOS:** its off/dim/bright level and its built-in flash
  patterns, the kind the Wii uses for new mail.
- **The saved setting:** the Wii Menu's *Slot illumination*, read and
  written.

It needs only libogc. zlib licence (not GPL): use it in anything,
including closed apps. Only `slotled_save_level` writes anything (one
byte of SYSCONF, [below](#what-it-changes-on-the-wii)). Part of
hbc-reborn since HBC 1.14.28; HBC itself does not use it.
Version 1.2.0 (`SLOTLED_VERSION`); the history is in [Versions](#versions).

## Quick start

Build the library (`make -C sdk/slotled`), then link it before libogc:

```make
CFLAGS  += -I<hbc-reborn>/sdk/slotled
LDFLAGS += -L<hbc-reborn>/sdk/slotled
LIBS     = -lslotled -logc
```

Or copy `slotled.c` and `slotled.h` into your project.

```c
#include <stdbool.h>
#include "slotled.h"

bool read_a_block(void);               // your app's: true when it read one

// The light breathes while the app reads, with a blink on each block.
void read_with_light(int blocks)
{
    if (slotled_init() == SLOTLED_OK)  // else the app goes on without the light
        slotled_pulse(0, 255, 2000, 0);    // breathe every 2 s until replaced

    while (blocks-- > 0)
        if (read_a_block())
            slotled_flash(255, 40);    // a blink over the pulse, for activity

    slotled_shutdown();                // before exit: the light as it was found
}
```

The other calls after a failed `slotled_init` return `SLOTLED_E_NOT_INIT`
and change nothing, so the app need not check each one.

[`examples/minimal`](examples/minimal/main.c) is that as a whole app with
a text console (`make -C sdk/slotled/examples/minimal`; it links the
library with the lines above, plus libwiiuse for the Wii Remote).

### What needs AHBPROT

Nothing: no `<ahb_access/>` in `meta.xml` is needed. The direct way is the
main one, not an extra for apps with AHBPROT, and slotled touches no
`0x0d8xxxxx` register.

| Feature | With AHBPROT | Without |
| --- | --- | --- |
| Directly (`slotled_init`, effects, flashes) | Works | Works (dev Wii, 2026-11-05, [RESEARCH.md](RESEARCH.md) item 1) |
| IOS level, saved level read | Works | Works (the same run) |
| IOS patterns, `slotled_save_level` | Work | Not yet run without AHBPROT; neither uses a register |

## Reference

In `slotled.h`'s order. Calls return 0 or more on success and a negative
`SLOTLED_E_*` code on failure:

| Code | Meaning |
| --- | --- |
| `E_NO_PIN` (-1) | The PowerPC cannot reach the light's pin. |
| `E_ARG` (-2) | A level, time or pattern out of range. |
| `E_NOT_INIT` (-3) | `slotled_init()` was not called or failed. |
| `E_IOS` (-4) | IOS refused; its error is not kept. |
| `E_FORMAT` (-5) | SYSCONF is not as the Wii makes it. |
| `E_TOO_LONG` (-6) | More steps than `SLOTLED_MAX_STEPS` (512, an effect built here) or `SLOTLED_MAX_PLAY` (4096, `slotled_play`). |
| `E_NO_ALARM` (-7) | `slotled_init()`: no system alarm free for the timer (up to 1.1.3 this was `E_NO_PIN`). |

Threads: the direct calls switch interrupts off around what they change,
so any thread may make them (not an interrupt handler). The IOS and
saved-setting calls share static buffers: one thread at a time.

### Directly

The PowerPC switches the light's pin itself (Hollywood GPIO 5). Every call
returns at once, except `slotled_wait`. A new effect replaces the one
running, and a call that fails leaves it running. `count` is how many times
an effect plays; 0 plays it until it is replaced.

| Name | What it does |
| --- | --- |
| `slotled_init()` | Finds the light's pin and makes the timer's two alarms. Turns nothing on. `E_NO_PIN` if the pin is not an output of the PowerPC's GPIO bank, `E_NO_ALARM`; `SLOTLED_OK` again when already done. |
| `slotled_set(level)` | Steady at a level, 0..255. |
| `slotled_blink(level, on_ms, off_ms, count)` | On and off at `level`: `on_ms` (1..65535), then `off_ms` (0..65535). |
| `slotled_pulse(lo, hi, period_ms, count)` | Breathing: from `lo` up to `hi` and back down, once every `period_ms` (2..131070). |
| `slotled_heartbeat(level, period_ms, count)` | Two quick beats, then rest, once every `period_ms` (600..66135). |
| `slotled_morse(text, level, unit_ms, count)` | Text in Morse code, `unit_ms` a dot (1..9362; WPM = 1200 / `unit_ms`). Letters, digits and `.,?'!/()&:;=+-_"$@`; other characters are a word gap. Returns the characters sent. |
| `slotled_play(&effect)` | Plays your own steps (at most `SLOTLED_MAX_PLAY`, 4096). They are read while it plays: keep them until `slotled_busy()` is false or another effect replaces them. |
| `slotled_flash(level, ms)` | `level` for `ms` over whatever is running, which carries on beneath it (its time keeps going). Call it again to extend it: for disc or network activity, call it on each transfer. The new level shows at once; a shorter flash does not cut a longer one short. |
| `slotled_get()` | The level shown now, 0..255 (0 before `slotled_init`). |
| `slotled_busy()` | 1 while an effect or a flash is still running, else 0. An effect with count 0 is always busy. |
| `slotled_wait()` | Waits, 4 ms at a time, until `slotled_busy()` is false: never, while a count-0 effect runs. |
| `slotled_shutdown()` | Stops the effect, leaves the light as `slotled_init()` found it and frees the alarms. Call it before the app exits; `slotled_init()` works again afterwards. |

A step is `slotled_step { level, fade, ms }`: go to `level` and stay for
`ms` (at most 65535). With `fade`, the level moves there evenly over the
`ms` instead of jumping. A `slotled_effect { steps, count, repeat }` plays
its steps in order, `repeat` times (0: until replaced), and holds the last
step's level when it ends. A time that would make a step over 65535 ms is
`SLOTLED_E_ARG`.

- **Levels** are perceived brightness. The on-time is the level squared,
  so 128 looks about half as bright as 255.
- **Steps** last whole 4 ms periods; a step shorter than that may not show.
- **Cost:** while the level is between off and full, the timer takes two
  short interrupts every 4 ms (0.03% of the CPU, measured). A steady off
  or full costs nothing: the timer stops until the next change.

### Through IOS

`/dev/stm/immediate`. These calls need no `slotled_init()`.

| Name | What it does |
| --- | --- |
| `slotled_ios_level(SLOTLED_ILLUM_OFF / DIM / BRIGHT)` | The slot illumination level: how bright IOS's own patterns are. It does not light anything by itself, and is not saved. |
| `slotled_ios_flash(pattern, priority)` | One of IOS's 30 built-in patterns (0..29, `SLOTLED_IOS_PATTERNS`). A pattern runs only if its priority (0..255) is higher than the one running. |
| `slotled_ios_flash_raw(in, out)` | The raw ioctl (STM 0x6001), for flags and the user pattern format, which are not documented yet. `in` is 32 bytes, `out` gets 32 bytes (may be NULL). Returns IOS's result as it is (negative: an IOS error), or `E_ARG` for a NULL `in`. |

IOS runs a pattern on the Wii's ARM processor, not in your app. The direct
calls and IOS drive the same pin; while a direct effect runs, it wins. What
each pattern looks like is in [RESEARCH.md](RESEARCH.md).

### The saved setting

The Wii Menu's *Slot illumination* (`IPL.IDL` in SYSCONF).

| Name | What it does |
| --- | --- |
| `slotled_saved_level()` | 0..2, read from the file on the NAND; `E_IOS` if it cannot be read, `E_FORMAT`. |
| `slotled_save_level(illum)` | Writes it to SYSCONF and sets the IOS level to match; the Wii Menu uses it from the next boot. Only that one byte changes, and the file keeps its owner and permissions. It reads the file back and returns `SLOTLED_E_IOS` if it differs. `E_FORMAT`: nothing written. `E_IOS` also when the file cannot be read or written, or the IOS level fails after a good save. This writes the NAND, so call it only when the user asks. |

### Plain C (also on a PC)

These build with `-DSLOTLED_NO_OGC`, for tools and tests.

| Name | What it does |
| --- | --- |
| `slotled_effect_level(&effect, ms, start, &done)` | The level an effect shows `ms` into it. `*done` (may be NULL) is set once a finite effect has ended. `start` is the level it fades from at first. |
| `slotled_duty_us(level)` | The on-time, in microseconds, for a level in one `SLOTLED_PERIOD_US` (4000). |
| `slotled_build_blink`, `_pulse`, `_heartbeat`, `_morse` | Fill a `slotled_step` array (room for `max`) and return how many steps, or `E_ARG` or `E_TOO_LONG`. The direct calls use these, with the same limits. `_morse` sets `*chars` (may be NULL) to the characters it took. |
| `slotled_sysconf_illum(sysconf, size, set)` | Finds IPL.IDL in a SYSCONF image and reads or sets its Slot illumination byte, in place. Returns the old value (0..2), or `SLOTLED_E_FORMAT`. |

### What it changes on the Wii

| Way | What changes | How long it lasts | Risk |
| --- | --- | --- | --- |
| **Directly** (`slotled_init`, `set`, `blink`, `pulse` and the rest) | Only the light, by switching its pin. Nothing is written anywhere. | While your app runs. `slotled_shutdown()` puts the light back as it was. If the app crashes or skips `slotled_shutdown()`, the light stays as it was last left until the next app, HBC or a reboot changes it. | None to the Wii. |
| **IOS level** (`slotled_ios_level`) | IOS's slot illumination setting in memory: how bright IOS's own patterns, such as the new-mail glow, are. | Until the Wii restarts or returns to the Wii Menu, which sets the saved value again. Nothing is written. | None. |
| **IOS patterns** (`slotled_ios_flash`, `_raw`) | IOS itself starts flashing the light. | Until the pattern ends (most end within a few seconds) or a higher-priority one replaces it. Whether it outlives your app is not yet known ([RESEARCH.md](RESEARCH.md), item 4). Nothing is written. | None known. `_raw` sends any bytes to IOS; use it only for research. |
| **Read the setting** (`slotled_saved_level`) | Nothing. It reads SYSCONF. | — | None. |
| **Save the setting** (`slotled_save_level`) | One byte of the Wii's settings file, `/shared2/sys/SYSCONF` on the NAND: the same byte as **Wii Settings → Slot illumination**. | For good, until it is changed again here or in Wii Settings. | The same as any settings write: a power cut during the write could damage SYSCONF. The library writes only when the value differs. Call it only when the user asks. |
| **Plain C** (`slotled_effect_level`, `slotled_build_*`, the SYSCONF patcher) | Nothing on a Wii. | — | None. |

Nothing in slotled installs anything, touches saves or games, or uses the
network.

### Limits

- Dolphin does not show the slot light. The calls run there but nothing
  lights up.
- libogc keeps the copy of SYSCONF it read at start, and writes all of it
  back on each `CONF_SaveChanges` (`WPAD_Shutdown` makes one).
  `slotled_save_level` changes that copy too, so the new value stays, but
  only for libogc's copy: another library holding its own SYSCONF copy
  could still write the old value back. Checked in Dolphin, not yet on a
  Wii ([RESEARCH.md](RESEARCH.md), item 12).
- `slotled_play` steps must stay valid while the effect plays.
- What IOS's patterns look like, which one is new mail, and whether one
  outlives your app are open questions in [RESEARCH.md](RESEARCH.md).

### Files and tests

| File | What |
| --- | --- |
| `slotled.h`, `slotled.c` | the library: the plain-C parts first, then the libogc ones |
| `Makefile` | `libslotled.a` |
| `examples/minimal` | the smallest app |
| `RESEARCH.md` | what was found on real Wiis, and what is still open |

- `tests/host/test_slotled.py` (with `slotled_host/main.c`) runs the
  plain-C parts on a PC: the brightness curve, the builders and their
  limits, the step engine, the timer period by period (it includes
  `slotled.c` for its static parts) and the SYSCONF patcher.
- `tests/dolphin/dolphin_slotled.py` runs `tests/apps/slotled_app`'s
  `check` (or `save N`) in Dolphin.
- [tests/wii/wii_slotled.py](../../tests/wii/wii_slotled.py) runs
  `tests/apps/slotled_app` on a Wii through the bench queue. `check` is
  read-only and runs unattended. `demo` and `ios` need a person to watch
  the light: the capture card cannot see it. `save N` and `wpadsave N`
  write SYSCONF, only on the owner's request.

## Design notes

### The pin

The slot light is Hollywood GPIO 5, active high, and IOS gives the PowerPC
that pin (HW_GPIO_OWNER), so the PowerPC's GPIO bank, HW_GPIOB_OUT,
switches it. slotled uses the bank at 0x0d0000c0, which the PowerPC
reaches whether AHBPROT is open or not; `slotled_init` checks that its
direction register has the pin as an output. The same bank also answers at
0x0d8000c0 (Priiloader and wiipax's stub use that address): on the dev Wii
both addresses read the same values with and without AHBPROT
([RESEARCH.md](RESEARCH.md), item 1), so the fallback to it that slotled
had up to 1.1.1 could never find a pin the first address had not.

### Brightness from a timer

One periodic alarm fires at the start of each 4 ms period: it works out
the level the effect shows now, turns the light on and arms a one-shot
alarm for the moment it goes off again. A level of 0 or 255 needs no
off-edge, and once an effect has ended on one of them the periodic alarm
stops too. An on-time under 20 µs is not seen, so 1 is 20 µs; one within
100 µs of the period's end would race the next period, so it is full on.

Time is counted in periods, not read from the clock, so the light shows
exactly what `slotled_effect_level` says at 4 ms steps. The interrupt
does not call it, though: `tick()` in `slotled.c` goes forward from where
it was (the step, the ms into it, the cycle), so a period costs only the
steps it passes, in 32-bit arithmetic, with the steps' total summed once
when the effect starts. A host test checks the two agree period by period.

A flash counts down in periods over the effect, whose time keeps going
beneath it. The timer stops only on the held level itself: a flash's last
period may be off or full while the level beneath is not (the 1.15.13
bug, [RESEARCH.md](RESEARCH.md)).

### SYSCONF

SYSCONF is 0x4000 bytes: "SCv0", a big-endian count and offsets, then
entries of one byte (type << 5 | name length - 1), the name and the value,
and "SCed" at the end. `IPL.IDL` is a small array of two bytes, the
standby mode then Slot illumination; the Wii Menu reads no other size and
replaces an entry that is not 2 bytes, so slotled refuses one
(`SLOTLED_E_FORMAT`) rather than guess its byte. `slotled_save_level` reads the file,
changes that one byte and writes it back in place, as libogc's
`CONF_SaveChanges` does, so the file keeps the System Menu as its owner;
Dolphin's way (a new file renamed over the old) would leave it owned by
the app. Then it reads the file back, and puts the byte in libogc's copy
(`CONF_Set`, which libogc exports but `conf.h` does not declare).

## Versions

| Version | HBC | Changes |
| --- | --- | --- |
| 1.2.0 | 1.16.13 | `SLOTLED_E_NO_ALARM`: `slotled_init` with no system alarm free said `E_NO_PIN`; libogc's copy of `IPL.IDL` is changed only as the 2 bytes the file holds; the header says each call's results, units and threads; the quick start compiles |
| 1.1.3 | 1.16.5 | Takes `IPL.IDL` only as the 2 bytes the Wii Menu reads |
| 1.1.2 | 1.16.5 | Uses only the GPIO bank that needs no AHBPROT |
| 1.1.1 | 1.16.5 | This README and `examples/minimal` |
| 1.1.0 | 1.16.5 | The timer's decisions in a pure `tick()` |
| 1.0.1 | 1.16.5 | A save outlives `WPAD_Shutdown` |
| 1.0.0 | 1.14.28 | First version |

## Licence

zlib: use it in anything, including closed apps. Don't claim you wrote the
original, mark changed copies as changed, and keep the licence notice at the
end of `slotled.c`. Credit in your app's documentation is welcome but not
required. The other SDKs and their licences are listed in the
[SDK catalog](../README.md).
