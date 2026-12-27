# hbc_agent

*HBC's developer tools, kept working inside your running app.*

| | |
| --- | --- |
| **Files** | [`hbc_agent.h`](hbc_agent.h), [`sysmenu.h`](sysmenu.h) and `libhbcagent.a` (build it with `make -C sdk/hbc_agent`) |
| **Needs** | libogc 3.x (or libogc2, or libogc 1.x), libfat, zlib, a Wii on the same network as the PC; `-lwiiuse -lbte` for the HOME overlay |
| **Licence** | GPL v2 or later (see [below](#licence)) |
| **Changes on the Wii** | Nothing lasting, but it opens TCP port 4299 (see [below](#what-it-changes-on-the-wii)) |
| **Since** | HBC 1.5.0 |

Version 1.1.10 (`HBC_AGENT_VERSION_MAJOR`, `_MINOR`, `_PATCH`; HBCS
`agent_version`). What changed in each: [Versions](#versions).

**Contents:** [What it does](#what-it-does) · [Quick start](#quick-start) ·
[Add it to your app](#add-it-to-your-app) · [API](#api) ·
[Safety tools](#safety-tools) · [The HOME overlay](#the-home-overlay) ·
[What it costs](#what-it-costs) ·
[What it changes on the Wii](#what-it-changes-on-the-wii) · [Limits](#limits) ·
[Versions](#versions) · [Licence](#licence)

## What it does

Link the agent into a development build and `tools/hbc.py` keeps working
while your app runs:

- `status`, the file commands and `log` reach your app instead of HBC.
- `run` and `send` ask the app to exit to HBC before sending the next build.
- A crash comes back to the PC as a report, not a frozen screen.
- It guards the app against a stack overflow, `assert()` and `abort()`, and a
  hang, and writes the SD and USB caches back at exit.
- It can show a HOME overlay in HBC's style over your game's last frame.

## Quick start

```sh
make -C sdk/hbc_agent            # builds sdk/hbc_agent/libhbcagent.a
```

```c
#include <fat.h>
#include <gccore.h>
#include <wiiuse/wpad.h>
#include "hbc_netlog.h"          // optional: stdout to the PC
#include "hbc_agent.h"

int main(int argc, char **argv) {
    hbc_agent_config cfg = { .name = "myapp", .app_polls_exit = true };
    GXRModeObj *rmode;

    VIDEO_Init();
    rmode = VIDEO_GetPreferredMode(NULL);
    // ... the rest of the video setup ...
    WPAD_Init();                 // the HOME overlay reads the remotes itself
    fatInitDefault();            // mount first: the agent serves what the app mounted
    hbc_netlog_init();           // 0 when connected; may wait, see hbc_netlog
    hbc_agent_init(&cfg);        // one low-priority thread
    while (!hbc_agent_exit_requested()) {   // `hbc.py run` or `exit` asked
        WPAD_ScanPads();
        if ((WPAD_ButtonsDown(0) & WPAD_BUTTON_HOME) || hbc_agent_home_pending())
            hbc_agent_home(rmode);   // the HOME overlay; returns when it closes
        // ... one frame ...
        hbc_agent_alive();       // optional: the hang watchdog
        VIDEO_WaitVSync();       // block once a frame, or the agent never runs
    }
    return 0;                    // back to HBC
}
```

Then, on the PC:

```sh
python3 tools/hbc.py run myapp.dol                 # again and again: each run replaces the last
python3 tools/hbc.py status                        # the app's name, uptime, memory, agent stack
python3 tools/hbc.py get sd:/apps/myapp/save.dat   # while the app runs
python3 tools/hbc.py key h; python3 tools/hbc.py screen shot.png   # open HOME, grab the TV picture
python3 tools/hbc.py crash --elf myapp.elf         # after a crash: where it happened
```

[`examples/minimal`](examples/minimal/main.c) is that as a whole app with a
text console (`make -C sdk/hbc_agent/examples/minimal`, then `hbc.py run
sdk/hbc_agent/examples/minimal/agent_minimal.dol`).
[`tests/apps/agent_app`](../../tests/apps/agent_app) uses every call, and
HBC's own HOME menu
([`channel/channelapp/source/home.c`](../../channel/channelapp/source/home.c))
is a commented example of the overlay with every option.

## Add it to your app

Compile with `-I<hbc-reborn>/sdk/hbc_agent -I<hbc-reborn>/sdk/hbc_netlog` and
link with:

```
-L<hbc-reborn>/sdk/hbc_agent -L$(DEVKITPRO)/portlibs/ppc/lib -lhbcagent -lwiiuse -lbte -lfat -lz -logc -lm
```

`-lwiiuse -lbte` are for the HOME overlay (WPAD apps link them already); an
app that never calls `hbc_agent_home()` can leave them out. `-lm` is for the
overlay's drawing (`floorf`, `sqrtf`, `sincosf`); without the overlay
devkitPPC's `--gc-sections` drops those calls, so it costs nothing there.
[`examples/minimal`](examples/minimal) links exactly this line.

Before HBC 1.16.0 the header was also found with `-I<hbc-reborn>/sdk`; that
old path is gone, so use `-I<hbc-reborn>/sdk/hbc_agent`.

- **Other libogcs.** The command above is for devkitPro's current libogc
  (3.x). For an app on libogc2 (Extrems' fork) or libogc 1.x, build the agent
  against that libogc, with the devkitPPC the app uses, and link the copy it
  makes:

  ```sh
  make -C sdk/hbc_agent OGC=libogc2        # sdk/hbc_agent/libogc2/libhbcagent.a
  make -C sdk/hbc_agent OGC=libogc-1.8.23  # sdk/hbc_agent/libogc-1.8.23/libhbcagent.a
  ```

  Everything works the same there, crash reports included (the agent adds its
  own exception entry, `sdk/hbc_agent/ogc_exc.S`, to the older libogc's
  exception table). The one difference: those libogcs' WPAD has no pairing
  call, so the overlay's Connect asks for the Wii's SYNC button.
- **Block once a frame.** The agent's thread runs below your main thread, so
  a loop that waits for each frame (`VIDEO_WaitVSync()`) never loses time to
  it; a loop that never blocks starves it, and the tools time out.
- **The network.** If your app calls `net_init()` itself, call it before
  `hbc_agent_init()`, or call `hbc_agent_net_wait()` first. libogc's
  `net_init()` can hang if it runs while another thread is starting the network,
  and gives up on a slow Wi-Fi after 10 s where the agent waits 60. While the
  agent starts it, `net_get_status()` says nothing useful: ask
  `hbc_agent_net_wait(0)`.
  `hbc_netlog_init()` already waits for a start-up in progress.
- **Exit requests.** With `app_polls_exit`, `hbc.py run` and `exit` set
  `hbc_agent_exit_requested()` and give the app `exit_grace_ms` (5 s) to
  return from `main()`; without it the agent calls `on_exit` and `exit(0)` at
  once, from its own thread.
- **Leaving another way.** An app that leaves without `exit()` (a loader
  jumping to a game) calls `hbc_agent_stop()` first.
- **The PC.** It must reach the Wii on TCP port 4299 (Wiiload's port).

### What needs AHBPROT

AHBPROT is open when the app's `meta.xml` has `<ahb_access/>` (and any IOS it
reloads keeps it). The agent reads no Hollywood register (`0x0d8xxxxx`) but
`HW_AHBPROT` itself unless it is open.

| Feature | With AHBPROT | Without |
| --- | --- | --- |
| [The way out](#the-way-out), step 4 | A system reset through `HW_RESETS` when IOS is wedged (not on a vWii) | Skipped: STM's reset while IOS still acks, else the reload stub, which may wait for good |
| `hbc.py status`: `ahbprot`, `safety.way_out.hw_reset` | `true` (`hw_reset` `false` on a vWii) | `false` |
| DEV > Info > System: Console | Names a Wii U in Wii mode (`HW_CHIPREVID`) | Names a Wii U in Wii mode by its Wii Menu version (v608-610, the vWii's 4.3J, U and E) |
| Everything else | Works | Works |

## API

All in [`hbc_agent.h`](hbc_agent.h), but `hbc_leave()` in
[`sysmenu.h`](sysmenu.h). Define `HBC_AGENT_LAYOUT_ONLY` before including
`hbc_agent.h` to get only the crash block and kept-log layouts, as HBC
itself does.

### Functions

| Name | What it does |
| --- | --- |
| `s32 hbc_agent_init(const hbc_agent_config *cfg)` | Starts the agent. `cfg` may be NULL for the defaults; the struct is copied, the strings it points at are not. Returns 0, or a negative error when the thread cannot start (then nothing of it stays); `-EALREADY` while it runs. After `hbc_agent_stop()` it starts again. |
| `s32 hbc_agent_stop(void)` | Undoes `hbc_agent_init()` completely, before the app hands the console to something else without `exit()`: threads ended, listening socket and connection closed (a transfer in progress fails for its client), hang watchdog off, hooks restored (vertical blank callback, stack breakpoint, Reset and Power, reset function, stdout and stderr, crash handler; a hook the app replaced since keeps the app's), overlay sounds and threads gone. It does not unmount, flush or shut down the network, write a crash report or kept log, or return to HBC. Call it from any app thread with interrupts on, never from the overlay's callbacks. Returns within about a second: 0, or `-ETIMEDOUT` when an agent thread was blocked in IOS (everything else is still undone); `-EDEADLK`, undoing nothing, from one of the agent's own threads (`on_exit` runs in one). Calling it twice, or before `hbc_agent_init()`, returns 0. Afterwards `hbc_agent_alive()` and `hbc_agent_hold()` do nothing, `hbc_agent_exit_requested()` and `hbc_agent_home_pending()` are false and `hbc_agent_home()` returns `-ENODEV`, until `hbc_agent_init()` again. |
| `s32 hbc_agent_listen(bool on)` | The DEV > "hbc.py connection" switch, for the app. `false` closes the listening socket on TCP 4299 (ending a transfer in progress with an error for its client) and leaves the network as the app has it, until `true`. Returns once the port is free: 0, or `-ETIMEDOUT` after about a second. `true` listens again on the agent's next loop and returns at once. Does nothing and returns 0 before `hbc_agent_init()`, after `hbc_agent_stop()`, or with `no_network`. |
| `bool hbc_agent_exit_requested(void)` | True once `hbc.py exit` or `hbc.py run` asked the app to exit. |
| `s32 hbc_agent_net_wait(u32 ms)` | Waits up to `ms` for a network start-up in progress: 0 when the network is up, `-ETIMEDOUT` when it is still starting, else the start-up's error, at once when none is in progress. |
| `void hbc_agent_fatal(u32 code, const char *fmt, ...)` | Stops the app on a failure that is not a CPU exception and reports it like one (`hbc.py crash`): the caller's backtrace, your `code` (never interpreted) and a printf-style reason cut to 63 characters, also printed so it ends the kept log. Then calls `exit(0)`, so `atexit` handlers and the SD and USB caches still run; if `exit()` has not reloaded HBC 15 s later, the monitor thread takes [the way out](#the-way-out). Does not return. Works before `hbc_agent_init()`, but without the monitor. |
| `void hbc_agent_fatal_now(u32 code, const char *fmt, ...)` | The same, straight to the way out, for when the app's state cannot be trusted (a lock may be held, or IOS may be stuck). Does not return. |
| `void hbc_agent_alive(void)` | Arms the hang watchdog on the first call; after that, a gap of more than `hang_s` seconds between two calls is a hang. Call it wherever the app makes progress; once a frame is fine. Does nothing before `hbc_agent_init()`. |
| `void hbc_agent_hold(bool hold)` | Pauses the watchdog for a long wait the app expects (a load, a network listing). Holds nest. |
| `s32 hbc_agent_home(const struct _gx_rmodeobj *rmode)` | Opens the HOME overlay from the app's main thread, runs its own loop until the user closes it, and returns 0. Opens nothing and returns `-ENOMEM` with no room for its state (16 KiB) or the frame's copy, `-EBUSY` when already open or with no framebuffer on screen, `-ENODEV` after `hbc_agent_stop()`. `rmode` may be NULL for the preferred video mode. Needs `WPAD_Init()`. |
| `s32 hbc_agent_home_fb(rmode, void *fb0, void *fb1)` | The same, drawing into framebuffers the app lends it: each at least `fbWidth * xfbHeight * 2` bytes, 32-byte aligned, in MEM1 or MEM2, and not the one on screen (`-EINVAL`, and nothing opens, if one is). `fb1` may be NULL (one buffer; the menus may tear while they slide). The overlay reads the app's frame in place and needs no memory but its state. |
| `bool hbc_agent_home_pending(void)` | True once when `hbc.py key h` asked for the overlay. |
| `void hbc_agent_push_keys(const char *keys)` | Presses overlay keys as `hbc.py key` does: each of `udlrabh12w` is up, down, left, right, A, B, HOME, 1, 2 and WAV, one every 12 frames; other characters are skipped, and NULL presses nothing. The queue holds 64. For another input device, such as a USB keyboard read from `on_frame`. |
| `void hbc_agent_toast(const char *msg)` | Shows a short message (copied, up to 63 characters) at the top of the overlay for a few seconds. From `on_save` or a slot item it replaces the overlay's own "Saved" or "Couldn't save". Does nothing while the overlay is closed. |
| `void hbc_agent_set_slot(int slot, const char *label, void (*press)(void *user), void *user)` | Sets one of the two bar buttons beside Exit: slot 0 on its left (blank by default), slot 1 on its right (Shot by default). The label is copied, up to 15 characters. `press` runs in the app's thread after the overlay closes. A NULL `label` restores the default. |
| `void hbc_agent_set_slot_menu(int slot, const char *label, const char *title, const hbc_agent_item *items, int count)` | Gives a slot a menu instead of one action; `label` and `title` are copied (15 and 39 characters). Up to 12 items, shown in order; info rows (`value` set) take a whole row, buttons pair up two to a row. The overlay reads `items[]` and each label and `value` every frame, so keep them alive and update the strings in place. |
| `bool hbc_agent_handle(s32 s, const u8 *hdr)` | For hosts with their own server (`no_network`): answers HBCK (`hbc.py key`), HBCP (`hbc.py screen`) and HBCH (`hbc.py hw`) on an accepted connection whose 16-byte header is `hdr`. Returns false for any other request. The caller closes `s`. |
| `bool hbc_agent_calibration(int chan, hbc_agent_cal *out)` | Copies the calibration WiiMote > More > Calibrate measured this session for remote `chan` (0-3); false when it has none. |
| `void hbc_agent_remotes_scanned(void)` | Call after each `WPAD_ScanPads()`, for the sideways setting. |
| `u32 hbc_agent_remote_buttons(int chan, u32 buttons)` | Passes a remote's buttons (down, held or up) through the sideways turn. The remote's data format needs the accelerometer (`WPAD_FMT_BTNS_ACC` or `_ACC_IR`). |
| `bool hbc_agent_sideways_remotes(void)` | Whether the setting is on; read it to keep it longer than the session. |
| `bool hbc_agent_remote_sideways(int chan)` | Whether remote `chan`'s D-pad is being turned now (HBC shows it). |
| `bool hbc_agent_remote_rumble(int chan)` | Whether Controller settings let remote `chan` rumble (Rumble, all and WiiMote > Rumble); when not, the agent stops its motor whenever the app starts it. |
| `bool hbc_agent_gc_rumble(void)` | Controller settings > GameCube rumble: whether to rumble a GameCube controller where the app rumbles a remote. False without `gc_rumble_setting`. |
| `void hbc_leave(hbc_leave_to to)` | `sysmenu.h`: leaves for the System Menu, Priiloader's menu, a restart or a power-off so that it works with Priiloader ([below](#leaving-for-the-system-menu-with-priiloader)). Returns only when no reset worked. |

`hbc_agent_toast()`, `hbc_agent_calibration()` and the remote and rumble
calls are in the HOME overlay's object, like `hbc_agent_home()`: using one
links the overlay in, with `-lwiiuse -lbte`.

### hbc_agent_config

Leave any field 0 (or NULL, false) for its default.

| Field | What it does |
| --- | --- |
| `const char *name`, `version` | Shown by `hbc.py status`; the name also goes into crash reports and screenshot names. Name defaults to "app". Kept by pointer: keep the strings alive while the agent runs. |
| `s32 priority` | The agent thread's priority, 0 to 127 (higher runs first). Keep it below the app's threads. Default 40 (libogc's main thread runs at 64). |
| `s32 crash_reload_s` | Seconds libogc's crash screen stays up before returning to HBC. Default 3. Negative keeps libogc's own setting, which without `__exception_setreload()` leaves the screen up for good. |
| `bool app_polls_exit` | Set when the app calls `hbc_agent_exit_requested()` in its main loop: an exit request then waits up to `exit_grace_ms` for the app to exit by itself before the agent calls `exit(0)`. Without it, the agent calls `on_exit` and `exit(0)` at once. |
| `u32 exit_grace_ms` | The wait above. Default 5000. |
| `void (*on_exit)(void *user)`, `void *user` | Runs in the agent's thread before it calls `exit(0)`; save state here. `user` is passed to every callback. |
| `bool no_crash_handler` | Leaves the crash handler out. |
| `bool (*on_save)(void *user)` | Enables DEV > Save (greyed out when NULL). Returns whether it saved. |
| `void (*on_restart)(void *user)` | Enables DEV > Restart app (greyed out when NULL). Runs in the app's thread once the overlay has closed. |
| `bool no_network` | For a host with its own network server, such as HBC: no listener thread and no network start-up. DEV then leaves out the `hbc.py` connection and Log to PC switches. Hand HBCK, HBCP and HBCH requests to `hbc_agent_handle()` to keep `hbc.py key`, `screen` and `hw` working. |
| `bool gc_pads` | Also reads GameCube controllers in the overlay (START closes it, as HOME does). Set it only if the app called `PAD_Init()`. |
| `bool sideways_remotes` | Starts with Controller settings > Sideways remote on. |
| `bool gc_rumble_setting`, `gc_rumble` | Shows Controller settings > GameCube rumble, for an app that rumbles GameCube controllers when `hbc_agent_gc_rumble()` says so; `gc_rumble` starts it on. |
| `unsigned hide_exit_choices` | A mask of `(1 << choice)` for Exit choices (`HBC_AGENT_EXIT_*`) to leave out. |
| `bool (*on_exit_choice)(int choice, void *user)` | Runs in the app's thread once the overlay has closed. Returning true means the app took care of it (for example through its own shutdown); false lets the agent do it. |
| `void (*on_frame)(void *user)` | Runs once per overlay frame in the app's thread, for work the app's loop would do each frame (HBC keeps its network server accepting). Keep it short. |
| `u32 hang_s` | The hang watchdog's limit, once the app has called `hbc_agent_alive()`. Default 60. |
| `bool guard_reload_stub` | Opt-in. See [Safety tools](#safety-tools). |
| `bool track_memory` | Opt-in. See [Safety tools](#safety-tools). |
| `u32 no_safety` | `HBC_AGENT_NO_*` bits for default safety tools to leave out. |
| `u32 main_stack_size` | The main thread's stack, for its guard: libogc's 128 KiB unless the app gives `main()` its own (`__ppc_main_sp` with libogc 3); then its size here, or `HBC_AGENT_NO_STACK_GUARD`. |

### Constants

| Name | Value and meaning |
| --- | --- |
| `HBC_AGENT_VERSION_MAJOR`, `_MINOR`, `_PATCH` | This SDK's version: the major number changes when an app must change, the minor for new calls, the patch for fixes. |
| `HBC_AGENT_NO_STACK_GUARD` | 1. The breakpoint and marker under main's stack. |
| `HBC_AGENT_NO_BUTTONS` | 2. Reset and Power stay libogc's. |
| `HBC_AGENT_NO_FLUSH` | 4. Leave SD and USB mounted at exit. |
| `HBC_AGENT_NO_FRAMES` | 8. No frame pacing (a vertical blank callback). |
| `HBC_AGENT_NO_THREADS` | 16. No thread list in the kept log. |
| `HBC_AGENT_NO_IOS_CHECK` | 32. Leave through the reload stub unchecked, as agents before HBC 1.10.18 did: no descriptor closes, no ES launch, no reset. |
| `HBC_AGENT_EXIT_HBC` | Exit's choice: `exit(0)`, back through the reload stub. |
| `HBC_AGENT_EXIT_SYSTEM_MENU` | Exit's choice: the System Menu, with Priiloader's "boot the System Menu" word set ([below](#leaving-for-the-system-menu-with-priiloader)). |
| `HBC_AGENT_EXIT_RESTART` | Exit's choice: restart the Wii. |
| `HBC_AGENT_EXIT_POWER_OFF` | Exit's choice: power off. |
| `HBC_AGENT_ITEM_CLOSE` | 1. Slot menu item: close the overlay first, then run `press`. |
| `HBC_AGENT_ITEM_DISABLED` | 2. Slot menu item: greyed out. |

### Slot menu items and calibration

| Type | Fields |
| --- | --- |
| `hbc_agent_item` | `label`; `value` (non-NULL makes an info row showing this text); `press` (buttons; runs in the app's thread); `user`; `flags` (`HBC_AGENT_ITEM_*`). |
| `hbc_agent_cal` | `valid`, `motionplus`; `accel[3]` (raw accelerometer at rest); `gyro[3]` (raw MotionPlus rates at rest, its zero offsets); `stick[2]` (raw Nunchuk stick centre). |

### Leaving for the System Menu with Priiloader

`#include "sysmenu.h"` (in `libhbcagent.a`). `SYS_ResetSystem(SYS_RETURNTOMENU)`
launches the System Menu, which on a Wii with Priiloader is Priiloader, and
Priiloader applies its own "Return to" setting: with Autoboot it starts the
autoboot app again, so an app's "System Menu" button seems to do nothing.

| Name | What it does |
| --- | --- |
| `void hbc_leave(hbc_leave_to to)` | Stores Priiloader's word for `to`, flushes it, and resets through libogc. If that returns, it resets as [the way out](#the-way-out) does (STM, then `HW_RESETS` with AHBPROT open, not on a vWii) and returns only when neither reset the Wii. Close your files, threads and video first. |
| `HBC_LEAVE_SYSTEM_MENU` | The Wii Menu: stores `Pune` ("boot the System Menu", whatever the settings say), as USB Loader GX does. |
| `HBC_LEAVE_PRIILOADER_MENU` | Priiloader's own menu: stores `Daco` (the System Menu on a Wii without Priiloader). |
| `HBC_LEAVE_RESTART`, `HBC_LEAVE_POWER_OFF` | A hot reset or a power-off; both clear the word, so one left by an earlier attempt cannot steer the next boot. |
| `hbc_priiloader_word hbc_leave_word(hbc_leave_to to)` | The word `hbc_leave()` stores for `to` (`HBC_PRII_WORD_NONE`: it clears it). |
| `void hbc_priiloader_word_store(unsigned char *mem1, hbc_priiloader_word word)` | Writes the word, big-endian and unaligned, at both places Priiloader reads it (`HBC_PRII_ADDR_1` `0x8132fffb`, `HBC_PRII_ADDR_2` `0x817feff0`) in the MEM1 image at `mem1`; no cache flush. |
| `HBC_PRII_WORD_MENU`, `_SYSMENU`, `_AUTOBOOT` | `Daco`, `Pune`, `Abra` (run the autoboot setting). |

Where Priiloader is not installed the words do nothing. `sysmenu.h` has the
details and the sources; `tests/host/test_sysmenu.py` checks the word and
its place.

### Crash report and kept log

These are for HBC and tools that read what the agent leaves in MEM2. Both
blocks are written only as the app stops, so an app's heap may cover them.
Each has a check word (`hbc_crash_check()`, `hbc_crash_way_check()`,
`hbc_lastlog_check()`) computed with `hbc_check_words()`.

| Name | Value and meaning |
| --- | --- |
| `HBC_CRASH_ADDR` | `0x91800020`. The crash block (`hbc_crash_block`), in MEM2 next to `hbc_netlog.h`'s kept copy: IOS clears low memory when the reload stub boots the installed channel, and HBC reads this before its own allocations could reach it. |
| `HBC_CRASH_MAGIC`, `HBC_CRASH_VERSION` | `0x48424343` ('HBCC'), 2. |
| `HBC_CRASH_FRAMES`, `HBC_CRASH_REASON` | 12 return addresses, 64 bytes of reason. |
| `HBC_CRASH_V1_WORDS`, `HBC_CRASH_V2_WORDS` | 29 and 47 words before a version 1 and a version 2 block's check. |
| `HBC_CRASH_WAY_MAGIC` | `0x57415931` ('WAY1'). The way-out fields follow version 2's check, so an older HBC still reads the block as version 2. They are valid when `way_magic` and `way_check` match. |
| `HBC_LASTLOG_ADDR` | `0x91800100`. The app's last output (`hbc_lastlog_block`), for `hbc.py lastlog`. |
| `HBC_LASTLOG_MAGIC`, `HBC_LASTLOG_VERSION`, `HBC_LASTLOG_SIZE` | `0x4842434c` ('HBCL'), 1, 4096 bytes of text. |

What stopped the app (`hbc_crash_block.kind`):

| Name | Meaning |
| --- | --- |
| `HBC_CRASH_EXCEPTION` (0) | A CPU exception; `exception` says which. |
| `HBC_CRASH_FATAL` (1) | `hbc_agent_fatal()`: the app's code and reason. |
| `HBC_CRASH_HANG` (2) | No `hbc_agent_alive()` for `hang_s` seconds. |
| `HBC_CRASH_ASSERT` (3) | `assert()` failed; the reason is `file:line: expression`. |
| `HBC_CRASH_ABORT` (4) | `abort()`. |
| `HBC_CRASH_STACK` (5) | The main thread overran its stack. |

Why the log was kept (`hbc_lastlog_block.why`): `HBC_LASTLOG_EXIT` (0, `exit()`
or a return from main), `_EXCEPTION` (1), `_FATAL` (2), `_HANG` (3), `_ABORT`
(4, `assert()` or `abort()`), `_STACK` (5), `_POWER` (6, the Power button).

How the agent left the app (`hbc_crash_block.way_out`):

| Name | Meaning |
| --- | --- |
| `HBC_WAY_NOT_CHECKED` (0) | The reload stub, unchecked: an exception, a check turned off, or an agent before HBC 1.10.18. |
| `HBC_WAY_STUB` (1) | IOS closed every descriptor and ES refused every HBC title at once: the reload stub. |
| `HBC_WAY_ES_LAUNCH` (2) | IOS acked every close: HBC launched through ES directly, with time limits (HBC 1.10.24 on; before, only when a close got no reply). |
| `HBC_WAY_RESET` (3) | A system reset through `HW_RESETS` (AHBPROT; needs no IOS). |
| `HBC_WAY_STM_RESET` (4) | A system reset through `/dev/stm/immediate` (while IOS still answers). |
| `HBC_WAY_STUB_ANYWAY` (5) | No launch and no reset worked, or a reset came in the last 10 minutes: the reload stub anyway, which may wait for good. |

### The way out

`hbc_agent_fatal_now()`, the hang watchdog, `assert()`, `abort()` and the stack
guard's marker check all leave the same way. HBC's reload stub (0x80001800)
closes every IOS descriptor and launches HBC through ES, waiting on each step
for good, so an IOS that stopped answering used to leave the Wii frozen until
someone pulled the power. The agent now does the stub's closes itself first,
with interrupts off and a time limit on each (0.5 s for IOS's ack, 1 s for
the reply), and then, in this order:

1. IOS acked every close, whether or not each got its reply: HBC launched
   through ES here, with time limits, by the stub's title, then OHBC's, then
   LULZ's. IOS reloads and the Wii is back in HBC, with the crash block and
   kept log (`HBC_WAY_ES_LAUNCH`). Not the stub: its own launch has no time
   limit, and a real wedge (a 1 MiB DIP read through d2x cIOS, 2026-10-25)
   answered every close and then froze it.
2. Every close answered and ES refused every title at once (no HBC
   installed): IOS is well, so the reload stub (`HBC_WAY_STUB`).
3. No launch went ahead, while IOS still acks: `/dev/stm/immediate`'s hot
   reset, which IOS takes, so it can end a NAND write (`HBC_WAY_STM_RESET`).
4. Still here, or IOS acked nothing: with AHBPROT open (the app's `meta.xml`
   has `<ahb_access/>`, and any IOS it reloaded kept it), and not on a vWii, a
   system reset through `HW_RESETS` bit 0, which needs no IOS and cuts off any
   NAND write (`HBC_WAY_RESET`).
5. The reload stub anyway, which may wait for good (`HBC_WAY_STUB_ANYWAY`).

A reset reboots the whole console as a power-on does: boot2, then the System
Menu, or Priiloader and what it is set to boot (the agent asks it for
nothing). Without Priiloader the Wii stops in the System Menu: the resets are
the last resort, for a Wii that would otherwise stay frozen. No reset is
tried within 10 minutes of the last one (the crash block's `reset_s`, read at
`hbc_agent_init()`), so a Wii whose autoboot wedges at once stops instead of
looping. The kept log outlived an `HW_RESETS` reset on the bench Wii
(2026-10-24); the crash block across a reset is not shown yet. Where no stub
was found and nothing reset the Wii, the agent stops, its kept log written.

Each step is written to the crash block's `way_out` and to the kept log before
it is taken, and drawn on the TV in a black panel at the top left of the
picture the VI shows, which a power cycle does not lose (HBC 1.10.24 on). A
healthy IOS answers the 32 closes in about 25 ms. An exception still leaves
through libogc's crash screen and the stub, unchecked: interrupts are off
there. `HBC_AGENT_NO_IOS_CHECK` turns the check off.

## Safety tools

The agent also guards the app, at no cost until something goes wrong. They are
on unless the app turns them off with `no_safety`.

- **Stack overflow.** The CPU's data breakpoint watches the main thread's
  stack 1 KiB above its bottom; the first write there stops the app with a
  `stack` report at the exact instruction. Markers below it catch a frame big
  enough to step over it.
- **`assert()` and `abort()`** come back as reports (`assert` with
  `file:line: expression`) instead of a frozen screen.
- **Reset and Power**, when the app left libogc's defaults: Reset exits to
  HBC, Power switches off after the app's `on_exit`. When both are pressed
  before the agent acts, the first one counts, as in the Wii Menu.
- **SD and USB are written back** when the app exits, after its own `atexit`
  handlers, so a quick exit does not lose a save.
- **Frame pacing** in `hbc.py status` (`safety.frames`): frames a second, the
  longest frame, frames that ran late.
- **Every thread's state** at the end of the kept log after a crash, fatal,
  hang or abort: priority, state, stack left and where it is waiting.

Two cost a little time each second, so an app asks for them. A 4 KiB thread at
the highest priority (the hang watchdog's) checks each once a second:

- `guard_reload_stub` keeps a 6 KiB copy of the loader's reload stub
  (0x80001800, how `exit()` gets back to HBC) and puts it back before the app
  exits or crashes, so an app that overwrites low memory still gets back to
  HBC. `hbc.py` HBCS "safety" says when it was first found changed. Leave it
  off for an app that installs a stub of its own on purpose.
- `track_memory` records the lowest free MEM1, MEM2 and heap, for HBCS and
  the end of the kept log. Linking with
  `-Wl,--wrap=malloc,--wrap=calloc,--wrap=realloc,--wrap=memalign` also counts
  failed allocations with their size and caller.

`no_safety` leaves out any of the defaults (the `HBC_AGENT_NO_*` bits above).
[docs/devnet.md](../../docs/devnet.md) has the details and `tests/wii/agent_cost.py`
measures what they cost.

The hang watchdog is a thread at `LWP_PRIO_HIGHEST` (127), so a spinning app
thread cannot hold it off, except on libogc2, whose priorities run to 255: a
thread above 127 that spins starves it. A hang with interrupts disabled stops
it too. It pauses while the HOME overlay is open and while
`hbc_agent_hold(true)` is in force. After a crash the agent shows libogc's
crash screen for 3 s (`crash_reload_s`) and returns to HBC, which keeps the
report until you read or clear it; `run` prints it and exits with status 3.

## The HOME overlay

Call `hbc_agent_home()` when HOME is pressed, and the agent shows its overlay
over your game's last frame, in the Homebrew Channel's style:

```c
WPAD_ScanPads();
if ((WPAD_ButtonsDown(0) & WPAD_BUTTON_HOME) || hbc_agent_home_pending())
    hbc_agent_home(rmode);            // returns when the user closes it
```

On a GameCube controller, HBC opens HOME with Z and START together, so START
alone stays a game's pause button; do the same with
`(PAD_ButtonsDown(0) & PAD_BUTTON_START) && (PAD_ButtonsHeld(0) & PAD_TRIGGER_Z)`
and set `gc_pads` so the overlay reads the controller too.

A status strip shows the app, the clock, and the four remotes' player LEDs and
batteries, over five buttons:

| Button | What it does |
| --- | --- |
| DEV | Actions: Restart app, Pause, Save, Log (the app's recent output), Reset remotes, Sync clock (sets the Wii's clock from an NTP server, keeping its time zone), Log to PC, the crash screen's time, and the `hbc.py` connection. Info: time, play time, network, SD space, the app, and MEM1 and MEM2 free, used and total in KB, then five pages read when one opens: System (console and model, region, serial, console ID, Wii Menu, IOS and AHBPROT, boot2, CPU, Hollywood revision, language), Video (mode, cable, TV type, 16:9, 480p, PAL 60, sound, sensor bar, paired remotes), Storage (SD and USB size and free space, NAND free, GameCube memory cards), USB (each device on the ports, by vendor and product ID) and Network (IP and netmask, gateway, DNS, MAC, the Wii Menu connection in use). |
| (app slot) | Whatever the app puts there with `hbc_agent_set_slot(0, ...)`; blank otherwise. |
| Exit | The Homebrew Channel, System Menu, Restart Wii, Power off. System Menu goes through `hbc_leave()`, so Priiloader's autoboot cannot bring the app back. |
| Shot | Saves the game's frame to `sd:/screenshots/<app>-NNN.bmp`. An app can replace it with `hbc_agent_set_slot(1, ...)`. |
| WiiMote | A card per remote (Find: a chime that gets louder; More: battery, extension, MotionPlus, rumble on or off, speaker volume with a chirp, Test with an ADPCM and a PCM tune and a WAV player for `speaker.wav` on SD or USB, Calibrate, Disconnect; Test and Calibrate switch a MotionPlus on to show and measure its gyro, and switch it back off as they close, so the app gets the remote back as it left it), and Settings: connect a remote, disconnect all, sensor bar, IR sensitivity, auto power-off, rumble for all. |

Set `on_save` and `on_restart` in `hbc_agent_config` to enable Save and
Restart app.

An app can give a slot a menu of its own instead of one action
(`hbc_agent_set_slot_menu`), with buttons and live info rows. HBC's own HOME
menu is this overlay, set up in
[`channel/channelapp/source/home.c`](../../channel/channelapp/source/home.c): a
commented example of every step, from the config to lending the overlay its
framebuffers and handling Exit through HBC's own shutdown, with a slot menu
of HBC's own (versions, About, BootMii, Priiloader menu, Restart network and
more).

While open, the overlay borrows a copy of the frame and two framebuffers,
about 1.8 MB at 640x480, from MEM1 or MEM2 (the Wii's video interface scans
either); with no room for the framebuffers it draws over the app's own and
puts its picture back as it closes. `hbc_agent_home_fb()` borrows none of
these.

### Pointer and D-pad

Point a Wii Remote at the screen and HBC's hand cursor follows it, turning as
you twist the remote: the button under it lights up and A presses it, and
pointing at a bar button while a menu is open switches straight to that menu.
The overlay turns on IR for every connected remote while it is open and gives
each back its previous mode when it closes, where it finds libogc's remote
handles (as for Controller settings' LEDs and sensor bar); without them IR
stays on after it closes, which costs an app that does not use the pointer a
little more data per report. A D-pad press always takes the highlight, even
from a remote that points at the screen; the pointer takes it back once it
moves a few pixels. A chooses, B goes back one level, and HOME closes
everything. A GameCube controller's START closes the overlay, like HOME.
The analogue sticks move the highlight like the D-pad: the GameCube
controller's main stick, and the Classic Controller's left stick or the
Nunchuk's on a remote. A push past a little over half way is one press;
held, it repeats after 0.4 s, 7.5 times a second. A stick already pushed as
the overlay opens moves nothing until it has been let go.

### Sideways remote

Controller settings > Sideways remote (off by default; `sideways_remotes` in
the config turns it on to start) is for a Wii Remote held sideways with its
D-pad at the left: tilt the buttons towards you and the D-pad turns to match,
Up acting as Left, Right as Up, and so on. A remote pointing at the screen, or
held upright, reads as usual; lying flat keeps the last way it was held. It
turns after about a sixth of a second held the new way, and back after about
half a second, so a brief twist or a glimpse of the sensor bar does not flip
it. The overlay always follows it; an app's own menus can too, by calling
`hbc_agent_remotes_scanned()` after `WPAD_ScanPads()` and passing a remote's
buttons through `hbc_agent_remote_buttons(chan, buttons)`, as HBC's app list
does, with a data format that includes the accelerometer. Classic and
GameCube controllers are never turned. HBC keeps this setting in its
settings.xml.

### Controller settings

Controller settings last until the app exits; nothing is written to the Wii's
own settings, except that Connect remote may save the new remote in the Wii's
pairing list as the Sync button would, and Reconnect in player order saves the
new order. Reconnect works like the Wii Menu's: every remote disconnects, then
each one you press 1 and 2 on (any button, for a paired one) becomes the next
player, 1 to 4; Done, a fourth remote, or closing the overlay ends it (libogc
3 builds only).

Rumble, all and a remote's WiiMote > Rumble turn its rumble off: the agent
stops its motor whenever the app starts it. An app that counts or times its
own pulses asks `hbc_agent_remote_rumble(chan)` first, as HBC does.

GameCube rumble is shown only for an app that sets `gc_rumble_setting`: one
that rumbles a GameCube controller where it rumbles a remote, after asking
`hbc_agent_gc_rumble()` (the agent never runs a GameCube motor itself). HBC
does: its pulse rumbles the controller that moved the focus, and with
GameCube rumble on that can be a GameCube controller, the one whose D-pad
moved it (never one that only lies plugged in; the pointer's focus pulses
the pointing remote alone). HBC keeps the setting in its settings.xml, as
Sideways remote.

## What it costs

Measured on a real Wii with `tests/wii/agent_cost.py` (HBC 1.16.0+16, 640x480,
2026-11-09; the 1.7.1 figures are in [history/1.7.md](../../docs/history/1.7.md)):

| | Cost |
| --- | --- |
| Code | 46 KB for the agent (network, files, crash reports); 40 KB more for the safety tools, the way out, DEV > Info and the speaker; 116 KB for the overlay (62 KB of it drawing, with its fonts and pointer). The way out draws its notes on the screen with that drawing code, so an app that never calls `hbc_agent_home()` still links those 62 KB (ov_draw.o with its fonts, 63,696 bytes) |
| Static data | 9 KB for the agent (8.4 KB of it in agent.o: the 8 KB ring of recent output, which the crash path reads and so cannot be allocated), 5 KB for the overlay (a 4 KB stack for the thread that keeps remote settings, and small flags: linked in, so held even while it is closed). Before the change these were 30 KB and 45 KB; the figures are from the build (`powerpc-eabi-size` on the objects: agent.o 8.9 KB, overlay.o 4.9 KB), and the start-up cost below was measured on the Wii with these builds |
| Start-up | `hbc_agent_init()`: 1.2 KB of heap and 22 KB from the top of the MEM2 arena (its thread's 12 KB stack, of which it uses 1.6 KB idle and 3.4 KB in a transfer; the monitor's 4 KB stack; 6 KB for `guard_reload_stub`'s copy, kept whether or not it is on) |
| Idle | 5 wake-ups a second to check for a connection, 149 µs each: 0.07% of the CPU |
| File transfers | 28 KB of heap kept after the first (the rest is freed after each). The Wi-Fi sets the speed (0.3 to 0.6 MB/s on the bench Wii); the agent's zlib and CRC work is 9 to 170 ms per upload and 52 to 820 ms per download of 2 to 7 MB, on its own thread |
| HOME overlay, while open | 1.8 MB in an app (a copy of the frame and two framebuffers), 1.2 MB in HBC, which lends the framebuffers, plus 16 KB for its state and the Log page's text (taken at open, given back at close; if either is refused the overlay does not open, `hbc_agent_home()` returns `-ENOMEM` and the log says so); a speaker.wav load or a clock sync takes a 16 KB thread stack for as long as it runs; 6.6 ms average and 13 ms at most to draw a frame that changed (7.8 and 9.5 ms in HBC), nothing for frames that did not, so it keeps 60 fps. A pointer on screen moves a little every frame, so every frame is redrawn in full: in HBC on a Wii that is 9.4 to 10.5 ms a frame on average and 12.6 ms at most (the pointer sprite about 3 ms of it), still 60 fps (docs/review.md) |
| HOME overlay, closed | no thread and no heap; its static data above stays (the 4 KB stack of the remote-settings thread is the largest part) |
| Safety tools | the defaults: 0.2 µs a second and 0.06 µs a frame, nothing held; with the opt-ins (`optin` in `tests/apps/agent_app`): 5.85 µs a second and 10 KB held |

`hbc.py status` shows the live figures: `agent_idle_wakes`, `agent_idle_us`,
`agent_request_ms`, `agent_stack_used`, `heap_arena`, and `overlay` (frames
drawn, average and worst frame time, memory borrowed) after the overlay was
open.

An HBCS status or HBCL log request borrows 4 KB (4.1 KB for the log) for its
reply, and an HBCH (`hbc.py hw`) request 8 KB and 4.1 KB for DEV > Info's
pages while it gathers them; each frees it after and answers `-ENOMEM` when
the heap is out.

The agent holds no transfer buffers while idle and frees them after each
transfer (about 280 KiB, plus up to 260 KiB of zlib state for a compressed
download). A file transfer borrows up to about 560 KiB (less without zlib)
through `malloc()`, and so does the overlay while open.

The agent's lasting memory (22 KiB: the start-up row above) comes from the
top of the MEM2 arena at `hbc_agent_init()`, the way libogc takes WPAD's and
the network's buffers, so an app that builds its heap from the arena keeps
it in one piece; leave room for it at the top as for libogc's (HBCS
`agent_mem` says where it went). When the arena has no room, the heap gives
it instead. It is never given back; a new `hbc_agent_init()` after a stop
reuses it.

## What it changes on the Wii

| Part | What changes | How long it lasts |
| --- | --- | --- |
| The agent thread | One thread below your main thread, and 22 KiB taken from the top of the MEM2 arena. A file transfer borrows up to about 560 KiB and gives it back. | While the app runs. |
| The network | The Wii listens on TCP port 4299. **Any PC on your network** can then list, read, write and delete files on the devices your app mounted, and stop the app, just as with HBC itself. | While the app runs. Keep it to development builds on a home network. |
| Files | Only what the PC asks for, on the devices the app mounted: SD, USB, or the NAND only if your app mounts it. By itself it writes one thing, and only on libogc2 or libogc 1.x: when the free space is asked for (opening HOME asks), the drive's own free-space number, which libfat had kept in memory. | For good, like any file write. |
| libfat's `statvfs` | On libogc2 and libogc 1.x, `hbc_agent_init` takes one call out of it in memory, the one that dropped the running free count (`devfile_keep_free_count`). Your app's own calls are then right too. | While the app runs. |
| Crash reports | A small record and the app's last output, in MEM2 at `0x91800000`, written only as the app stops (the records span `0x91800000` to `0x91801140`). HBC reads them back. | Until HBC reads or clears them, or the Wii powers off. |
| Safety tools | They watch the stack, `assert`/`abort`, Reset and Power, and write back the SD and USB caches at exit. Nothing is saved. | While the app runs. |

MEM2 is the app's: while it runs the agent writes nothing into it. It
installs nothing, and changes no settings and no NAND files of its own.

## Limits

- The agent is for development builds: anything on your network can reach
  port 4299 while it runs.
- An app that never blocks starves the agent thread, and the tools time out.
- A plain `wiiload` to a running agent app fails once and leaves the Wii in
  HBC, so the retry works.
- `hbc_agent_fatal()` before `hbc_agent_init()` has no monitor; its `exit()`
  runs alone.
- On libogc2 and libogc 1.x, the overlay's Connect asks for the Wii's SYNC
  button, and Reconnect in player order is libogc 3 only.
- The overlay's Controller settings are for the session only (Sideways
  remote and GameCube rumble aside, which HBC keeps in its settings.xml).

## Versions

1.0.0, the first numbered agent, replaced `HBC_AGENT_HAS_STOP` and
`HBC_AGENT_HAS_PUSH_KEYS`: test `#ifdef HBC_AGENT_VERSION_MAJOR` instead, as
every numbered agent has both calls.

| Version | HBC | Changes |
| --- | --- | --- |
| 1.1.10 | 1.16.15 | An app that closes the network and then exits no longer gets a new network start from the agent in between, which could run into the IOS reload: the agent's thread ends as the app leaves (`exit()`, a system reset, the agent's own exits), and waits 5 s before it starts a network that went away. The agent listens on every address, and starts the network again when the Wii's address has changed or has been missing for 30 s ([netjoin](../netjoin/README.md) 1.1.0). |
| 1.1.9 | 1.16.15 | `hbc.py df` (op F, `proto` 5): a mounted device's total and free bytes, and an exact count. On libogc2, asking for the free space no longer leaves the card's own free-space number wrong, nor does the app's own `statvfs`. DEV > Info shows small drives in MB, and why a size cannot be read. |
| 1.1.8 | 1.16.14 | The HOME overlay no longer drops under 2 frames a second while the Wii joins the network: libogc's `net_gethostip()` sleeps half a second when there is no address, and the overlay called it every frame. The agent's network start waits up to 60 s for an address ([netjoin](../netjoin/README.md)), not libogc's 10 s. |
| 1.1.7 | 1.16.13 | `hbc_agent_home()` draws into framebuffers of its own from MEM2 too, instead of over the app's frame (the VI scans MEM2); `hbc_agent_push_keys(NULL)` presses nothing instead of crashing; the header documents every error return (`hbc_agent_home()`'s `-EBUSY` and `-ENODEV`, `hbc_agent_stop()`'s `-EDEADLK`), what is copied and what is kept by pointer; `examples/minimal` and the quick start open the HOME overlay and block once a frame; `sysmenu.h`'s calls are in the API list. |
| 1.1.6 | 1.16.7 | Builds on a PC with `-DAGENT_HOST` (no change on the Wii), so `agent.c` and `overlay.c` have behaviour tests against a libogc stub (`tests/host/hbc_agent_host/ogc_test.c`). |
| 1.1.5 | 1.16.6 | DEV > Info names a vWii a Wii U with AHBPROT closed too, by its Wii Menu version. |
| 1.1.4 | 1.16.5 | A slot menu's item press goes through one helper (no change an app sees); `mkfont.py` stops when a glyph's value does not fit its `ov_glyph` field; the cost table says the overlay keeps 60 fps only while no remote points at the screen. |
| 1.1.3 | 1.16.5 | An HBCS or HBCH reply that would not fit ends at its last whole member, with `"truncated":true`, so it still parses. |
| 1.1.2 | 1.16.5 | This README only: the D-pad and the pointer, and IR without remote handles. |
| 1.1.1 | 1.16.5 | The app's output is copied for the Log page only while DEV is open and only after the app wrote more, not 8 KiB with interrupts off every frame. |
| 1.1.0 | 1.16.5 | The GameCube, Classic and Nunchuk sticks move the overlay's highlight ([Pointer and D-pad](#pointer-and-d-pad)). |
| 1.0.9 | 1.16.5 | Leaves for HBC when the overlay's System Menu, Restart or Power off could not reset the Wii, instead of stopping on a black screen; says so when Find's chime cannot start; ends a calibration left running when the overlay closes. |
| 1.0.8 | 1.16.5 | `hbc_agent_home_fb()` returns `-EINVAL` when a lent framebuffer is the one on screen, which the overlay would have drawn its menu into. |
| 1.0.7 | 1.16.5 | Overlay code nothing called is gone (no change an app sees). |
| 1.0.6 | 1.16.5 | A HOME overlay toast of up to 63 characters shows whole. |
| 1.0.5 | 1.16.5 | The first of Reset and Power counts when both are pressed. |
| 1.0.4 | 1.16.5 | Resets through STM, then `HW_RESETS`, when the reset libogc tried in `hbc_leave()` returns (the overlay's System Menu, Restart and Power off). |
| 1.0.3 | 1.16.5 | No monitor before `hbc_agent_init()` (`hbc_agent_alive()` then does nothing); a slot menu's count kept to 0-12; the log ring written with two copies. |
| 1.0.2 | 1.16.5 | An HBCS, HBCH or HBCL reply that would not fit its buffer is cut instead of written past it (a long app name, four remotes). |
| 1.0.1 | 1.16.5 | libogc2's thread priorities above 127 in the kept log. |
| 1.0.0 | 1.16.5 | A version number; `-lm` on the link line; `examples/minimal`. |
| (none) | 1.5.0 to 1.16.4 | The agent before it had a version. |

## Licence

The agent is built from HBC's own sources, so it is **GPL v2 or later**, like
HBC. An app that ships with it linked in must be GPL-compatible. Otherwise
keep the agent in development builds only, for example behind an `#ifdef`.
`hbc_netlog.h` is public domain and can go into any app.
