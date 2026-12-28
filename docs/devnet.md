# Developer network protocol

HBC listens on TCP port 4299 while its menu is shown. Besides Wiiload
uploads, it answers a few developer requests that make testing on a real
Wii faster. `tools/hbc.py` implements the client side; this page is the wire
format for other tools.

It also answers one UDP query on port 4299, so a PC can find it without
knowing its address: see [Discovery](#discovery-hbcu).

## Access

HBC answers only hosts on its own `/16` network, as it always has for
Wiiload. Wiiload already runs any code a LAN host sends, so these requests
add no new privilege; do not expose port 4299 beyond your LAN. The same goes
for `HBCN`: any host on the `/16` can point the next app's log output at
itself, just as it could send that app in the first place.

HBC waits at most 2 s for a request's 16-byte header after accepting a
connection, and ends a request as soon as IOS reports the connection closed.
IOS usually does so at once, but sometimes reports a closed socket only as
"readable" with no data until that limit, so a client that connects and
closes without sending anything costs between nothing and 2 s.

## Framing

Every request starts with a 16-byte header whose first four bytes select the
request. Integers are big-endian. One request per connection; HBC closes the
connection after its reply. A probe must send a header: a bare
connect-and-close costs up to 2 s (see above).

Replies to `HBCS`, `HBCF` and `HBCN` start with an 8-byte header:

| Offset | Size | Field |
| --- | --- | --- |
| 0 | 4 | status: 0, or a negative newlib `errno` |
| 4 | 4 | payload length |

Error numbers are newlib's, not the host's: for example `EBADMSG` is 77 and
`ENOSYS` is 88. `tools/hbc.py` has the table.

## Requests

| Magic | Header bytes 4-15 | Payload | Reply |
| --- | --- | --- | --- |
| `HAXX` | Wiiload 0.5 upload | data, then arguments | none |
| `HBCV` | zero | none | NUL-terminated version string (no reply header) |
| `HBCS` | zero | none | JSON status |
| `HBCF` | op (1), flags (1), path length (2), size (4), 0 (4) | path, then the data for a put | see below |
| `HBCN` | log port (2), zero | none | empty; sets the app log target |
| `HBCC` | zero | none | empty; forgets the reported crash (protocol 3) |
| `HBCA` | name length (u16 at 4), flags (u16 at 6) | the name, UTF-8, up to 63 bytes in all with an optional NUL and file after it | empty; the play log's name for the next Wiiload upload, kept 2 minutes (protocol 5). The receive dialog shows the file (hbc.py sends `<app>/boot.dol`) with the sender's address below, else the name; an older HBC reads the name alone. Flag 1 installs a ZIP upload without asking (protocol 6); the length may then be 0 |
| `HBCL` | zero | none | the kept log: `HBCL 1 <why> <uptime_ms> <app>\n` then the text; `ENOENT` when there is none (protocol 4) |
| `HBCM` | zero | none | HOME > HBC > Save Wii Menu art: copies the Wii Menu's `RFL_Res.dat` to `sd:/wiimenu/mii/RFL_Res.dat`, and (1.10.26) the Mii Channel's `maleBody.brres` and `femaleBody.brres` beside it (1.12.2: and its `effect_nigaoe.breff` and `.breft`, when it has them), and (1.16.2) the Wii Menu's `layout/common/cursor.ash` to `sd:/wiimenu/pointer/cursor.ash`, and its `sofkeybd.ash` and the system font `wbf1.brfna` to `sd:/wiimenu/keyboard` and `sd:/wiimenu/font`, and from the shared contents both regions' keyboard dictionaries (`eZTSystem*.arc`, `eZTNintendo*.arc`) to `sd:/wiimenu/keyboard/dict`, the HOME Menu library's content as `sd:/wiimenu/home/HomeButton.arc` and the globe `earth.brres.LZ` to `sd:/wiimenu/globe`, when found (the faces save without them; before 1.16.2 everything went to `sd:/mii`, and a save removes those old copies); the reply body is the message the toast shows, with status 0 or the error (HBC 1.10.20; [mii/README.md](mii/README.md#the-face-models-rfl_resdat)) |
| `HBCX` | zero | none | empty; an [agent](#in-app-agent) app then exits to HBC (protocol 3) |
| `HBCH` | pages (u16 at 4: bit 0 System, 1 Video, 2 Storage, 3 USB, 4 Network; 0 for all) | none | JSON: the hardware and settings DEV > Info shows, `{"System":{"Console":"...",...},"Video":{...},"Storage":{...},"USB":{...},"Network":{...}}` (HBC 1.9.6 and its agent). In an app that never started libogc's USB, the USB page starts it and leaves it running. |
| `HBCD` | name length (u16 at 4) | the name, up to 23 bytes | empty; the avatar plays the Mii Channel body's animation of that name once (`hbc.py anim`; `EINVAL` for a bad length) |
| `HBCG` | light (4), pin (5), face size (u16 at 6), edges (8); 0 keeps each | none | empty; sets the avatar for comparing looks and timing until HBC restarts (`hbc.py avatar`): light `i`, `m` or `s` (sdk/mii's `MII_LIGHT_ICON`, `_MID`, `_SOFT`, HBC's), pin `p` holds the Mii as it is, `r` runs it again, face size 32 to 256 builds the face texture again at that side, 1 the size sdk/mii picks for it on screen (HBC's), edges `s` smoothed (`mii_smooth`), `j` drawn in place (HBC's); `EINVAL` for a bad value. `avatar` in the status shows them |

### Status

```json
{"version":"1.4.0","proto":2,"ios":58,"ios_revision":6175,"ahbprot":true,
 "arena1_free":0,"arena2_free":50599776,"heap_free":116032,
 "tcp_stack_used":2824,"tcp_stack_size":8192,"init_ms":968,"scan_ms":300,
 "ip":"192.168.8.213","apps":14,"device":"sd","inserted":["sd"],
 "log":"192.168.8.147:4405",
 "last":{"op":"p","bytes":5328444,"wire":2663251,"ms":3674,
         "net_ms":1881,"disk_ms":3292,"cpu_ms":164}}
```

`proto` is 11 when the file op `F` (a device's size) exists, 10 when the file op `H` (card hash) exists, 9 when the file op `E` (tree and pattern delete) exists, 8 when the file op `A` and every FAT attribute in a listing exist, 7 when the file op `R` (rename and move) exists, 6 when `HBCA` takes flags and `upload` exists, 5 when `HBCA` exists, and 4 when `HBCL` and the crash fields
`kind`, `code` and `reason` exist. It is 2 when the framed ops below exist, and 3 when `HBCC`, the
`crash` field, and the in-app agent's `HBCX` exist. A reply that would not fit
its 24 KiB buffer ends at its last whole member with `"truncated":true`
(HBC 1.16.6 on, as the agent's), so it still parses; `ehci` and `calls`, the
last members, drop or cut their own lists first. `device` is the mounted device
that file requests can use; `inserted` also lists devices that were present
at the last device poll. `last` describes the most recent file transfer:
bytes on the network, and time the Wii spent on Wi-Fi, SD, and zlib/CRC.
Network and SD overlap in framed transfers, so their sum can exceed `ms`.
`arena1_free` and `arena2_free` are the MEM1 and MEM2 that libogc's arena
still has unclaimed (`SYS_GetArena1Size()`, `SYS_GetArena2Size()`), not free
memory in an app's own heap: an app that built its heap from the arena shows
little here with most of its heap free. They were `mem1_free` and
`mem2_free` before 1.10.7. HBC's own `arena1_free` is 0 since 1.16.15: its
heap is in MEM2 only. `heap_free` is newlib's free heap, `tcp_stack_used` is the
loader thread's stack high-water mark, `init_ms` is the time from HBC's
`main()` to its menu, and `scan_ms` is the last full app scan. `net_starts`
counts the times the network came up since HBC started (HOME > HBC > Restart
network adds one). `transfer_style` is how this start shows a file name too
long for the on-screen transfer line: `scroll`, `bounce` or `truncate`,
picked at random; `HBCT` with the name in header bytes 4-15 forces one until
HBC restarts (`hbc.py transfer-style`). `net_hang` is what a network that
fails to start twice in a row, or hangs inside IOS, does: `reload` (the
default since 1.16.15: HBC reloads the installed channel once, when nobody is
using the menu) or `wait` (the menu carries on and only tries again; after a
hang the network is off until HBC starts again); `HBCR` with `r` or `w` in
header byte 4 sets it, saved when HBC next exits or launches an app (`hbc.py
net-hang`). See [A network that does not start](#a-network-that-does-not-start). `startup` lists the startup steps as `"name":ms`, the time since
`main()` at the end of each, in the order they finished; `playtime_cleared`
(or `playtime_failed`) is the background write that clears the Wii Menu's
play record, and `first_frame` the menu's first frame. `uptime_ms` (1.16.1) is the
time since then, as an agent's: `hbc.py send` takes a smaller one than its own
wait for a new HBC, an app that ran and came back. `calls`, `usb_stuck`,
`usb_unplugged`, `replug_needed` and `remotes_off` are described under
[Start-up calls](#start-up-calls) and [Stuck USB](#stuck-usb). `zlib_mem`
says where the zlib arena landed (see Performance), `zlib_peak` is the most
of it one stream has used, and `zlib_heap` the largest zlib allocation that
did not fit and went to the heap (0 if none). `mem1_unused` (1.16.15) is the
MEM1 nothing uses, in bytes: what is left after `.bss`, libogc's 64 KiB kernel
heap and, when `zlib_mem` is `MEM1`, the arena. `tcp_last_failure` records
what IOS returned during the last receive that failed: `r<n>` per `net_read`
result, `p<events>/<result>` per poll, then the reason. `net_longest`
(1.16.1) is the longest single call HBC's network thread has made into IOS
since it started, `{"op":"accept"|"read"|"write"|"poll"|"close"|"listen"|"address"|"discover","ms":N}`,
and `accepts` how many connections that thread has accepted; a call over 5 s
is also written to the log (`Network: write took 190000 ms`). A call that
sits for minutes keeps HBC from accepting, and the port goes quiet while
ping still answers. `crash` is `null`,
or the crash an agent app reported before it returned to this HBC (see
[Crash reports](#crash-reports)).

`avatar` is the Mii beside the app list (source/avatar.c): `state`
(`loading`, `ready` or `none`), the Mii's `mii` name and `slot`; averaged
over 64 frames, `frame_us` (the CPU's time for posing and drawing it),
`draw_us` (of it, the drawing's GX calls), `gpu_us` (the GPU's time for its
`mii_draw`, from sdk/mii's `mii_gpu_ticks`) and `interval_us` (the time
between frames); `light` (`icon`, `mid` or `soft`, HBC's), `pinned` (held
by `HBCG`), `mask` (the face texture's side) and `smooth` (its edges drawn
with `mii_smooth` this frame; then `draw_us` and `gpu_us` are the capture's
and its texture's draw). `frames` counts its frames, `bad` the frames whose
posed body had a wild vertex (`bad_at` the first), `anim` the animation
shown and `anims` its body's animations (`hbc.py anim`, `HBCD`).

`usb_drives` has one entry per USB slot (`usb`, then `usb2`): its drive's
`vid`, `pid`, `lun` and whether it runs at USB 2 speed, or `why` there is
none ("no mass storage device", "could not open it", "no 512-byte-sector
LUN", ...). `write_ms` is its slowest write since it was opened, and `fail`,
once a read or write failed, the last one that did: `op`, `code` (libogc's
`USBSTORAGE_` error or IOS's), `ms` and `sector`. `unmountable` maps a device that was there but held no volume HBC
mounts to what its first sector holds, for example `"usb":"GPT: 1 EFI 2
NTFS"`.

`app_list` is the app list as the menu last drew it: `sort` (`name`,
`date` or `custom`), `order` (folder names, as many as fit in 640 bytes),
`slides` (times it slid to a page: start, page turns, a new sort) and
`reloads` (times it was rebuilt in place after file requests changed apps).
File requests that touch an app folder, or `boot.dol`, `boot.elf`,
`meta.xml`, `icon.png` or `theme.zip` at its top, reload that app once
file requests under the apps folder have been quiet for a second, on the
page shown; files deeper in the folder (an app's data) reload nothing but
still hold a pending reload back, so a folder's upload reloads once.

`upload` is `null`, or what became of the last Wiiload (or USB Gecko)
upload: `seq` counts uploads from 1, `result` is `launched`, `installed` (a
ZIP app; `text` is its folder), `theme`, `declined` (a ZIP nobody agreed to)
or `error`, with `error` a code (`read`, `receive`, `uncompress`,
`out_of_memory`, `bad_zip`, `not_wii_app`, `extract`) and `text` the message
HBC showed; `ago_ms` is its age. `hbc.py send` and `run` read `seq` before
an upload and wait for the next result, so they fail at once with HBC's
reason instead of waiting.

Every popup an upload can raise (the load errors, the ZIP question, the
update question) closes itself after 10 s, showing the count on its last
button: OK, or No for a question. Any button press stops the count, for
someone reading it. So a bad upload never leaves HBC waiting for a person,
and an automated test carries on.

#### Start-up calls

`calls` (source/bootlog.c) times the blocking IOS calls of start-up and of
the drive scan. `list` holds one entry per call, in the order they began:
`call`, `thread`, `in` and `out` in ms on the same clock as `startup`, and
the return code `rc`. `out` is `null` while IOS has not answered, so a call
with no way out names the one start-up waits on. `thread` is `main`, `net`,
`scan`, `kbd`, `avatar`, `play` or `usbguard` (the worker of
[sdk/usbguard](../sdk/usbguard/README.md)), else the thread id in hex.

The calls before the first frame are all kept; later ones reuse the oldest
finished slots (`total` counts every call, `dropped` the reused).

The `probe /dev/...` calls open IOS's NAND, ES, SD and network nodes right
after the video is up, without waiting: one with no answer shows that IOS
module is stuck before HBC asked it anything. USB gets no such probe (see
[Stuck USB](#stuck-usb)).

A call that took 50 ms or more logs a line to DEV > Log and `hbc.py log` as
it comes back. When the menu is not up 5 s after the start, HBC draws the
list on the TV (source/bootscreen.c) and redraws it twice a second, calls
with no answer on red, under the last start-up step and its time. The same
list comes back under "main loop stopped N s" when the menu, or the HOME
overlay, has drawn no frame for 20 s; the menu's next frame covers it, and
`hbc.py log` gets a line with how long it stood still. It cannot show when
every thread has stopped.

#### Stuck USB

A USB drive that a reset left mid-transfer can wedge IOS58's USB module
until it is unplugged. While USB requests wait there, every other IOS
request waits too: ES, NAND, the network, the Wii Remotes (Bluetooth is a USB
device) and `IOS_ReloadIOS`. So before anything else asks USB, HBC sends it
the requests `WPAD_Init` starts with, in its order: open `/dev/usb/ven`
(`probe /dev/usb/ven`), its version (`probe ven version`), open
`/dev/usb/oh1/57e/305`. They run on usbguard's worker and get 1.5 s in all
(source/usbstart.c). A USB 1.1 request alone is no test: it can answer while
the USB 2.0 side is stuck, and `WPAD_Init` then waits for the drive.

If they do not answer in time, `usb_stuck` is `true` and HBC starts without
USB drives and keyboards (startup mark `usb_stuck`). It then tries two ways
out, in order:

1. Unplug the drive in software. With AHBPROT, HBC disables every EHCI port
   that has a device (PORTSC, written directly, so it does not queue behind
   IOS), and the stuck request fails as when the drive is pulled. It waits up
   to 1 s for the request to answer. The calls list shows `ehci port N
   <portsc> disable` for each port, with the port's new value as `rc`, and
   HBCS `ehci` holds USBCMD, USBSTS and the async list address at each step.
   When the request answers, `usb_unplugged` is `true` (startup mark
   `usb_unplugged`): HBC stays on IOS58 with its Wii Remotes, and the drive
   is not seen at USB 2.0 until it is replugged.
2. Otherwise (no AHBPROT, no port with a device, or no answer) HBC reloads
   IOS80, whose USB has no EHCI driver and leaves the drive alone (startup
   mark `usb_stuck_ios`). The reload waits behind the stuck request too, until
   the drive is pulled.

`remotes_off` is `true` when neither worked: there are no Wii Remotes, only
the GameCube controller.

`replug_needed` is `true` while the stuck drive is still in. Only a pull or
a replug clears the drive (a port reset, a console reset or a power-button
restart do not while the Wii keeps USB powered), and an app that reloads IOS
hangs on it (d2x rc3 gives up with -101 after about 7 s, older cIOSes and
IOS58 do not). So while it is `true` a menu launch asks first ("Unplug it and
plug it back in, then press A"; Cancel has the focus, and either button goes
on once the drive is out), and a sent app is refused: the upload result is
`error` with the code `usb_stuck`. HBC takes the drive as out when a disabled
port shows a connect change or no device (disabling cleared the change); a
port that IOS re-enables does not count. After the IOS80 fallback no port is
known, so it stays `true`.

#### Test builds

Both build with `EXTRA_CFLAGS=-D...` and are for Dolphin or a bench Wii:

- `HBC_TEST_USB_STUCK`: the USB check says `usb_stuck` whatever USB answers,
  so HBC takes the paths above. In Dolphin no EHCI port has a device and its
  NAND has no IOS80, so the remotes stay off.
- `HBC_TEST_BOOT_STALL`: a start-up call named `test stall` that takes 12 s,
  so the TV list shows.
- `HBC_TEST_MENU_STALL` (Dolphin only, `tests/dolphin/dolphin_menu_stall.py`):
  the main loop stops for 30 s, 10 s into the menu; `=2` (its `--reset`) also
  presses RESET as it stops.

### Files

Paths are `<device>:/<path>` with device `sd`, `usb`, `usb2`, `carda` or
`cardb`. `usb` and `usb2` are the first two USB drives (HBC's own driver,
`usbmsd.c`, serves both at once); a request for `sd`, `usb` or `usb2` when it
is not the device the app list comes from mounts it then, and it stays
mounted. FAT and exFAT volumes mount, on an MBR or a GPT disk (on GPT, the
first partition that mounts, the EFI System Partition skipped). HBC
rejects paths containing `..`, `//`, a backslash, a second colon, or a control
character, and paths of 256 bytes or more.

| Op | Action | Reply payload |
| --- | --- | --- |
| `p` | framed upload of `size` bytes (at most 512 MiB) to `path.part`, then rename to `path`; parent directories are created | none |
| `g` | framed download; flags bit 0 allows zlib frames | reply header with the file size, then frames |
| `P` | protocol 1 upload of `size` raw bytes, as `p` without checks | none |
| `G` | protocol 1 download | the file |
| `L` | list a directory | `#list 2`, then a line per entry: `<d\|f> <size> <mtime> <attrs> <name>` (below); a listing that reached 256 KiB ends with `! truncated` |
| `S` | one file's or directory's entry | the same line, for that path |
| `C` | checksum a file | u32 size, u32 CRC-32 |
| `F` | the size of the device `path` is on; `size` bit 0 counts the free clusters (protocol 11, an agent's 5; HBC 1.16.15, below) | JSON: `{"total":BYTES,"free":BYTES,"cluster":BYTES,"counted":BOOL,"ms":N}` |
| `H` | hash a file, or every file in a folder's tree, as the card holds it (protocol 10, below) | `#hash 1`, then `f <size> <crc32> <rel>` per file and `d <rel>` per folder; `! truncated` at 256 KiB |
| `D` | delete a file or an empty directory: `ENOTEMPTY` for a folder that is not, `EACCES` for a read-only entry | none |
| `M` | create a directory and its parents | none |
| `A` | change FAT attributes: `size` bits 0-7 the values, bits 8-15 the mask of those to change (`r` 0x01, `h` 0x02, `s` 0x04, `a` 0x20; a mask bit outside those, or a `size` of 0x10000 or more, is `EINVAL`, and value bits outside the mask are ignored); a mask of 0 only reads (protocol 8, HBC 1.10.15) | the attributes after, as letters |
| `R` | rename or move: `path` is the source, `size` the length of the destination path, which follows it; flags bit 1 replaces a file at the destination (protocol 7, HBC 1.10.14) | the destination as it ended up |
| `E` | delete a tree or a pattern's matches (protocol 9; flags below) | u32 entries deleted; on a failure after deleting began, the status is the error and the payload is u32 deleted, u32 total (HBC 1.15.9) |

Op `F` mounts the drive first, as every op does in HBC. `ENODEV` means no
drive, or one without a FAT volume: HBCS `unmountable` then says what is on it
(its keys are devices). An app's agent answers `ENODEV` for a device the app
did not mount.

- **Where `free` comes from.** A FAT32 volume notes its free-cluster count in
  its FSINFO sector, and both FAT libraries believe the note when they mount.
  The note is wrong after an app that wrote and never unmounted, or that ran
  libogc2's libfat and asked for the free space (its `statvfs` reads the note
  again and drops its running count, and the unmount saves the old number).
- **Counting.** `size` bit 0 has the Wii read the whole FAT and answer what is
  there: 1.7 s for a 125 GB SD card, longer for a big USB drive, during which
  the Wii answers nothing else. The note is mended at the next write.
  `counted` is false when the count could not be done and `free` is the note.
- **The agent on libogc2** saves the running count to the note before it asks,
  so its own answers are right and leave the note right.
  At its start it also takes the read of the note out of libfat's `statvfs`
  (`devfile_keep_free_count`), so the app's own calls are right too. An app
  without the agent still has libfat's bug.

Op `E` takes flags in header byte 5: `0x04` deletes directories with
everything under them (without it a directory must be empty, else
`ENOTEMPTY`), and `0x02` makes the last path component a pattern, where `*`
is any run of characters, `?` one byte, and case is ignored, as on FAT. A
wildcard anywhere else in the path is `EINVAL`, and a pattern that matches
nothing is `ENOENT`. HBC walks the tree itself, so a recursive delete or a
`sync --delete` of a removed folder is one request instead of one per entry.
It counts every entry first, so a request that cannot succeed (`ENOTEMPTY`,
`EACCES` for a read-only entry, `EPERM`, `ENAMETOOLONG`, or `ELOOP` for a
tree nested more than 16 levels) deletes nothing; after that it deletes
files and then each emptied folder, and stops at the first error. A failure
after the deleting began (an I/O error, say) is sent with a payload of two
u32: the entries deleted so far and the total counted, and `hbc.py` says
"removed N of M before: <error>" and does not fall back to entry-by-entry
deletes. A failure before any delete (the checks above) has no payload, as
before; an older `hbc.py` ignores the payload of an error reply, and an older
HBC sends none, so either pairing works. Whatever
the client asks, HBC never deletes a device root or `<device>:/apps` itself,
however it is spelled (`sd:/APPS/`) or matched (`sd:/*`, `sd:/AP?S`): `EPERM`
(a `.` component is `EINVAL` in every request). The
menu shows "Deleting" with the name that was sent (the folder or the
pattern, not each entry) and a progress circle that turns while HBC counts
and then fills as entries go; a single `D` shows the name with the turning
circle. Each delete reopens the folder it came from, because removing
entries while libfat still iterated a folder left later file creation
hanging on a real SD card. An older HBC or app agent answers `E` with
`ENOSYS`, and `hbc.py` then deletes entry by entry (expanding patterns
itself); it does the same on `ELOOP`, and on `EACCES` with `rm --force`,
which clears read-only entry by entry. `hbc.py` waits up to ten minutes for
the reply, as nothing is sent until the delete is done.

After an upload, `hbc.py put` and `sync` ask for the file's checksum (`C`)
and compare its size and CRC-32 with what they sent; one that differs is
uploaded again, three times in all (`--no-verify` skips the check). Protocol 2
already checks each frame as it arrives, so this checks what the card gives
back. It reads through the Wii's cache: the card is not remounted first.

Op `H` (protocol 10) answers the size and CRC-32 of a file, or of every file
under a folder, read from the card itself. HBC mounts a second volume of
the same device for the request (`hbccard:`, at the sector the device's own
volume starts) with no sector cache, reads each file through it, and
unmounts it before replying, so no byte comes from what an earlier request
left in the FAT cache (libogc 3's volume keeps 4 pages of 64 sectors).
Nothing is written through that volume. Every device's sector reads and
writes take one lock per device, so the uncached volume and the cached one
never enter the driver at once. The reply lists, after `#hash 1`, one line
per file, `f <size> <crc32 as 8 hex digits> <rel>`, and one per folder under
the requested one, `d <rel>`, with `rel` relative to the requested folder
(a requested file is listed by its own name). A tree nested more than 16
levels is `ELOOP`; a reply that reaches 256 KiB ends with `! truncated`,
and the client asks for the files it misses one by one. A device root is
`EINVAL`, a device that is not mounted `ENODEV`. The SD Gecko slots
(`carda`, `cardb`) are `ENOTSUP`: a second volume there was never tried on
a Wii. HBC reads the whole tree
before it answers (about 10 MiB/s from the bench Wii's SD card, fact
`sd.appio.run-2026-10-03.2026-11-18-22` in wii-bench), so a client allows
for that. An agent app, or an HBC before protocol 10, answers `ENOSYS`.
`hbc.py move` uses it to check a copy on the PC against the card before it
deletes anything; where op H answers `ENOSYS` or `ENOTSUP` it downloads
every file a second time instead.

An entry line's `mtime` is the time the entry last changed, in seconds since
1970 by the Wii's clock: FAT keeps local time with no zone, and HBCS `time`
(the Wii's clock now) is read the same way, so a client lines the two up by
their difference (`hbc.py` does). `attrs` are the entry's FAT attributes as
letters, in this order: `r` read-only, `h` hidden, `s` system, `a` archive;
`-` for none. A directory's size is 0. Before 1.10.15 the field was only `r`
or `-`, from `stat`, which showed a read-only folder as writable on the bench
Wii. A client that looks for `r` in the field reads both. HBC before 1.10.6 listed only `d <name>` and
`f <size> <name>`, with no version line; that format is gone. The FAT layers
under HBC and the agent report these times (libogc 3's FatFs, libogc2's
libfat) but none can set them, so an upload's time is when the Wii wrote it.

### Attributes

HBC and the agent read and set FAT's attributes as Windows does, and keep
read-only as a normal file system does:

- **Writes.** A put over a read-only file is refused with `EACCES` before any
  data is read. A delete of a read-only file or folder is refused with
  `EACCES`, and of a folder that is not empty with `ENOTEMPTY`. FatFs gives
  `FR_DENIED` for both of those; HBC tells them apart. A rename keeps the
  attributes and is allowed, as on any FAT.
- **Reading** goes through libfat's `FAT_getAttr` on every libogc.
- **Setting** differs by libogc:
  - libogc2 and libogc 1.x write the attribute byte whole with `FAT_setAttr`,
    the directory bit passed back unchanged.
  - libogc 3.1.0's `FAT_setAttr` cannot clear a bit. It calls FatFs as
    `f_chmod(fs, path, 0xff, attr)`, so its argument is taken as the mask:
    `FAT_setAttr(path, 0)` changes nothing (seen in its disassembly).
  - There `devfile.c` calls `f_chmod` itself, with value and mask, on the
    FatFs object `FAT_setAttr` would use. It finds that object's offset in
    the device data in `FAT_setAttr`'s own code (`lwz rX,deviceData(r3);
    addi rY,rX,OFF`), and only when that code calls `f_chmod`. Otherwise
    clearing a bit is `ENOTSUP`.
- **Other volumes.** A volume without FAT attributes (or a device root) has
  read-only from `stat`, and op `A` with a mask there is `ENOTSUP`.

A put to a path ending in `/` is refused with `EISDIR`, and one larger than
the device's free space (plus a cluster: the upload is written beside the
file it replaces) with `ENOSPC`, both before any data is read; a write that
fails partway stops the receive at once. The reply then comes while the
client may still be sending: `hbc.py` checks for it before each frame, so
it reports the Wii's error rather than the reset that follows. After a put or delete
under `<device>:/apps/<name>/` on the mounted device, HBC reloads that app's
menu entry, so an uploaded app appears (and a deleted one disappears) at once.

Op `R` renames in place, so a file or folder of any size moves at once:

- **Into a folder.** A destination ending in `/`, or a folder that is there
  already, means "into that folder": the source keeps its name. The reply
  says where it ended up. Missing folders above the destination are made,
  as for a put.
- **Refusals.** Each leaves everything as it was:
  - `EXDEV`: the source and destination are on different devices. A move
    between devices is a copy and a delete, which the client does: `hbc.py
    mv` copies each file, checks its CRC-32, and only then deletes the
    source. It refuses first, before writing anything, a source with a
    read-only entry (which it could not delete afterwards) or a file over
    512 MiB (the upload limit). A copy that fails is removed again, and the
    source is kept. The copies are new files: new times, archive only.
  - `EEXIST`: something is at the destination, unless flags bit 1 asks to
    replace it. Even then only a file is replaced: a folder there gives
    `EISDIR`, and moving a folder onto a file gives `ENOTDIR`.
  - `EINVAL`: a folder moved into itself, a device root (`sd:/`) as the
    source, or a path the rules above refuse.
- **Case only.** A rename that changes only the case of the name (FAT does
  not tell `Boot.dol` from `boot.dol`) finds the source itself at the
  destination and goes ahead.
- **Apps.** Like a put or delete, a rename under `<device>:/apps/` reloads the
  app entries of both the old and the new name.

An HBC or agent from before op `R` answers `ENOSYS`, but without reading the
destination that follows the request, so closing on that unread data can
reset the connection before the answer arrives. A client checks first:
`proto` 7 or more in HBCS, or (for an agent, whose `proto` counts its own
changes) the version, as `hbc.py` does.

- **Names FAT reads as another.** FAT drops a name's trailing dots and
  spaces and folds case, non-ASCII included, so `x.txt.`, `x.txt ` and (for
  `Été.txt`) `été.txt` can all name one entry.
  - HBC refuses any path with a `.` component or a name ending in `.` or a
    space (`EINVAL`), as Windows does.
  - Before replacing or moving into what is at the destination, HBC asks
    whether it is the source itself: the same `stat` (type, size, time, and
    inode where the FS gives one) under a name that differs only in case.
    That is a rename, never a replace.
  - A folder is refused (`EINVAL`) when the destination, or any folder above
    it, is the folder itself, however it is spelt.
- **Replacing.** A read-only file at the destination is not replaced
  (`EACCES`), on every libogc.
- **Protected.** Neither a device root nor `<device>:/apps` itself is
  renamed (`EINVAL`), whatever the client.
- **Early answers.** An answer to op `R`, an early refusal included, comes
  after HBC has read the destination (one under 256 bytes, as any path is),
  so the client gets the answer rather than a reset.

If an app is launched from the Wii while a transfer runs, HBC stops the
transfer first (an upload's partial file is deleted), and only then unmounts
the card.

### Framed transfers

Ops `p` and `g` move data in frames of at most 64 KiB:

| Offset | Size | Field |
| --- | --- | --- |
| 0 | 4 | raw length, 1 to 65536 |
| 4 | 4 | wire length; equal to the raw length for stored data, smaller for one zlib stream |
| 8 | 4 | CRC-32 of the raw bytes |
| 12 | wire length | data |

An upload sends frames until their raw lengths add up to `size`. HBC checks
every CRC and answers `EBADMSG` if any frame fails, deleting the partial file.
A download ends with a terminator frame whose raw and wire lengths are 0 and
whose CRC field holds the read status (0, or a negative errno). The client
must check every CRC and the total length.

On the Wii, the loader thread handles the network while a worker thread
handles SD and zlib, passing four MEM2 buffer pairs through message queues.
IOS then services Wi-Fi and SDIO concurrently, and Broadway compresses while
the radio is busy. HBC compresses downloads with zlib level 1 and skips
compression for 8 frames after one that did not shrink. Transfers run above
the UI thread's priority; the thread mostly waits on IOS, so the menu keeps
drawing.

### Performance

Measured on the bench Wii (802.11g, IOS58) with `tests/wii/wii_netbench.py`:

| Data | Protocol 1 up / down | Framed up / down |
| --- | --- | --- |
| 4 MiB random | 0.93 / 0.57 MB/s | 0.90 / 0.60 MB/s |
| 4 MiB zeros | 0.95 / 0.56 MB/s | 4.19 / 4.86 MB/s |
| 5.3 MB ELF | 0.87 / 0.57 MB/s | 1.45 / 0.91 MB/s |

A back-to-back A/B on the bench Wii (three interleaved rounds) found no
difference between 1.3.0 and 1.4.0: ELF downloads 0.89 against 0.88 MB/s,
uploads 1.44 against 1.46. Single runs vary by 30% or more with Wi-Fi
conditions, so compare interleaved runs.

zlib's state lives in a 320 KiB MEM1 arena reserved at startup, because HBC's
heap is in MEM2. When `.bss` leaves too little MEM1 the arena goes to MEM2 too;
the build warns of that, and when under 16 KiB is left.
`tests/apps/membench` measured, on the Wii:

| | MEM1 | MEM2 | Locked cache, DMA from MEM2 |
| --- | --- | --- | --- |
| memcpy | 213 MB/s | 70 MB/s | |
| CRC-32 | 173 MB/s | 100 MB/s | 244 MB/s |
| inflate (state there) | 44.5 MB/s | 35.5 MB/s | |
| deflate level 1 / 3 / 6 (state there) | 7.9 / 6.3 / 3.3 MB/s | 7.0 / 5.7 / 3.1 MB/s | |

With the arena, a 5.3 MB ELF download spent 653 ms of Wii CPU instead of
729 ms. The frame buffers stay in MEM2: IOS DMAs them and the CPU streams
through them once. HBC does not use the locked cache: it would save about
30 ms of CRC per 5 MB, while taking half the L1 data cache from the menu
thread for the whole transfer.

Incompressible data is bound by the IOS network stack: about 1.35 MB/s
received and 0.63 MB/s sent. Larger IOS blocks helped (4 KiB to 16 KiB,
libogc's heap limit, raised uploads from 0.67 to 0.94 MB/s); socket buffer
sizes, blocking receives, and zlib level 6 did not. Before 1.3.0 the loader
slept 20 ms whenever IOS had no data ready and uploads ran at 0.62 MB/s.

### Network log

`HBCN` records the client's address and the given port in a 32-byte block at
`0x80002f20`, just past the reload stub's return-title words:

| Offset | Size | Field |
| --- | --- | --- |
| 0 | 4 | magic `HBCN` |
| 4 | 4 | version, 1 |
| 8 | 4 | PC IPv4 address |
| 12 | 2 | port |
| 14 | 2 | flags, 0 |
| 16 | 4 | magic ^ version ^ address ^ port |
| 20 | 12 | reserved, 0 |

Port 0 clears the block. The block survives the jump to the next app. An app
that includes [`sdk/hbc_netlog`](../sdk/hbc_netlog/README.md) and calls
`hbc_netlog_init()` connects to that address and copies `stdout` and `stderr`
to it, still writing to any console it set up first.

IOS clears low memory (`0x0` to `0x3fff`) whenever it boots a title, so the
block is gone once an app exits and the reload stub starts the installed
channel again (Dolphin's `IOS.cpp` `SetupMemory` models the same clear). HBC
therefore writes a copy of the block to MEM2 at `0x91800000`, reads it first
thing in `main()`, and restores the target from it. An app that happens to
use that memory costs only the copy, which its check word then rejects.

## A network that does not start

HBC waits up to 60 s for an address, then tries again after 2 s, 4 s, up to
32 s. Tries in the same IOS have never cured a Wii that dropped off, a fresh HBC
start has, so after two failed starts in a row, or when IOS stops answering, HBC
reloads the installed channel, once. IOS has stopped answering when a start or a
clean-up never comes back, or, with the network up, when it has not said the
address for 30 s, or a call of HBC's network thread has not come back for 30 s (a
send: 5 minutes, since one to a PC that is gone waits until TCP gives up). Only a
single call counts: a long transfer, or a long job on a drive, is no hang. An
answer that comes after all takes it back. HBC reloads only in the menu, with
nothing loading and no button pressed or released for 10 s (counted from the close of
the HOME menu or a dialog, too), and never without a connection
in the Wii's settings or with a stuck USB drive. A Wii with a working connection
but no network in reach restarts once and then goes on trying.

The note of the reload is 16 bytes at `0x918000f0` in MEM2: magic `HBRL`, the
Wii's clock in seconds, 1 once the network has come up since (written at once,
whatever the menu is doing), and a check word.
While that last field is 0 HBC does not reload again; after it, not within 10
minutes of the last. A power cut clears it. HBC also starts the network again
when the Wii loses its address or gets another.

An app with the agent has none of this watch: the agent shares HBC's `tcp.c`, but
its calls into `netrecovery.c` are empty there (#74), and a hung call stays hung
until the app exits.

## An exit that hangs

HBC leaves behind a black screen through IOS calls that have no time limit, so an
alarm (`source/leave.c`) resets the Wii when one runs out: 30 s for HBC's own
clean-up, 15 s for the way out itself (more than the 10 s the agent gives an ES
launch), 20 s for the reload above. The reset asks STM first, waiting at most 0.5 s
for IOS's ack and 1 s for the open's reply, then uses `HW_RESETS` with AHBPROT open,
never on a vWii. A power off that hangs ends in a restart. An app launch and
BootMii have no limit.

A menu that is frozen never looks at RESET or Power. So the press also starts a
count: when the menu, a dialog or the HOME overlay has drawn no frame for 10 s, the
Wii resets the same way (Power too: a restart, not a power off). While frames are
drawn nothing resets: a dialog, the HOME overlay, the playgrounds and the Mii picker
close and HBC exits as from the menu. A file transfer or an unzip finishes first, and
an app that is loading still starts. The count does not run while an app launch or a
theme is being set up, and a press during start-up is dropped, as before.

The limit: libogc hears both buttons from IOS (STM's event), not from the hardware.
With IOS hung no press arrives (seen on a Wii, #77), and only holding the power button
helps.

## Discovery (HBCU)

HBC does not answer a scan of the subnet. The menu and the in-app agent also
listen on UDP port 4299, on every interface address, and answer one query.
`hbc.py find` sends it to the broadcast addresses of the PC's networks and to
any addresses it is given. A console answers only a sender on its own `/16`,
the same rule as TCP. An agent app stops answering while it is not
listening on TCP either (`hbc_agent_listen(false)`, or HOME's "hbc.py
connection" switched off).

The query is 16 bytes: `HBCU` and 12 zero bytes. A console ignores any other
datagram, and anything sent from port 4299, which is another console's
reply. The reply is unicast:

| Offset | Size | Field |
| --- | --- | --- |
| 0 | 4 | `HBCU` |
| 4 | 1 | Version: 1 |
| 5 | 1 | Flags: bit 0 set when an agent app is answering. Other bits are zero |
| 6 | 1 | Name length, 0–80 |
| 7 | 1 | Zero |
| 8 | 4 | The console's IPv4 address, first octet first |
| 12 | *n* | Name, the characters `HBCS` would show: `Homebrew Channel` in the menu, otherwise the app name |

The client connects to the address the reply came from. HBC from before this
query does not answer it; reach it by address.

## In-app agent

An app linked with [`sdk/hbc_agent`](../sdk/hbc_agent/README.md) answers on port
4299 while it runs, with the same framing:

| Request | Agent's answer |
| --- | --- |
| `HBCV` | `<version> agent`, so clients can tell the app from HBC |
| `HBCS` | JSON status: `"agent":true`, `agent_version` (the SDK's, `HBC_AGENT_VERSION_*`), `app`, `app_version`, `uptime_ms`, IOS, memory, `agent_stack_used`/`agent_stack_size`, `ip`, mounted devices (`inserted`, `device`), `log`, `last`, `exit_requested` |
| `HBCF` | every file op above, on the devices the app mounted |
| `HBCN` | sets the log target for the apps after this one |
| `HBCX` | replies, then the app exits to HBC |
| `HBCK` | header bytes 4-5: a count (at most 64), then that many of `udlrabh12w`; queued as controller presses (`h` is HOME, `1` and `2` the remote's buttons, `w` Test's speaker.wav button, which apps check with `hbc_agent_home_pending()`) |
| `HBCP` | reply header, then u32 width, u32 height, and the YUYV framebuffer the VI is showing |
| `HBCL` | the app's output so far, with the kept log's header line: `HBCL 1 live <uptime_ms> <app>\n`, then up to 4 KiB of text (the newest; the header cuts the app's name, so the reply always fits) |
| `HBCH` | as HBC's: DEV > Info's pages as JSON (8 KiB borrowed for the reply) |
| `HAXX` | closes the connection without reading, then exits to HBC: the upload fails once, and the retry reaches HBC |

An `HBCS` (4 KiB) or `HBCH` (8 KiB) reply that would not fit its buffer
ends at its last whole member with `"truncated":true` (agent 1.1.3 on), so
it still parses; before, it was cut mid-text.

The agent is HBC's own `devfile.c`, `devstream.c` and `tcp.c` built into a
library, with two transfer slots instead of four and a 16 KiB transfer
worker stack instead of 32 KiB (`DEVSTREAM_SLOTS` and `DEVSTREAM_WORKER_STACK`
in `sdk/hbc_agent/Makefile`); its own threads have a 12 KiB listener stack and
a 4 KiB watchdog stack (`AGENT_STACK` and `WATCHDOG_STACK` in `sdk/hbc_agent/agent.c`).
Its thread runs at priority 40 (libogc's main thread runs at 64) and at 48
during a transfer, and it frees its transfer buffers after each request.

`HBCS` from an app that links the overlay adds `wpad_handles`: whether the
agent found and checked wiiuse's per-remote handles (below). Every agent
reports its own cost: `agent_idle_wakes` and `agent_idle_us` (wake-ups to
check for a connection and their total time), `agent_request_ms` (time
spent answering), and `heap_arena` (newlib's heap size). After the overlay
was open, the agent and HBC report `overlay`: frames drawn, `avg_us` and
`max_us` per drawn frame (`dim_us` and `draw_us` its two parts, averaged:
the dimmed background and the menus), `loops` (every pass of its loop, one
per vertical blank when nothing changes), `loop_max_us` (the longest pass,
the wait for the VI included), `input_max_us` (the longest read of the
remotes and the PC's keys), `slow_loops` (passes over 1/30 s, which the user
sees as a stutter), `bytes` borrowed, and `buffers` (`own`, `lent`, or
`app's` when it drew over the app's framebuffer). Its animations move by
time, not by frame, so a slow frame never slows them.

### The agent and MEM2

While an app runs the agent writes nothing into its MEM2. HBC's records at
0x91800000-0x91801140 (the log target's copy, the crash block, the kept log;
and the [reload note](#a-network-that-does-not-start), which only HBC writes)
are written only as the app stops: an `HBCN` sets the log target in low
memory, and the agent copies it to MEM2 on the way out, with the kept log.
So an app may build its heap over all of MEM2 with no gap for them. The
agent's lasting memory (its two threads' stacks, and the reload stub's copy
with `guard_reload_stub`: 22 KiB) comes from the top of the MEM2 arena at
`hbc_agent_init()`, as libogc takes WPAD's and the network's buffers, and
the agent's `HBCS` says where: `"agent_mem":{"addr","bytes","from"}`, from
`arena2_top`, or `heap` when the app had already taken the whole arena.
`tests/wii/wii_agent_mem2.py` checks both on a Wii.

### Stopping the agent, and lending the port

An app that leaves other than through `exit()`, such as a loader that reloads
IOS and boots a game, a channel or another `.dol`, calls `hbc_agent_stop()`
first. It ends the agent's threads (the listener, and the monitor that runs
the hang watchdog), closes its sockets, and puts back every hook
`hbc_agent_init()` set: the vertical blank callback, the stack guard's
breakpoint, Reset and Power, the reset function, stdout and stderr, and the
crash handler. A hook the app has replaced since keeps the app's. After that
nothing of the agent's runs or points at its code, so the app may reload
IOS, overwrite memory or jump anywhere. The agent leaves storage and the
network as they are: the app decides what to unmount and what to shut down.
The stop returns within about a second. It returns `-ETIMEDOUT` only when an
agent thread was blocked in IOS; that thread does nothing more when it wakes.
`hbc_agent_init()` starts the agent again afterwards.

```c
    hbc_agent_stop();         /* agents from HBC 1.10.1 on */
    IOS_ReloadIOS(ios);
```

`hbc_agent_listen(false)` lends the Wiiload port (4299) to an app that runs
its own server for a while, such as a homebrew browser that receives `.dol`
and `.zip` uploads. The agent closes its listening socket, ends a transfer
in progress (its client gets an error), and starts no network until
`hbc_agent_listen(true)`. It returns once the port is free to bind. It is
the same switch as the overlay's DEV "hbc.py connection", which shows it.

`tests/wii/wii_agent_stop.py` checks both on a Wii (agent_app's `stop`,
`restart`, `listen` and `stopcrash` modes).

### HOME overlay

HBC 1.7.0's own HOME menu is the overlay (`channel/channelapp/source/home.c`,
agent config `no_network`), so HBC also answers `HBCK` and `HBCP`: its
`devnet.c` hands them to `hbc_agent_handle()`. While the overlay is open,
HBC's main loop is paused, and the overlay's per-frame hook
(`loader_signal_threads`) keeps the loader thread accepting connections.

`hbc_agent_home()` (`sdk/hbc_agent/overlay.c`) copies the frame the VI is
showing, then draws its own frames in two framebuffers: the copy, dimmed,
with the strip and menus drawn by `ov_ui.c` and `ov_draw.c` in software
(YUYV, HBC's Droid fonts pre-rendered by `mkfont.py`). It never touches the
app's GX state, and hands the VI the app's framebuffer back when it closes.
Those two files are portable C, so `tests/host/overlay_preview` renders every
page on the PC and `tests/host/test_overlay_ui.py` walks them in CI.

LEDs, IR sensitivity and the sensor bar position need wiiuse's per-remote
handle, which libogc keeps in a static array. The agent finds it from
`WPAD_Rumble`'s code, which loads the array with one small-data load before
indexing it (`lwz rX,d(r13); slwi r3,r3,2; lwzx r3,rX,r3`), and uses it only
if every handle names its own channel; otherwise those settings are greyed
out. libogc re-applies the Wii's own sensor bar and IR settings whenever a
remote connects, so a small thread re-applies the session's, and holds
rumble off for remotes whose rumble is switched off, while any such setting
is in force. The overlay redraws only frames that differ from the last one drawn (a
signature of the laid-out items, the pointers and the remotes' state), and
draws opaque runs as 32-bit stores with no divides; on the bench Wii that
took a full frame from 19.1 ms to 7.9 ms on average. While it is open, IR is
on for every connected remote, mapped to the framebuffer; each remote gets
back its previous data format on close (left on if the handles are missing
and the format is unknown).

The overlay drives the remote's speaker through
[`sdk/wiispk`](../sdk/wiispk/README.md), which follows Nintendo's SDK
(docs/history/1.7.md, 1.7.6, and 1.8.md, 1.8.0):
- It puts the remote's link in sniff mode (5 ms) and runs the SDK's start-up
  sequence.
- It encodes each 20-byte report just before sending it, every 6.67 ms:
  4-bit ADPCM at 6 kHz (rate `0x07d0`), or 8-bit PCM at 3 kHz (rate `0x0fa0`).
- It skips a block unencoded when the Bluetooth controller already holds more
  than 3 packets.

Find plays only a chime. Changing a remote's volume in More plays a chirp at
the new level; volume 10 is `0x40`, and PCM gets twice the byte. The Test page
plays one tune in each format: press 1 for ADPCM or 2 for PCM, or point at a
button and press A. Its third button plays `sd:/speaker.wav` (or
`usb:/speaker.wav`): any PCM WAV, loaded in a thread, converted to 6 kHz
mono, up to 60 s.

In `status`, each remote's `spk` is `[sent, skipped, wrapped, worst gap in us,
fewest free ACL buffers, most, sniff]`. `wrapped` counts ticks where lwbt's
buffer count had gone below zero.

### Crash reports

The agent installs a libogc panic handler. On a fatal exception it writes a
208-byte block (`hbc_crash_block`) to MEM2 at `0x91800020`, then lets libogc show its crash
screen for 3 s and return through the reload stub. `hbc_agent_fatal()` and
the hang watchdog (`hbc_agent_alive()`, a thread at `LWP_PRIO_HIGHEST`, 127,
which libogc2's threads above 127 outrank)
write the same block for the other ways an app stops. HBC takes the block in
`main()`, clears it, and reports it in `HBCS` until `HBCC`:

```json
"crash":{"kind":"exception","code":0,"reason":"",
         "app":"agent_app","exception":3,"name":"DSI","pc":"80004cac",
         "lr":"800047a8","msr":"00009032","cr":"20002494","ctr":"00000000",
         "dar":"00000010","dsisr":"42000000","sp":"8008b160",
         "uptime_ms":1002,"frames":["80004004"],"way_out":"not_checked"}
```

`kind` is `exception`, `fatal` (the app's `hbc_agent_fatal()`, with its own
`code`, which HBC and `hbc.py` show but never interpret, and its `reason`),
`hang` (no `hbc_agent_alive()` for `hang_s` seconds; `pc`, `lr` and the
frames are the stuck thread's, as saved when the watchdog preempted it),
`assert` (`reason` is `file:line: expression`), `abort`, or `stack` (the
main thread ran into the stack guard: a DSI from the breakpoint, with
`dar` the guarded address and DSISR bit `0x00400000`, or the markers found
overwritten). An HBC before 1.9.6 names the last three `exception`. An
`exception` or `stack` crash with `agent crash hook faulted: pc ... dar ...`
in its `reason` is still the app's crash: the agent's hook faulted too, at
that address, after recording it, and libogc 3's crash screen shows the
app's crash (agents from 1.10.2). On libogc2 and 1.x a fault in the hook
goes straight to libogc's own crash screen, which shows that fault; the
block keeps the app's crash, without the note.
`frames` are return addresses found by walking the stack's back chain; a
leaf function's caller is in `lr`. The block layout is `hbc_crash_block` in
`sdk/hbc_agent/hbc_agent.h`: magic `HBCC`, version 2, the exception number
(`PPC_EXCPT_*`), `pc`, `msr`, `lr`, `cr`, `ctr`, `dar`, `dsisr`, `sp`,
`uptime_ms`, twelve frames, the app name (20 bytes), `kind`, `code`, the
reason (64 bytes), and a rotate-and-XOR check word over the rest. From
1.10.18 four words follow that check: `WAY1`, `way_out` (below), `reset_s`
(when a reset was chosen, by the Wii's clock) and a check word of their
own. An older HBC reads the block as version 2 and stops at its check, so
every installed HBC keeps reading crash reports; a block without the four
words (an agent before 1.10.18) has `way_out` `not_checked`. HBC still
reads version 1 blocks (agents before 1.9.0), as exceptions. `hbc.py crash --elf app.elf` adds function names and lines with
`powerpc-eabi-addr2line`, then the last lines of the kept log.

### The way out

Every way an agent app stops ends in HBC's reload stub at `0x80001800`
(libogc's `__reload()`). The stub turns interrupts off, closes IOS
descriptors 0-31 and launches HBC through ES, waiting on each IPC with no
time limit. When IOS, or one module of it, has stopped answering, the stub
waits for good. On 2026-10-24 USB Loader GX's bench build hung IOS in its
first `WDVD_Read` through d2x cIOS 249 (FRAG mode, stock d2x and the fork
alike): neither the agent nor the app's own guard thread could return, and
the Wii needed a power cycle three times.

From 1.10.18, `hbc_agent_fatal_now()`, the hang watchdog, `assert()`,
`abort()` and the stack guard's marker check run the stub's own steps first
(`sdk/hbc_agent/way_out.c`): the same polled IPC with interrupts off, with
0.5 s for IOS's ack of each request and 1 s for its reply.

- **Late replies.** IOS acks and replies only while the PPC has nothing of
  its waiting: Y1, Y2 and the IPC interrupt clear (Dolphin's
  `WiiIPC::IsReady()`). So a late reply to a request that ran out of time is
  taken as it comes, and the agent drains any left before it hands over to
  the stub.
- **Interrupt order.** Clearing Y1 or Y2 with their interrupts enabled
  raises the IPC interrupt again (Dolphin's `WiiIPC`), so each ack and reply
  is taken before the interrupt flag is cleared.
- **Request slots.** A request whose reply never came is IOS's: its memory
  is not reused for the next one, so a reply arriving late cannot be taken
  for another's.

What answered decides, and `way_out` in the crash block (and `HBCS`, and
`hbc.py crash`'s `left` line) records it:

| `way_out` | When | What the agent does |
| --- | --- | --- |
| `es_launch` | IOS acked every close, whether or not each got its reply | opens `/dev/es`, reads HBC's ticket views and launches it, as the stub would but without the closes. It tries the stub's title, then this HBC's (`OHBC`), then the original's (`LULZ`), moving on only when ES says a title is not there. IOS reloads and resets the PPC into HBC. From 1.10.24 this is the way out even when every close answered: the stub's own launch has no time limit, and a real wedge (a 1 MiB DIP read through d2x cIOS, 2026-10-25) answered all 32 closes and then froze the stub |
| `stub` | every close answered and ES refused every HBC title at once (no HBC installed) | IOS is well: drains any late reply, then the reload stub, which another loader may have put there |
| `stm_reset` | no launch went ahead, and IOS still acks | `/dev/stm/immediate` ioctl `0x2001` (hot reset), first: IOS takes it, so it can end a NAND write |
| `reset` | still here, or IOS acked nothing; AHBPROT is open; not a vWii | clears bit 0 (RSTBINB) of `HW_RESETS` (`0x0d800194`): a system reset that needs no IOS |
| `stub_anyway` | nothing reset the Wii within 2-3 s, or a reset already came in the last 10 minutes | the reload stub anyway, which may wait for good |
| `not_checked` | an exception (interrupts are already off in libogc's crash screen), `HBC_AGENT_NO_IOS_CHECK`, or an older agent | the reload stub |

- **The kept log** has an `agent: way out:` line for each step: the time the
  closes took (a few ms on a healthy IOS), the first descriptor that did not
  answer, and each title the launch tried with ES's answer.
- **On the TV** (1.10.24 on), the same steps in a black panel at the top left
  of the picture, headed "HBC agent: leaving the app". The agent draws into
  the framebuffer the VI shows (its `TFBL` register, as HBC's `panic.c` finds
  it), uncached and integer-only, and draws the whole panel again for each
  step. A power cycle loses the kept log in MEM2; the capture card still
  shows how far the way out got.
- **No stub.** Where no reload stub was found and nothing reset the Wii, the
  agent stops there, with its kept log written. It does not call libogc's
  `__reload()`, which would ask STM to reboot through the IPC the agent has
  just left in its own state.
- **`hbc_agent_fatal()`** exits through `exit()` as before, so the app's
  clean-up runs and SD and USB are flushed. If `exit()` has not finished in
  15 s (a device unmount waiting on a wedged IOS), the agent's monitor
  thread takes the way out. Before `hbc_agent_init()` there is no monitor,
  and `exit()` runs alone.

Sources for the hardware behaviour, and what is not proven:

- `HW_RESETS` bit 0 is "System reset. Set to zero to reboot system" ([WiiBrew,
  Hollywood Registers](https://wiibrew.org/wiki/Hardware/Hollywood_Registers));
  HBC's own `channel/channelapp/source/panic.c` (upstream since 2008) reboots
  this way, noting it needs AHBPROT. The PPC sees Hollywood's registers only
  with AHBPROT open (`0x0d800064` reads `0xffffffff`): an app with
  `<ahb_access/>` in its `meta.xml`, and an IOS reload that keeps it (USB
  Loader GX patches ES for that). `HBCS` `safety.way_out.hw_reset` says
  whether this reset is open now (AHBPROT open, not a vWii).
- A hardware reset does not wait for IOS, so a NAND write in progress (a
  file system superblock, a title's data) is cut off. That is why STM's
  reset, which IOS takes, comes first whenever IOS still acks, and
  `HW_RESETS` is the last resort, for an IOS that answers nothing. Neither
  flushes the app's SD or USB caches: the stub does not either.
- On a Wii U (vWii; `0x0d8005a0` reads `0xcafe` in its top half) the agent
  never uses `HW_RESETS`: nothing shows it reboots back into the vWii. STM's
  reset there, and either reset on a Wii mini, are not tested.
- The PI reset register (`0xcc003024`) is the GameCube's hot reset (libogc's
  `__reset`, `HW_DOL` only); on a Wii libogc resets through STM instead, and
  Dolphin ignores writes to it on Wii. The agent does not use it.
- STM's hot reset is "This will reset the Wii" ([WiiBrew,
  /dev/stm/immediate](https://wiibrew.org/wiki//dev/stm/immediate)); libogc's
  `STM_RebootSystem()` and `SYS_ResetSystem(SYS_HOTRESET)` use it. It needs
  IOS's STM module to answer.
- Either reset reboots the console: boot2, then the System Menu, or
  Priiloader and what it is set to boot. Priiloader chooses by the type
  byte of the System Menu's `/title/00000001/00000002/data/state.dat` alone:
  2 or 3 (`OSRebootSystem`, `OSReturnToMenu`) follow its "Return to"
  setting, 5 (`OSShutdownSystem` in idle mode) its "Shutdown to", and 0, 1,
  4 and `0xFF` its autoboot (priiloader-reborn `main.cpp`, read against the
  Wii Menu 4.3U in Ghidra, 2026-12-08). While an app runs the type is 0 or
  `0xFF` (the Menu's main and its channel launch write `0xFF`), so the way
  out's resets end in the autoboot. The agent does not write type 2 as
  `OSRebootSystem` does: that is a NAND write through an IOS that may be
  wedged, and it would hand the choice to "Return to". libogc's
  `SYS_POWEROFF` goes straight to STM in idle mode too, so the agent's
  power-off skips Priiloader's "Shutdown to", unlike the Wii Menu's.
- Two differences from the Wii Menu's own launch and reset (4.3U in Ghidra,
  2026-12-08), both left as they are:
  - Before every launch or reset the Menu releases its STM event hook
    (`__OSUnRegisterStateEvent`, `/dev/stm/immediate` ioctl `0x3002`). The
    way out only closes descriptors; the hook's pending reply is one of the
    late replies it already takes.
  - The Menu's `__OSLaunchMenu` launches only the System Menu and requires
    exactly one ticket view; `__OSLaunchTitle` picks the ticket with
    `__OSGetValidTicketIndex` (play-time limits). The way out always uses
    view 0, which is fine for `OHBC` and `LULZ`. Neither the
    Menu nor the agent retries a launch.
- The agent writes no Priiloader magic word. An earlier draft wrote `Abra`
  at `0x817feff0` to force Priiloader's autoboot, but nothing showed the
  word was read, and two things showed harm:
  - it stayed in MEM1 when no reset followed;
  - it would loop a Wii whose autoboot is the app that wedged.
- **The reset-loop guard.** A Wii without Priiloader lands in the System
  Menu, where someone still has to start HBC. One whose autoboot is an app
  that wedges at once would reset again and again. So the agent records when
  it chose a reset (`reset_s`). The next agent to start finds that in the
  crash block (HBC takes the block as it starts, so this is an autoboot into
  another agent app) and tries no reset within 10 minutes of it: such a Wii
  stops once, instead of looping. The guard needs the crash block to outlive
  the reset, which the kept log next to it did on the bench Wii.
- Dolphin models none of this: AHBPROT always reads open, `HW_RESETS` bit 0
  and STM's hot reset do nothing, and its IPC always answers.
  `tests/dolphin/dolphin_way_out.py` shows the decisions with the agent's test bits.
  `tests/host/test_way_out.py` runs `way_out.c` against a model of the IPC
  registers, which also raises the IPC interrupt on a Y write, as Dolphin's
  `WiiIPC` does. Neither shows how a real IOS wedges.

On the bench Wii (2026-10-24, `tests/wii/wii_way_out.py`, HBC 1.10.9 installed,
the agent's test bits, with the first draft's order and its `Abra` word):

- Healthy closes took 25 ms and left through the stub.
- A close forced to get no reply launched HBC through ES, back in HBC in
  19 s.
- A failed launch with resets off fell back on the stub.
- One `HW_RESETS` reset (IOS forced silent) rebooted the console with no IOS
  help. BootMii (boot2) showed its menu for about 8 s and went on by itself,
  Priiloader autobooted HBC (it is set to), and HBC answered 33 s after the
  reset. The kept log at `0x91800100` survived the reset with the agent's
  steps in it.
- STM's hot reset (test bits 13) and `HW_RESETS` after a refused launch
  (bits 5) came back the same way, in 43 s and 36 s, kept log intact.

Where a reset lands depends on the boot chain, not on the agent. On the
bench Wii BootMii is installed as boot2 and shows its menu after a reset;
with `AUTOBOOT=SYSMENU` and `BOOTDELAY=1` in `sd:/bootmii/bootmii.ini` it
still waited for a button after one reset (whether it autoboots on a cold
boot was not checked). So on a Wii with BootMii as boot2, a reset may need
a button press there. The ES launch (step 2) does not, and needs no
Priiloader or BootMii either.

1.10.18's agent on the same Wii (2026-10-24, HBC 1.10.9 installed, someone
pressing through BootMii's menu after each reset):

- Bits 0, 17 and 21 left through the stub (closes in 25 ms), the ES launch
  (back in HBC in 18 s) and the stub anyway (OHBC, then LULZ refused).
- Bits 2 (IOS forced silent): `HW_RESETS`; HBC answered 52 s after the app
  started. The crash block and the kept log both survived the reset.
- Bits 5 (stuck, launches refused, IOS acking): STM's hot reset, not
  `HW_RESETS`; HBC answered 183 s later (the BootMii press waited).

Not yet shown:

- **The 10-minute guard on hardware.** HBC clears the crash block as it
  starts (`devnet_early_init()`), so a second reset run started from HBC
  finds no earlier reset, and resets again (bits 5 above, 8 minutes after
  bits 2). The guard is for a Wii that boots straight into an agent app;
  showing it needs such an autoboot.
- **The way-out words read back** by an installed 1.10.18 after a reset.
- **Other consoles:** a Wii without Priiloader (a reset there ends in the
  System Menu), and a vWii or Wii mini.
- **A real wedge.** Is the kernel silent, or only DI? Can ES launch HBC past
  a stuck DI?

### Safety tools

`HBCS` from an agent app has `safety` (`sdk/hbc_agent/safety.c`):

```json
"safety":{"stack_guard":"breakpoint","main_stack":{"size":131072,"deepest":2104},
          "reset":true,"power":true,"flush_at_exit":true,
          "way_out":{"ios_check":true,"hw_reset":true},
          "frames":{"fps":60,"flips":347,"retraces":862,"worst_ms":16,"late":0,
                    "single_buffer":false},
          "stub":null,"mem_low":null,"alloc_failures":null,
          "cost":{"checks":14,"check_us":153,"retraces":861,"retrace_us":14,"bytes":0}}
```

- `stack_guard`: `breakpoint` (the CPU's DABR watches the doubleword 1 KiB
  above the main stack's bottom, with marker words below it), `marker` (a
  debugger had the DABR), or `off`. `deepest` is the most of the main stack
  used so far (it starts zeroed).
- `reset` and `power`: whether the agent took the buttons (only from
  libogc's defaults). Reset exits to HBC like `HBCX`; Power runs `on_exit`
  and switches off. `flush_at_exit`: a libogc reset function unmounts SD and
  USB on `exit()` and `SYS_ResetSystem()`, after the app's `atexit` handlers.
- `way_out`: `ios_check` unless `HBC_AGENT_NO_IOS_CHECK`; `hw_reset` when
  AHBPROT is open now and the Wii is not a vWii, so a wedged IOS can be left
  by a system reset (see [The way out](#the-way-out)).
- `frames`: framebuffer flips counted at each vertical blank. `fps` is the
  last second's; `worst_ms` the longest frame and `late` the frames half again
  as long as the average, neither counting time the overlay or a
  `hbc_agent_hold()` paused; `single_buffer` when nothing ever flipped.
- `stub` and `mem_low`: the opt-ins (`guard_reload_stub`, `track_memory`),
  else `null`. `changed_at_ms` is when the reload stub's 6 KiB were first
  found changed (0: never); they are put back on `exit()`, on
  `SYS_ResetSystem()` and on every crash path. `mem_low` holds the lowest free
  MEM1 and MEM2 arena and newlib heap seen, also printed at the end of the
  kept log.
- `alloc_failures`: with `-Wl,--wrap=malloc,--wrap=calloc,--wrap=realloc,--wrap=memalign`,
  the failed allocations from the app's code: how many, the last size and
  caller; the first four are also printed.
- `cost`: the once-a-second checks and the per-frame callback (count and
  total microseconds), and the bytes the tools hold (the stub copy, the
  monitor thread's stack if they started it).

### Kept log

As an agent app stops (an exception, a fatal, a hang, or `exit()` and a
return from `main()`), the agent copies the last 4 KiB of its stdout and
stderr to MEM2 at `0x91800100` (`hbc_lastlog_block`: magic `HBCL`, why it
was kept, length, uptime, app name, text, check word). It is written only
then, because the app's own MEM2 may cover that address while it runs. HBC
takes it in `main()`, clears it, and serves it with `HBCL`; `HBCS` says
`"lastlog":{"why":"fatal","bytes":812}` or `"lastlog":null`; `why` is
`exit`, `exception`, `fatal`, `hang`, `abort` (assert or abort), `stack` or
`power`. After a crash, fatal, hang or abort the text ends with every
thread: its priority (libogc's `LWP_*` scale: 127 highest, 255 on libogc2), state, stack pointer,
the bytes of stack it had left (the main thread, and libogc2's threads), and
the return addresses up its stack chain, nearest first (a waiting thread's
first few are libogc's own wait). A running
agent answers `HBCL` with its output so far, `why` being `live`.
`hbc.py lastlog` prints it. A death with no way out (a freeze with
interrupts off, the power switch) leaves no kept log.

## Workflow

```sh
export HBC_WII=192.168.1.50
python3 tools/hbc.py status
python3 tools/hbc.py run myapp.dol arg1 arg2   # prints the app's output
python3 tools/hbc.py put build/data.bin sd:/apps/myapp/data.bin
python3 tools/hbc.py ls sd:/apps/myapp
```

`run` needs inbound TCP on the log port (4405 by default, `--log-port`) to be
allowed through the PC's firewall. Inside a bench queue job the address and
the port come from the job: `$HBC_WII` (the Wii it got) and
`$WII_BENCH_LOG_PORT` (4300 for `dev`, 4301 for `lrwii`, 4302 for `prod`,
inside the 4300-4315 range the bench firewall rule allows), so a queued
command needs neither `--wii` nor `--log-port`.
