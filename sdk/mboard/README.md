# mboard: the Wii Message Board for homebrew

mboard posts to the Wii Message Board the way a game does:

- **Posts** a message on this Wii's board, with a Mii icon, a photo,
  stationery, a button that opens a channel, a Reply button, a delay or a
  filing date.
- **Sends** the same message to another Wii, through the WiiConnect24 mail
  server (WiiLink's, today).
- **Adds a line** to the day's play history, as the Wii Menu logs a disc.
  HBC's own play log is this writer.
- **Reads and edits** the Address Book.

Two files, `mboard.h` and `mboard.c`, public domain, needing only libogc.
Only sending needs the internet; only the play history needs AHBPROT. It
writes the WiiConnect24 mail boxes, the Address Book and the Wii Menu's
`cdb.vff` on the NAND, and never deletes anything already on the board
([below](#what-it-changes-on-the-wii)).
Version 1.0.1 (`MBOARD_VERSION`): first shipped with HBC 1.10.9 and numbered
at the 2026-12 audit; in HBC 1.16.5 the play history keeps the Wii Menu's 10
titles, its "other" line and its sent-letter log, a receive box's folder holds
all 255 messages, a shorter rewrite frees the rest of its chain, a damaged
file is refused, and nicknames stop at 10 units, as the Wii Menu has them.
1.0.1 reads a folder to 1024 entries, so a message behind the entries of
deleted ones is found, a byte 0xF5-0xFF in UTF-8 text is U+FFFD rather than
the start of a character, and its quick start compiles as written.

## Quick start

Compile `mboard.c` with your app's own sources (copy it and `mboard.h` into
your project, or point at this folder); there is nothing to link beyond
libogc:

```make
CFLAGS += -I<hbc-reborn>/sdk/mboard
LIBS    = -logc
```

mboard calls `ISFS_Initialize` itself. For the play history, add
`<ahb_access/>` to your `meta.xml`.

```c
#include <stdio.h>
#include "mboard.h"

// photo, photo_size: a JPEG your app has in memory (or NULL and 0).
void mboard_examples(const void *photo, uint32_t photo_size)
{
    // A message on today's page; the Wii Menu files it when it next starts.
    int r = mboard_post("WiiStation", "Played Final Fantasy VII\nfor 42 minutes.");
    printf("%s\n", mboard_strerror(r));     // "done", or what went wrong

    // The same with a Mii icon, a photo and a Reply button.
    static uint8_t face[MBOARD_FACE_SIZE];
    mboard_msg m = { 0 };
    m.title = "WiiStation";
    m.body = "Played Wii Sports\nfor 5 minutes.";
    if (mboard_mii(0, face) == MBOARD_OK)
        m.face = face;
    m.jpeg = photo;
    m.jpeg_size = photo_size;
    m.reply = 1;
    mboard_post_msg(&m);

    // To another Wii, by its 16-digit Wii number (both on WiiLink, each in the
    // other's Address Book).
    mboard_send_msg(1234567890123456ull, &m);

    // A line in today's play history (needs <ahb_access/> in meta.xml).
    mboard_log_play("Final Fantasy VII", "WSFF7", 42 * 60);

    // The Address Book: every contact, and changing the first.
    mboard_friend list[MBOARD_FRIENDS];
    if (mboard_friends(list, MBOARD_FRIENDS) > 0)
        mboard_friend_set(list[0].slot, "Living Room", face);
}
```

[`examples/minimal`](examples/minimal/main.c) is the first call as a whole
app with a text console: A posts, HOME or START leaves
(`make -C sdk/mboard/examples/minimal`; it compiles `mboard.c` with the lines
above, plus libwiiuse for the Wii Remote).

### What needs AHBPROT

| Feature | With AHBPROT | Without |
| --- | --- | --- |
| The play history (`mboard_log_play`) | Writes `cdb.vff`, lifting IOS's NAND permission check for the write (`MEM2_PROT`) and putting it back | `MBOARD_E_NO_AHBPROT`; no register or file is touched |
| Posting, sending, Miis, the Address Book | Work | The same: they go through IOS's own permissions only |

## Reference

In `mboard.h`'s order. Every call returns 0 or more on success, or a
negative `MBOARD_E_*` code. Call from one thread at a time, with ISFS free to
use. Only `mboard_send_msg` touches the network (through KD, IOS's
WiiConnect24 service).

### Results

| Code | Value | Meaning |
| --- | --- | --- |
| `MBOARD_OK` | 0 | Done; for `mboard_log_play`: a new line today. |
| `MBOARD_COMBINED` | 1 | `mboard_log_play`: the title's line today got longer, or, past 10 titles, the "other" line. |
| `MBOARD_CREATED` | 2 | `mboard_log_play`: today's first line, a new message. |
| `MBOARD_QUEUED` | 3 | `mboard_send_msg`: in the send box; KD would not send it now, so it goes on WiiConnect24's next round. |
| `MBOARD_E_IO` | -1 | A NAND read or write failed part way. |
| `MBOARD_E_FORMAT` | -2 | A file is not as expected: nothing was written. |
| `MBOARD_E_FULL` | -3 | A mailbox, the Address Book or `cdb.vff` is full. |
| `MBOARD_E_MEM` | -4 | Out of memory. |
| `MBOARD_E_ARG` | -5 | A bad argument: empty text, a bad ID, Wii number, nickname, date or slot, or a Mii with no creation ID. |
| `MBOARD_E_BUSY` | -6 | WiiConnect24 is using its files now: try again later. |
| `MBOARD_E_NO_ID` | -7 | This Wii has no Wii number (`nwc24msg.cfg`). |
| `MBOARD_E_DENIED` | -8 | IOS refused a file (for `cdb.vff`: its permission check could not be lifted). |
| `MBOARD_E_TOO_BIG` | -9 | A photo or board data over its limit, or the whole message. |
| `MBOARD_E_NO_MII` | -10 | `mboard_mii()`: no Mii in that slot. |
| `MBOARD_E_NO_AHBPROT` | -11 | `mboard_log_play`: AHBPROT is closed (`<ahb_access/>` in `meta.xml`); nothing was tried. |

`const char *mboard_strerror(result)` names any of them (0 is "done").

### Posting and sending

| Name | What it is |
| --- | --- |
| `MBOARD_TITLE_MAX` | 34: the longest sender name kept, in UTF-16 units; more is cut. |
| `MBOARD_BODY_MAX` | 1000: the longest text kept, in UTF-16 units; more is cut. |
| `MBOARD_FACE_SIZE` | 74: a Mii (RFLCharData, as the Mii database holds it). |
| `MBOARD_BOARD_MAX` | 0x1E000: board data at most. |
| `MBOARD_ATTACH_TOTAL` | 0x245B0: the photo and board data together stay under this. |
| `MBOARD_DELAY_MAX` | 240: hours a message can be held back. |
| `int mboard_post(title_utf8, body_utf8)` | A message on this Wii's board, with no Reply button. A `\n` in the body starts a new line. |
| `mboard_msg` | Everything a message can carry: [the message](#the-message). |
| `int mboard_post_msg(&msg)` | A message on this Wii's board, with everything in `msg`. |
| `int mboard_send_msg(to_wii_number, &msg)` | The same message to another Wii by its 16-digit Wii number. `MBOARD_OK` when KD took the upload request, `MBOARD_QUEUED` when it waits for KD's next round. The other Wii files it when it next fetches mail, if each Wii has the other in its Address Book. |
| `int mboard_mii(slot, face)` | Reads slot 0-99 of this Wii's Mii database (`/shared2/menu/FaceLib/RFL_DB.dat`) into `MBOARD_FACE_SIZE` bytes, for `mboard_msg.face` or a contact's Mii. `MBOARD_E_NO_MII` for an empty slot. |

The limits are the Nintendo SDK's `NWC24SetMsgAttached()` ones.

#### The message

| `mboard_msg` field | Meaning |
| --- | --- |
| `title` | UTF-8: the sender's name, up to `MBOARD_TITLE_MAX` units. |
| `body` | UTF-8; `\n` starts a new line; up to `MBOARD_BODY_MAX` units. |
| `face` | A Mii, `MBOARD_FACE_SIZE` bytes, shown as the icon; or NULL. [sdk/mii](../mii/README.md)'s `mii_pack()` makes one. |
| `jpeg`, `jpeg_size` | A photo, a JPEG (starts `FF D8 FF`; the Wii Menu converts it); or NULL. |
| `board`, `board_size` | Board data, a U8 archive (`application/x-wii-msgboard`): stationery and/or a `chjump.bin`, a button that opens a channel; or NULL. At most `MBOARD_BOARD_MAX`. |
| `reply` | Nonzero: a Reply button. |
| `delay_hours` | 0, or hold it back this long before it shows (1-`MBOARD_DELAY_MAX`). |
| `file_year`, `file_month`, `file_day` | 0, or the date it is filed under: year 2000-2035, month 1-12. |

Stationery (a letter's border, its icon on the board, and music) is made on
the PC with [tools/msgboard/stationery.py](../../tools/msgboard/stationery.py);
[stationery_themes.py](../../tools/msgboard/stationery_themes.py) makes five
examples.

### The play history

| Name | What it does |
| --- | --- |
| `int mboard_log_play(name_utf8, id, seconds)` | A line in today's "Today's Play History", ending now, as the Wii Menu logs a disc. `name`: UTF-8, up to 40 UTF-16 units kept. `id`: 1-6 ASCII letters or digits that tell titles apart (a disc's game ID, a channel's four letters); lines with the same name and ID on one day are added together. A line shows as 1 minute to 23:59. The day holds 10 titles, as the Wii Menu's; later ones add their time to its one "other" line (`MBOARD_COMBINED`). Needs AHBPROT. Returns `MBOARD_OK` (a new line today), `MBOARD_COMBINED` or `MBOARD_CREATED` (today's first line, a new message). |

### The Address Book

`/shared2/wc24/nwc24fl.bin`. Each call pauses KD around the file, as KD
reads and writes it too (`MBOARD_E_BUSY` when it cannot).

| Name | What it is |
| --- | --- |
| `MBOARD_FRIENDS` | 100: contacts at most. |
| `MBOARD_FRIENDS_SIZE` | 32864: the file's size in bytes. |
| `MBOARD_NICK_MAX` | 10: a nickname's UTF-16 units at most; the Wii Menu wants a NUL within 11. |
| `mboard_friend` | `slot` (0-99), `type` (1 a Wii, 2 an e-mail address), `confirmed` (both Wiis have registered each other), `wii_number`, `email` (cut at 63 bytes), `nick` (UTF-16, NUL-terminated), `mii_id` (the contact's Mii as its creation ID; 0 for none). |
| `int mboard_friends(out, max)` | Every contact, up to `max`; returns how many. |
| `int mboard_friend_add(wii_number, nick_utf8, mii)` | Adds a Wii as the Wii Menu does: pending until both Wiis have registered each other (KD sends the registration). `nick`: 1-`MBOARD_NICK_MAX` units (more is `MBOARD_E_ARG`, as the Wii Menu refuses it). `mii`: a Mii to show for it, or NULL. Returns the slot, `MBOARD_E_FULL`, or `MBOARD_E_ARG` (a number already there, or bad, or a Mii with no creation ID). |
| `int mboard_friend_set(slot, nick_utf8, mii)` | Changes a contact's nickname and Mii (either NULL: keep it). The address cannot change: remove the contact and add it again. Returns the slot. |
| `int mboard_friend_remove(slot)` | Removes a contact. |

### The cores, on any storage

The calls above read the console's settings and clock, open the files
through IOS, and call these. Define `MBOARD_NO_OGC` to build `mboard.c`
without libogc: then only these exist (HBC builds it so, for its play log,
and `tests/host/mboard_host` runs them on PC images).

| Name | What it does |
| --- | --- |
| `int mboard_utf16(out, max, utf8)` | UTF-8 to UTF-16, at most `max` units; a bad sequence becomes U+FFFD. Returns the units written. |
| `MBOARD_TICKS_PER_SEC` | 60,750,000: libogc's `gettime()` ticks a second, counted from 2000-01-01, local time. |
| `mboard_io` | `{ ctx, read, write }`: reads and writes a file by byte offset; each returns 0 on success. |
| `mboard_env` | The Wii number and mail domain (`nwc24msg.cfg`: `"@rc24.xyz"` for WiiLink, `"@wii.com"`), the posting title's four letters and maker code, the UTC time in seconds since 1970 and the local time in ticks. |
| `MBOARD_RECV_CTL_SIZE`, `MBOARD_SEND_CTL_SIZE` | 0x8000 and 0x4000: `wc24recv.ctl` and `wc24send.ctl`. |
| `int mboard_post_box(ctl, &mbx, &env, &msg)` | Posts into a whole `wc24recv.ctl` (updated in place: write it back when the result is `MBOARD_OK`) and `wc24recv.mbx`. |
| `int mboard_send_box(ctl, &mbx, &env, to, &msg)` | The same for `wc24send.ctl` and `wc24send.mbx`. This Wii's own number as `to` is `MBOARD_E_ARG`: post that instead. |
| `mboard_session` | A play session: `name` (40 UTF-16 units), `id` (6 ASCII bytes, NUL-padded), `start` and `end` in ticks. |
| `int mboard_play_vff(&cdb, &session, now, wiiid)` | Writes a play session into the Wii Menu's `cdb.vff`. `wiiid`: the console's 8-byte ID (`data/nocopy/cdbwiiid.dat`) for a new message; NULL takes it from a message already in the file. `MBOARD_E_ARG` when `end` is before `start`. |
| `mboard_book_parse`, `_add`, `_set`, `_remove` | The Address Book on a whole `nwc24fl.bin` image, changed in place; write it back when the result is 0 or more. `mii_id`: a Mii's creation ID (8 bytes at RFLCharData 0x18), or NULL. |

### What it changes on the Wii

| Part | What changes | How long it lasts |
| --- | --- | --- |
| Posting | Writes into this Wii's WiiConnect24 receive box (`/shared2/wc24/mbox/wc24recv.*`), as a game's message to its own Wii is delivered. The Wii Menu files it on the board the next time it starts. | On the board like any other message. The library never deletes one; a full receive box refuses the post (`MBOARD_E_FULL`) rather than dropping old mail as the Wii Menu would. |
| Sending | Writes into the send box (`wc24send.*`) and asks KD to upload it now. | Until KD has sent it. |
| Play history | Writes the Wii Menu's own `cdb.vff`. IOS's NAND permission check is lifted for the write and put back. Needs AHBPROT. | For good. |
| Address Book | Reads and edits `/shared2/wc24/nwc24fl.bin`, with KD paused around the file. | For good. |

Posting needs the Wii's Wii number (any Wii that is set up has one), and no
internet, no WiiConnect24 service and no AHBPROT. Sending needs both Wiis to
have a WiiConnect24 account that works (WiiLink's, today) and each other in
the Address Book.

### Limits

- Call from one thread at a time, with ISFS free to use.
- A file it does not expect is left alone (`MBOARD_E_FORMAT`), never
  repaired, and nothing is deleted to make room (`MBOARD_E_FULL`).
- A play history write cut off part way can leave that day's message half
  written ([below](#all-or-nothing)).
- The address of an existing contact cannot change; a contact's Wii number
  is checked for range only, not with the Wii Menu's check digits.

### Files and tests

| File | What it is |
| --- | --- |
| `mboard.h`, `mboard.c` | The library. |
| `examples/minimal/` | The smallest app; CI builds it with `-Werror`. |
| [docs/mboard/README.md](../../docs/mboard/README.md) | Every call, the files and IOS calls, what can go wrong, and the proof on a Wii. |
| [docs/mboard/storage.md](../../docs/mboard/storage.md) | How the board stores a message, and what sets the sender, icon, contents and stationery. |
| [docs/mboard/play-log.md](../../docs/mboard/play-log.md) | The play history. |
| `tests/host/test_mboard.py` (with `tests/host/mboard_host`) | The cores on PC images: posting, sending, the play history, the Address Book, damaged and full files. |
| `tests/host/test_cdblog.py` | The play history against `tools/msgboard/cdb_log.py`, the reference writer. |
| `tests/dolphin/dolphin_mboard.py` | A post and a play-log line in Dolphin, filed by the real Wii Menu 4.3U (`--full`: with a Mii, a photo and board data). |
| `tests/wii/wii_mboard.py` | The same on the bench Wii as queue steps (backup, post, play, full, ...), checked byte for byte. |
| `tests/host/test_sdk_cxx.py` | `mboard.h` compiles as C++. |

## Design notes

### All or nothing

A post or a send is all there or not there for a reader: new data lands
before anything that points to it (the message's clusters, then the FAT,
then its folder entry, then the control file that lists it), so a failure
before the last write leaves at most clusters nothing points to, or a
message file no control entry lists (the next post reuses that file). An Address Book change is the whole file, changed in
memory and written back in one call. The play history is the
exception. The Wii Menu keeps one message a day in `cdb.vff`, and mboard
rewrites today's message in place, with the FAT last: an I/O failure part
way (`MBOARD_E_IO`) can leave that one message half written, but never a FAT
that points at unwritten clusters (`mboard_play_vff`).

### The Wii Menu's own way, where it differs

Checked against the Wii Menu 4.3U with Ghidra (2026-12):

- **Photos:** mboard sends a photo as `image/jpeg` (attachment type
  0x20000), and the Wii Menu converts and shows it: proven on the bench Wii
  (docs/mboard/README.md, "Seen"). The Wii Menu's own letters send
  `image/x-wii-picture` (0x20001), and an empty body as one space.
- **A Mii in a letter:** the Wii Menu clears the Mii's favourite bit, and
  sets its local-only bit when isolated, before it sends it; `mboard_mii`
  and `mboard_send_msg` send the Mii as stored. A 1.1.0 item.
- **Play-history names:** the Wii Menu splits a long name into 2 lines of
  21 units; mboard writes it as one line.
- **The receive box's folder:** mboard reads and grows a folder to 1024
  entries (64 clusters). The Wii Menu has no such cap; it bounds `/mb` by
  message count (255 received, 127 to send). 255 messages of 2 entries (a
  long-name entry and its 8.3 entry) plus `.` and `..` are 512; the rest is
  room for the deleted entries (0xe5) the VF library leaves before a live
  one. That each name takes exactly 2 is not yet checked on a real full
  `wc24recv.mbx`.
- **Not done:** the Wii Menu makes `cdbwiiid.dat` itself (SHA-1 of the
  wireless MAC and `"uyy"`); mboard reads it, and without it takes the ID
  from a message already in `cdb.vff`. And it checks a friend's Wii number
  with check digits (`NWC24CheckUserId`), where mboard checks the range.

### Speed

Not measured yet. Three places could be slow on a full box: a cluster
search starts at cluster 2 every time; a message file is written 512 bytes
per IPC call; and without `cdbwiiid.dat` the play history reads every used
cluster of `cdb.vff` to find the console's ID. The measurement to take:
post a message of about 140 KiB on the dev Wii, timing it and counting IPC
calls, before changing any of them.

## Licence

Public domain: copy, change and ship it in anything, open or closed, with no
credit needed.
