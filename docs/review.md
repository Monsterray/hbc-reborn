# Project review

How hbc-reborn is reviewed, what is still open, and where each release's evidence is.

- **Open items** are here: work noted for later, with what triggered it.
- **Findings and hardware results** for each release are in [history/](history/), one file
  per minor version, newest first.
- **A short list of changes** per version is in [CHANGELOG.md](../CHANGELOG.md).

Record a finding as trigger, effect, smallest safe fix, and the check that shows the fix
works, in the history file of the version that fixes it.

## Plan

Review each subsystem in this order. For every finding, record the trigger,
effect, smallest safe fix, and a check that can show whether the fix works.
Prefer repair to removal. Rank confirmed defects before cleanup and future
work.

| Subsystem | What to trace | Check |
| --- | --- | --- |
| Build and dependencies | Tool versions, paths, generated files, and clean builds | Build the DOL and retail WAD from a clean tree on current devkitPro |
| Startup and loader | Linker entry, memory layout, IOS handoff, DOL/ELF loading, and failure paths | Inspect the matching ELF; boot the DOL in isolated Dolphin and on a dev Wii when needed |
| Channel services | App discovery, XML, SD/NAND access, themes, network, and Wiiload | Exercise valid and malformed inputs; inspect the latest Dolphin boot log |
| UI, media, and language | Assets, rendering, input, audio, translations, and banner data | Build assets; inspect the menu and launch flow in Dolphin |
| WAD and Python tools | Python 3 paths, archive sizes, content hashes, ticket/TMD data, and secret handling | Build with a private common key; decrypt and compare both content hashes |
| WiiPAX and Wiiload | Host-tool bounds, formats, transfer errors, and platform assumptions | Build and run focused format/transfer checks |
| Documentation and release | Contributor steps, version fields, ignored artifacts, and test limits | Follow README on this Mac; verify Git excludes keys and generated files |

Use the Wii64 project's Dolphin workflow as a reference for an isolated
profile, the latest boot segment, and guest fault addresses. A WAD build check
does not prove that the WAD is safe to install on a real Wii.

## Open items

### A USB keyboard library that works

The USB keyboard (1.14.6, PR 15) works since 1.14.8 only because HBC stopped
using libogc's libwiikeyboard, which failed on the bench Wii:

- It opens only the first boot keyboard interface. The bench's Chicony
  (04f2:0841) lists its silent one first, so it never typed.
- `USBKeyboard_Scan` blocks in IOS until a key report, so a shutdown that waits
  for the reader hangs until a key is pressed.
- The caller must have run `USB_Initialize`, and nothing says so.
- No SET_IDLE, no hot-plug notice, only polling.

`channel/channelapp/source/keyboard.c` works around all four: it reads every
boot keyboard interface with async interrupt requests and cancels them at
shutdown. Either turn that into a USB keyboard SDK in `sdk/` (key events
with modifiers, repeat and layouts, and a core tested on the PC as the other
SDKs have; `sdk/kbd`, the software keyboard's core, names a USB keyboard as
a backend it could take), or send libogc a fix PR that makes libwiikeyboard
as robust. Then HBC and other apps can use it.

### The SD card is not found again after both devices were out

`tests/wii/wii_replug.py` on the dev Wii, HBC 1.15.21 (job
20261109-095750-d23029): steps 6 and 8 failed, the other six passed. Both
times the SD card and the USB drive were out together, then the USB drive went
back in first (it takes the app list) and the SD card after it, fully seated.
For 3 minutes `ls sd:/` gave errno 19 (ENODEV) and status listed only `usb`,
with nothing under `unmountable`, so HBC's mount never reached the FAT step.
Steps 1-2 (SD out and back in while USB holds the list) worked; the
difference is that while both were out, the scan retried `_mount` on each
device every second. libogc 3.1's `sdio_Startup`/`sdio_Deinitialize` close
their handle on every failed start, so a leak there is not the cause. Not
known whether builds before 1.15.21 do the same: no earlier build ran these
steps on a Wii. Trigger: before the next USB or SD change, rerun steps 5-6 with
HBC's log on (`hbc.py log`) to see what `app_entry_mount_for` and `sdio_Startup`
answer, and on 1.15.20 to tell a regression from an old bug.

Seen at the same time: the call log in `hbc.py status` keeps every call made
before the first frame, and the start-up's "sd inserted" polls fill nearly all
96 slots, so almost nothing from later in a run is kept. Its thread names come
from LWP ids, which a later thread can reuse ("sd inserted" was named
`usbguard`).

### A card pulled while an app's dialog is open

`app_entry_scan` takes `AE_ACT_REMOVE` and `AE_ACT_ADD` only while the app list
is the view. If the SD card is pulled with an app's details open, the removal
waits. When the card comes back, `app_entry_load_all` frees the entries on the
scan thread, while the dialog may still hold one. Found while reading the code
for the replug tests (1.15.21); not seen on a Wii. Test: pull the SD card with
an app's details open, plug it back in, then close the details.
`tests/wii/wii_replug.py` starts on the app list, so it does not cover this.

### Port 4299 goes dark for about 2.5 minutes (IOS)

On real Wiis (devwii and lrwii, every HBC build including 1.16.0), IOS's TCP
stack sometimes stops answering SYNs and FINs on port 4299 for 108-190 s while
ping works and HBC keeps running and calling `net_accept`. Rapid HBCS/HBCV
requests trigger it with or without a popup; slower polling (`hbc.py` since
1.16.1) makes it rare, not gone. Parked 2026-11-10 (Monty). Evidence and
ideas for a networking cIOS: [research/ios-tcp.md](research/ios-tcp.md);
reproduce with `tests/wii/wii_port_outage.py`. Next step: an elevated
`pktmon` capture during an outage.

### Wi-Fi does not rejoin after an app returns (issue 27)

Matt reports that after an app goes back to HBC, IOS58's Wi-Fi sometimes does
not finish joining: NCD's link goes to 4 about 60 ms after `net_init`, every
socket gets `-ENETRESET` about 1.25 s in, and only a fresh IOS brings it
back. That happened on 8 of 20 returns on one of his Wiis (static IP) and 1
of 20 on the other ([issue 27](https://github.com/Monsterray/hbc-reborn/issues/27)).

Not seen here, 2026-11-13, on HBC 1.16.1: 20 agent_app launch-and-return
rounds on each of lrwii (back in 15.6-27.5 s) and devwii (9.3-16.6 s), no
loss. Every round had `net_starts` 1, no `tcp_last_failure`, and `init_ms`
about 950, so HBC's own start never retried or timed out.

Update 2026-12-24: [research/wifi-joins.md](research/wifi-joins.md) has a second,
different fault (link up, no address) and `tests/apps/netprobe`, which tells
them apart.

HBC never reads NCD's link status itself; libogc's `net_init` samples it once.
Two leads, each needing a Wii that shows the fault: (a) libogc's private
`_init_busy` flag is the only thing that stops a restart in the same HBC
after an in-process IOS reload; (b) WiiConnect24 (KD) reconfigures the
interface about 1.25 s after the reload. Next step: Matt's
`sd:/hbc-network.log` for failing rounds, and his Wii's network and WC24
settings, before deciding between a fix and a rebuild of the network start.

### Moving past libogc 3.1.0 (issue 26)

HBC stays on libogc 3.1.0 until a libogc release has both fixes from its
master: `ef718e2` (`WPAD_Shutdown` frees the Wii Remotes before
`BTE_Shutdown`, docs/history/1.13.md) and `7d4b8b3` (a thread that exits
while it owns the FPU). Then, in one change on that release:

- `wpadqueue.c` and its `-Wl,--wrap=wiiuse_init_cmd_queue` go. libogc 3.2
  made `wiiuse_init_cmd_queue` return `int` and allocates the queues itself;
  our `void` wrapper makes `wiiuse_init` read junk, so no Wii Remote connects
  ([issue 26](https://github.com/Monsterray/hbc-reborn/issues/26)). Check
  with `tests/dolphin/dolphin_wpad_queue.py` and a Balance Board on a Wii.
- `fpurelease.h` stops doing anything from that release on, rather than
  having its 3.1 guard widened.

Decided 2026-11-13 (Monty): no version guard in `wpadqueue.c` before then.
Trigger: a libogc release after 3.2.1.

### HOME overlay speed with a pointer on screen (hbc_agent)

Deferred from the overlay audit of the 1.16.5 SDK clean-up (2026-12-08); not
measured on a Wii yet.

- **P1, every frame redrawn while pointing.** `ov_changed` hashes the pointer's
  position, and IR jitter moves it a little every frame, so with a remote
  pointing at the screen every frame is a full `ov_dim_copy` plus `ov_draw`
  instead of nothing. Fix to try: keep the dimmed frame per dim level (only
  the open animation and the menu change it), so a changed frame is a memcpy
  and the draw.
- **P2, the pointer sprite.** `ov_sprite_at` walks radius 67 around each hand
  (the cursor is 38x54): about 18,225 pixels per hand, each with two `floorf`
  and an `ov_rgb` call. Fix to try: bound the loop by the rotated box and
  convert the sprite to YUV once.
- **No time budget.** `tests/wii/wii_overlay_speed.py` opens the overlay with
  HOME only (no pointer, since `hbc.py key` cannot point) and prints HBCS
  `"overlay"`; it asserts nothing (a budget would be `max_us` < 16,667).
- **The shape, counted on the PC (HBC 1.16.7).** `tests/host/test_hbc_agent.py`
  `OgcHostTest.test_cost` runs the real overlay against the libogc stub: 60
  settled frames with no pointer draw nothing; 60 with a remote pointing (one
  pixel of jitter) draw all 60, each a 614,400-byte dim copy and an
  18,225-pixel sprite walk. It counts work, not time; a fix for P1 or P2
  changes its expected numbers.

- **Measured on devwii (2026-12-09, a test DOL at HBC 1.16.7+25.g1200e65,
  three openings each; jobs 20261209-132047-00f643 and -132534-b39036).**
  No pointer: 20-21 frames drawn per opening, `avg_us` 7,209-7,306,
  `max_us` 7,593-9,126, `dim_us` ~5,790, `draw_us` ~930. Monty holding a
  Wii Remote at the screen: every frame drawn (211 of ~252 loops),
  `avg_us` 9,414-10,459, `max_us` 10,565-12,603, `dim_us` ~5,790, `draw_us`
  3,087-4,122 (P2's sprite walk is the ~3 ms difference). `slow_loops` 0 and
  `loop_max_us` 16,685 (the vsync) in every run: the overlay holds 60 fps
  with a pointer, with about 4 ms to spare at its worst.

So P1 and P2 cost time but drop no frames. Trigger: an overlay report of
dropped frames or stutter, a change that adds drawing to the overlay (the
4 ms margin), or the next change to `ov_changed`, `ov_dim_copy` or
`ov_sprite_at`. Then fix P1 first, then P2, each with `wii_overlay_speed.py`
before and after (pointing and not), and give it a budget of `max_us` <
16,667.

### Tests and checks the 1.16.5 hbc_agent clean-up left

- **`ov_font.h` no longer matches `mkfont.py`.** Regenerating it with Pillow
  12.3.0 (2026-12-08) changes 55 glyph rows, nearly all an advance one pixel
  narrower (`'-'` 5 to 4, `'&'` 8 to 7); the committed file is from HBC 1.7.2.
  Nothing checks the two agree. `mkfont.py` now stops when a value does not fit
  its `ov_glyph` field (`off` past 65,535). Trigger: the next font or pointer
  change; regenerate then, look at the overlay preview
  (`tests/host/overlay_preview/preview.py`) before and after, and add a check
  that `mkfont.py`'s output matches the committed file.
- **Source-text tests: done in HBC 1.16.7.** `tests/host/hbc_agent_host/ogc_test.c`
  builds `agent.c`, `overlay.c` and `sysmenu.c` on the PC against a libogc stub
  (`ogc/ogc_stub.h`), with MEM1 and MEM2 mapped at their Wii addresses (not on
  macOS, which skips it). `test_hbc_agent.py`'s `OgcHostTest` replaced the text
  checks with behaviour tests (no monitor before init, the Exit fallback, the
  Find toast, a calibration ended at close, every `ov_ext` field set); each
  fails on the code without its fix. Only `ov_draw.h`'s "every call has a
  caller" stays a text check: it is a property of the source.

### Tests the 1.16.5 mii and mboard clean-up left

- **examples/draw has never run.** CI builds it, but nothing has drawn a Mii
  with it. It needs a Dolphin frame-dump smoke test with the user's own
  RFL_Res.dat (and bodies) on an emulated SD card, no Nintendo data in git:
  boot examples/draw, dump a frame, check a Mii is in it. Trigger: the next
  change to miidraw.c's drawing, or the next Dolphin round.
- **The body fuzz on synthetic data** (test_miidraw.py's test_body_fuzz)
  reaches the BRRES and MDL0 parsers, but the synthetic body has no
  animations (CHR0) or materials; test_body_fuzz_real covers them only with
  `MII_REAL_BODIES`. Trigger: a change to miibody.c's animation or material
  parsing: add them to the test's `body()` first, or run the real fuzz.
- **The recording GX models only the registers the drawing leaves set.**
  Since 1.16.7 test_miidraw.py's MiiGXTest builds miidraw.c, miibody.c and
  miifx.c's Wii code against `tests/host/miigx_host`'s GX (`gxrec.c`): each
  setter keeps libogc's copy and sends from it, display lists record what is
  sent and `GX_EndDispList` puts libogc's copy back, the TEV order and
  konstant selects send stages 2n and 2n+1 together (with the swap tables'
  entries in the same registers), and a list called replays its writes.
  Drawn twice with the app's TEV stage 1 changed between (the whole Mii, the
  head alone, head levels 0 to 2, on a body, with faces the GPU draws), every
  register it keeps (TEV, blending, Z, culling, the current matrix, vertex
  descriptors, channels) ends as libogc thinks; without `draw_head`'s
  stage-0 order after its last list, TREF0 differs. It also checks the TEV
  set-up (stages, swap tables, konstant selects) each primitive is drawn
  with: `mii_model_make_faces`'s parts, what it leaves for the drawing after
  it, and `mii_fx_draw`'s particles from a synthetic effect after the app
  set stage 0's select. It does not model textures, vertex arrays and
  formats, the XF matrices' contents, TEV colours and konstants, libogc's
  dirty flags (state sent at the next primitive rather than at once), or
  the paths it does not draw (`mii_icon`, captures). Trigger: a GX bug in
  one of those; then model that state in `gxrec.c` and draw that path in
  `main.c`.
- **mboard's Wii half on the PC: files, not IOS.** Since 1.16.7
  `tests/host/mboard_host/wii.c` builds mboard.c's libogc half against a
  stub (`ogc_stub/gccore.h`) whose IOS files are a temporary folder's, and
  test_mboard.py runs `mboard_post`, `mboard_post_msg`, `mboard_send_msg`,
  `mboard_mii` and `mboard_log_play` (AHBPROT open and closed) there: the
  NAND paths, KD's suspend, resume and send-now, one seek per `mboard_io`
  call with 8 KiB transfers, the bytes against the PC's cores, the play
  log's console ID and `rfl_isolated`. Not covered: the `mboard_friend_*`
  calls (`fl_do`), `fs_permissions`' patch of IOS's FS module (the stub's
  low memory holds no IOS, so nothing is patched), KD's time difference in
  `utc_now`, and IOS's own answers (a seek past the end, error codes, cache
  and alignment); those run only in `tests/dolphin/dolphin_mboard.py` and
  on the bench Wii. Trigger: a bug in one of them; then add the call to
  `wii.c` and a test beside the others.

### HBC's Mii on the Mii Channel's timing (1.16.6): only a screen can tell

Drawing 2.1.0 moved `avatar.c` onto the Mii Channel's rates, cues and faces.
Since 1.16.7 `avatar.c` itself runs on the PC (`tests/host/test_avatar.py`,
`tests/host/avatar_host`: a fake clock, a body built by hand, effects that
print their names) frame by frame, so what it does with them is tested, not
read from its source: each animation's frames a frame at two heights (Walk
1.45 and Run 2.2 times the speed, the rest 1), each cue's effect once in the
frame that passes it, Run begun over in and after its first lap with no
stray step (audit F1), the face's mode for each animation and the
expressions it shows, zzz started and stopped, talk's balloon at once then
every 100 to 200 frames, the poof for another Mii, only the head's effects
on the playground's icon, and an animation going on across the hourly clock
restart (it stopped at frame 0 before 1.16.7). What still only a screen
shows is how these look (2026-12-08 audit 3fb9bc2e):

- **Landing dust.** HBC's own landing check is gone, so only the slaps the
  channel cues (`bodySlap_00`, `bodySlap_03`) and `bodyGetDown` puff smoke;
  `bodySlap_01`, `_02`, `_04`, `_05`, `_06` and `bodySlip_01` land with
  none.
- **Faces on slaps and slips.** They blink, as the channel does, in place of
  HBC's old anger and surprise.
- **The `bodyTalk_01` balloon** comes at random (past 100 frames 1 in 100 a
  frame, at 200 at the latest), not at fixed frames.
- **Walk and Run speed by height**: a tall Mii steps more slowly; the feet
  may slide.

Trigger: the next Dolphin round on the avatar: play each with `hbc.py anim
NAME` and look at a frame dump (where the dust is, the feet at a tall Mii's
Walk and Run).

### MEM1 is nearly full (#73)

At 1.16.14+26 `.bss` ended at 0x8179e540. After libogc's 64 KiB kernel heap and
zlib's 320 KiB pool that leaves 2736 bytes of MEM1, so the next 3 KiB of code,
data or `.bss` move the pool to MEM2. HBC still starts then
(`tests/dolphin/dolphin_bss_sweep.py`), but zlib is slower: on the Wii inflate
ran 25% and level 1 deflate 14% faster with its state in MEM1. The build warns
under 16 KiB. Do something when it says the pool goes to MEM2:

- shrink the pool: `zmem.c` says level 1 deflate needs about 262 KiB of the 320,
  and HBCS `zlib_peak` shows what a transfer really used;
- or move large `.bss` arrays the CPU seldom touches to MEM2 (`make memmap`
  lists them). The GX FIFO must stay in MEM1.

### More keyboard keys

The keyboard works but needs a lot more bindings to feel right (Monty,
2026-11-02). The HOME menu inside apps does not read it yet.

### From the first review (1.1.x)

Carried over from the 1.1.x review and not re-checked since; some may be done.

1. Add malformed ELF/DOL and XML runtime regression inputs, plus a durable
   forced-short-write Gecko check. They should fail cleanly and keep a normal
   DOL launch working.
2. Port the auxiliary PyWii inspection and disc tools to Python 3 when they
   are needed. The documented retail WAD path already runs under Python 3.
3. Add an isolated Dolphin smoke-test helper for the channel DOL and installed
   WAD. Record or inject two GameCube A presses one second apart to select and
   launch the exit-test app; macOS keyboard injection did not work in the
   current window. Verify app return to the installed WAD before a real Wii
   test.
4. Record supported devkitPro package versions in a repeatable build check.
   Current validation is on Windows 11 with devkitPPC r51-1 (gcc 16.2) and
   libogc 3.1.0 (pinned: CONTRIBUTING.md), and CI's
   `devkitpro/devkitppc:20260503` image; `fpurelease.h` refuses any libogc
   but 3.1.

## Findings by release

| Version | Sections | Range |
| --- | --- | --- |
| [1.16](history/1.16.md) | 13 | 1.16.0 to 1.16.13 |
| [1.15](history/1.15.md) | 15 | 1.15.0 to 1.15.21 |
| [1.14](history/1.14.md) | 17 | 1.14.0 to 1.14.31 |
| [1.13](history/1.13.md) | 2 | 1.13.0 |
| [1.12](history/1.12.md) | 3 | 1.12.0 to 1.12.2 |
| [1.11](history/1.11.md) | 10 | 1.11.0 to 1.11.10 |
| [1.10](history/1.10.md) | 23 | 1.10.0 to 1.10.26 |
| [1.9](history/1.9.md) | 10 | 1.9.0 to 1.9.9 |
| [1.8](history/1.8.md) | 10 | 1.8.0 to 1.8.9 |
| [1.7](history/1.7.md) | 7 | 1.7.0 to 1.7.6 |
| [1.6](history/1.6.md) | 2 | 1.6.0 to 1.6.2 |
| [1.5](history/1.5.md) | 1 | 1.5.0 |
| [1.4](history/1.4.md) | 2 | 1.4.0 to 1.4.1 |
| [1.3](history/1.3.md) | 2 | 1.3.0 to 1.3.1 |
| [1.2](history/1.2.md) | 2 | 1.2.0 to 1.2.2 |
| [1.1](history/1.1.md) | 3 | 1.1.7 to 1.1.9 |
