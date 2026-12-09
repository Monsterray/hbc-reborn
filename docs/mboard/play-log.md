# The Wii Message Board's play log

How the Wii Menu (4.3U, v513) records play time, worked out in an isolated
Dolphin profile (2026-09-30) so HBC can log each app it runs. Tools are in
`tools/msgboard/`. Since checked on the bench Wii: its board showed the lines
the installed 1.8.9 wrote ([1.9 history](../history/1.9.md), "Play log
names"), and 1.10.9's sdk/mboard writer added a Play History line the Wii Menu
kept ([1.10 history](../history/1.10.md#1109-sdkmboard-posts-to-the-wii-message-board)).
The writer is `mboard_play_vff()` ([the Message Board guide](README.md)).

## play_rec.dat

`/title/00000001/00000002/data/play_rec.dat`, 128 bytes, big-endian:

| Offset | Size | Field |
| --- | --- | --- |
| 0x00 | 4 | checksum: the sum of the 31 words that follow |
| 0x04 | 84 | title name, UTF-16BE: two lines of 21 units, each NUL-padded (line 2 at 0x2e) |
| 0x58 | 8 | start, in ticks |
| 0x60 | 8 | last seen, in ticks |
| 0x68 | 6 | title ID as ASCII (a disc ID, or a channel's four letters) |
| 0x6e | 18 | zero |

Ticks are 60,750,000 per second since 2000-01-01 in the Wii's local time (the
RTC plus SYSCONF's counter bias, which DEV > Sync clock keeps right). The Wii
Menu writes a record before it launches a title; SDK titles update "last seen"
as they run. At its next start the Wii Menu adds a valid record to the day's
play log message and deletes the file. Only one record survives between two
Wii Menu starts, which is why HBC writes the log itself.

## cdb.vff

`/title/00000001/00000002/data/cdb.vff` (20 MiB) is a FAT16 volume with no
boot sector: a VFF header, FAT copies at 0x20 and 0x14020, a 0x1000-byte root
directory at 0x28020, and 512-byte clusters from 0x29020 (cluster 2).

A day's play log is one file:

    /YYYY/MM/DD/hh/mm/HAEA_#1/log/XXXXXXXX.000

A record belongs to the day its end falls on. When that day has a message,
the Wii Menu rewrites it with the record appended. Otherwise it creates one:
the folders are the record's end time (local, months counted from 0), the
name is that time in seconds since 2000 in hex, the message number is
`cdb.conf` plus one, and `cdb.conf` is updated. Directory entries are 8.3,
attribute 0x10 for folders and 0x20 for the message, FAT timestamps from the
clock; each folder starts with `.` and `..`, and `log` alone also has a
long-name entry (short name `LOG`).

## The playtimelog message

Big-endian; offsets from the start of the file:

| Offset | Size | Field |
| --- | --- | --- |
| 0x000 | 8 | `CDBFILE`, version 2 |
| 0x008 | 8 | the console ID: the first 8 bytes of `data/nocopy/cdbwiiid.dat`, SHA-1 of the wireless MAC and `"uyy"` ([below](#the-console-id)) |
| 0x010 | 4+12 | type length 12, **little-endian** unlike every other field, then `playtimelog\0` |
| 0x070 | 4 | message number: `/cdb.conf` (4 bytes) holds the last one used |
| 0x074 | 4 | number of titles in the list |
| 0x07c | 4 | the newest record's end, seconds since 2000 |
| 0x400 | 4 | `RI_5` |
| 0x40c | 4 | 2 |
| 0x410 | 8 | the clock when the message was written, ticks |
| 0x518 | 16 | text section: type 1, offset 0x148 (from 0x400), size 0x178, 0 |
| 0x528 | 16 | list section: type 3, offset (from 0x400), size 0x668, 0 |
| 0x540 | 4 | CRC-32 of bytes 0x400-0x53f |
| 0x548 | | subject, then the message, UTF-16BE, each NUL-terminated |
| list | 0x668 | the list, below |
| | 0x18 | zero |

The list starts at the first 32-byte boundary after the text (offsets from
its start; from the Wii Menu 4.3U's `add_playlog`, `add_sendmsglog` and
`create_playlog_text`):

| Offset | Size | Field |
| --- | --- | --- |
| 0x000 | 4 | `03_0` |
| 0x004 | 4 | the Wii Menu's; kept as it is |
| 0x008 | 10 x 0x88 | the titles: a little-endian 1 (its first byte: in use), a zero word, then a copy of the 128-byte play_rec.dat record |
| 0x558 | 8 | ticks of every title past the 10th, shown as one "other" line |
| 0x560 | 10 x 0x1a | the letters sent that day: a flag, then up to 10 UTF-16 units |
| 0x664 | 4 | letters sent past those 10 |

A full day does not refuse a title: its time is added at 0x558. The
writer rewrites the list whole, so the sent-letter log stays.
The text is generated from the list (English shown):

    Today's Accomplishments
    Today's Play History

    <name, line 1>
    <name, line 2, when it has text>
         hh:mm

    ...

    Total Play Time
         hh:mm

As the Wii Menu's `create_playlog_text` shows them, a title's line is at
least 00:01 and at most 23:59, the "other" line (titles past the 10th) at
least 00:01, and the total is the sum of the lines shown. The Wii Menu's
`log()` files a clock past 2035 under 2035-12-31 (and one before 2000
under 2000-01-01, which ticks since 2000 cannot give); the writer does the
same. A name's second line (record +0x2e) is shown, on a line of its own,
only when its first unit is not 0. `mboard_play_name()` fills the two lines
from UTF-8: a `\n` starts line 2, a longer name flows on into it, and each
line is cut at 21 units, never in half a surrogate pair (before sdk/mboard
2.0.0 a name was one line of up to 40 units, which the Wii Menu showed cut).

## The console ID

The Wii Menu's `CDBInitHashedMacAddr` (4.3U 0x8148fd3c) reads
`data/nocopy/cdbwiiid.dat` and uses it only when it is exactly 0x28 bytes
(else it deletes it). Without it, it takes the wireless MAC
(`NCDGetWirelessMacAddress`), hashes the MAC's 6 bytes and `"uyy"` with
SHA-1, and writes the 20-byte digest and 20 zero bytes as the file. Its first
8 bytes head every `cdb.vff` message. The writer follows the same rule
(`mboard_wiiid()`) and never writes the file itself; before 2.0.0 it took the
ID from a message already in `cdb.vff`, so a Wii whose `cdb.vff` was empty
had no play log.

## What HBC logs

`channel/channelapp/source/playtime.c` drives the writer, `sdk/mboard`'s
`mboard_play_vff()` (HBC builds `sdk/mboard/mboard.c` without its libogc
half, since 1.10.9; it was HBC's own `cdblog.c` before):

- HBC's own time, from when it started (or when the Wii Menu launched it, by
  the Wii Menu's fresh play_rec.dat) until it leaves: to an app, to the Wii
  Menu, or at power-off. As "Homebrew Channel", ID `OHBC` (or `LULZ`).
- Each app it launches, from the launch until HBC starts again through its
  reload stub. An app from the menu goes by the name in its `meta.xml`, else
  its folder. A Wiiload upload goes by, in order: the name its agent gave
  itself (`cfg.name`, from the kept log), the name its sender gave (`HBCA`:
  `hbc.py send` sends the folder of an `apps/NAME/boot.dol`, the file's
  name, or `--name`), the file it was sent as when that is a `.dol`/`.elf`,
  else "Wiiload". An app's arguments (a ROM, an option) are never its name. The launch is kept in HBC's data folder
  (`playlog.bin`; 1.16.7's is a new layout, so a launch a 1.16.6 HBC left
  pending is not logged). When the Wii Menu runs in between (the app went there, or
  the Wii was switched off), the app's end is unknown and it is not logged.
- A title already in the day's message gets a longer line (the Wii Menu
  itself lists every session), so the 10 lines of a day are 10 titles. An
  11th title's time goes to the "other" line, as the Wii Menu adds it.
- HBC still spoils play_rec.dat, so the Wii Menu does not log HBC again.
- `cdb.vff` and `cdbwiiid.dat` are the Wii Menu's: IOS refuses HBC (-102).
  With AHBPROT, HBC lifts IOS's NAND permission check (one Thumb branch in the
  FS module, the signature libruntimeiospatch also uses) for the moment it
  writes, and puts it back. Without AHBPROT, or as a DOL with no installed
  title, there is no play log.
- `HBCS` `startup` gets `playlog_logged` or `playlog_failed`; DEV > Log shows
  each line HBC adds ("Play log: 12 min, done", the result's
  `mboard_strerror()`).

## Dolphin profile

`tools/msgboard/dolphin_sysmenu.py` runs a separate profile
(`Documents/hbc-dolphin-sysmenu`). It needed:

- The Wii Menu, downloaded like Dolphin's online update
  (`tools/msgboard/nus_sysmenu.py`: the title list from Dolphin's NetUpdateSOAP
  stand-in, encrypted files from Nintendo's CDN, packed into a WAD that Dolphin
  installs). IOS80 is not needed under Dolphin's IOS emulation.
- `data/nocopy/`, which a WAD install does not create; without it the Wii Menu
  cannot write `cdbwiiid.dat`.
- SYSCONF `IPL.CD` and `IPL.CD2` set to 1 (`tools/msgboard/sysconf_cd.py`).
  Dolphin's default 0 means initial setup is not done: the Wii Menu then resets
  SYSCONF and deletes `cdb.vff` on every boot.
- A scripted Wii Remote (`tools/dsu_pad.py`, the DSU protocol) to
  press A past the Health and Safety screen: the Wii Menu adds play_rec.dat to
  the log only after that.

Checked in Dolphin with `tools/msgboard/cdb_log.py`, the reference for HBC's
writer: an entry added to the Wii Menu's message, and a day's message created
from nothing, were both accepted; the Wii Menu then merged a play_rec.dat
record into each, keeping ours. A created message with the type length
written big-endian was not: the Wii Menu dropped its record without a word.
