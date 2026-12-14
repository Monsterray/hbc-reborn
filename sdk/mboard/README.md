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

Version 2.2.1 (`MBOARD_VERSION`). History:

- **1.0.0**: first shipped with HBC 1.10.9, numbered at the 2026-12 audit.
  In HBC 1.16.5 the play history keeps the Wii Menu's 10 titles, its
  "other" line and its sent-letter log, a receive box's folder holds all 255
  messages, a shorter rewrite frees the rest of its chain, a damaged file is
  refused, and nicknames stop at 10 units, as the Wii Menu has them.
- **1.0.1** (HBC 1.16.5): reads a folder to 1024 entries, so a message
  behind the entries of deleted ones is found; a byte 0xF5-0xFF in UTF-8
  text is U+FFFD rather than the start of a character; the quick start
  compiles as written.
- **2.0.0** (HBC 1.16.7): four things as the Wii Menu does them: the play
  history's console ID comes from the wireless MAC when `cdbwiiid.dat` is
  missing (`mboard_wiiid`), a title's name is two lines of 21 units
  (`mboard_play_name`), a Wii number must pass the Wii Menu's check
  (`mboard_wii_number_ok`), and a Mii sent to another Wii goes as no one's
  favourite and, when this Wii's Miis do not mingle, as local-only. API
  changes: `mboard_session.name` is `MBOARD_PLAY_NAME` (42) units in two
  lines; `mboard_play_vff` needs a `wiiid` (NULL is `MBOARD_E_ARG`);
  `mboard_env` has `isolated`. A run of clusters goes in one IOS call: a
  140 KiB letter makes 101 IOS calls, not 851 ([Speed](#speed)).
- **2.1.0** (HBC 1.16.8): sends the Wii Menu's daily Mii exchange letter
  (`mboard_send_exchange`); the play history's permission patch puts back
  only what it lifted (a play-history line 336 ms to 184 ms on the bench
  Wii, [Speed](#speed)).
- **2.2.0** (HBC 1.16.10): a channel's New (`icon_new`,
  `mboard_app_take`): a message can be an app message that makes a
  channel's icon say "New" on the Wii Menu, and a channel takes its own
  ([below](#a-channels-new)).
- **2.2.1** (HBC 1.16.13): `mboard_friends` and `mboard_book_parse` with `out` NULL count
  the contacts (they wrote through NULL); `mboard_app_take` starts ISFS
  before it asks for the title's group; every call's results in the
  header; comments and docs that match the code.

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
negative `MBOARD_E_*` code. Call from one thread at a time (mboard keeps
static work buffers), with ISFS free to use. Every call blocks until its
NAND work is done; pointers passed in are read during the call only, and
mboard keeps none. Only `mboard_send_msg` and `mboard_send_exchange` touch
the network (through KD, IOS's WiiConnect24 service). `MBOARD_VERSION` is
the version as a string, `"2.2.1"`.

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
| `MBOARD_E_ISOLATED` | -12 | `mboard_send_exchange`: this Wii's Miis do not mingle (the Mii database's isolation bit); nothing was written. |
| `MBOARD_E_NO_FRIENDS` | -13 | `mboard_send_exchange`: no confirmed Wii in the Address Book; nothing was written. |

`const char *mboard_strerror(result)` names any of them in English (0 is
"done", an unknown code "unknown error"): a static string, never NULL.

### Posting and sending

| Name | What it is |
| --- | --- |
| `MBOARD_TITLE_MAX` | 34: the longest sender name kept, in UTF-16 units; more is cut. |
| `MBOARD_BODY_MAX` | 1000: the longest text kept, in UTF-16 units; more is cut. |
| `MBOARD_FACE_SIZE` | 74: a Mii (RFLCharData, as the Mii database holds it). |
| `MBOARD_BOARD_MAX` | 0x1E000: board data at most. |
| `MBOARD_ATTACH_TOTAL` | 0x245B0: the photo and board data together stay under this. |
| `MBOARD_DELAY_MAX` | 240: hours a message can be held back. |
| `int mboard_post(title_utf8, body_utf8)` | A message on this Wii's board, with no Reply button. A `\n` in the body starts a new line. `MBOARD_OK`, or `MBOARD_E_ARG` (empty text), `MBOARD_E_NO_ID`, `MBOARD_E_BUSY`, `MBOARD_E_FULL`, `MBOARD_E_FORMAT`, `MBOARD_E_DENIED`, `MBOARD_E_IO` or `MBOARD_E_MEM`. |
| `mboard_msg` | Everything a message can carry: [the message](#the-message). |
| `int mboard_post_msg(&msg)` | A message on this Wii's board, with everything in `msg` (`title` and `body` are required). Results as `mboard_post`'s, and `MBOARD_E_TOO_BIG`. |
| `int mboard_send_msg(to_wii_number, &msg)` | The same message to another Wii by its 16-digit Wii number. `MBOARD_OK` when KD took the upload request, `MBOARD_QUEUED` when it waits for KD's next round. The other Wii files it when it next fetches mail, if each Wii has the other in its Address Book. The Mii goes as the Wii Menu sends one: not a favourite, and local-only ("don't mingle") when this Wii's Miis do not mingle (the Mii database's isolation bit; a missing or unreadable database counts as isolated, as `RFLiGetIsolation` has it). A number that fails `mboard_wii_number_ok` is `MBOARD_E_ARG`. |
| `int mboard_wii_number_ok(wii_number)` | 1 when a Wii number passes the Wii Menu's check (`NWC24CheckUserId`): unscrambled, it is a multiple of the polynomial 0x635, so a mistyped digit fails it (about 1 in 1000 typos still passes). 0 otherwise, and for 0 or more than 16 digits. |
| `int mboard_mii(slot, face)` | Reads slot 0-99 of this Wii's Mii database (`/shared2/menu/FaceLib/RFL_DB.dat`) into `MBOARD_FACE_SIZE` bytes, for `mboard_msg.face` or a contact's Mii. `MBOARD_E_NO_MII` for an empty slot, `MBOARD_E_ARG` for a bad slot or a NULL `face`, `MBOARD_E_FORMAT` when the database cannot be read as one, or a NAND error. |
| `int mboard_send_exchange(face, &seed)` | The Wii Menu's daily Mii exchange letter ([below](#the-daily-mii-exchange)). `MBOARD_OK` or `MBOARD_QUEUED`: it is in the send box, so record the exchange then (sdk/mii's `mii_exchange_sent`, `mii_db_save`). `MBOARD_E_ISOLATED`, `MBOARD_E_NO_FRIENDS`, or `MBOARD_E_ARG` for a Mii with no creation ID: nothing was written. |
| `MBOARD_EXCHANGE_TO`, `MBOARD_EXCHANGE_APP_ID` | 8, the most Wiis one exchange letter goes to; `0x48414341` ("HACA"), its application ID. |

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
| `icon_new` | 0, or a title code (a title ID's low 32 bits, e.g. `0x4c554c5a` "LULZ"): an app message instead of a letter. The Wii Menu does not file it on the board; it makes that channel's icon say "New" ([below](#a-channels-new)). `0x80000000` is `MBOARD_E_ARG`. |

Stationery (a letter's border, its icon on the board, and music) is made on
the PC with [tools/msgboard/stationery.py](../../tools/msgboard/stationery.py);
[stationery_themes.py](../../tools/msgboard/stationery_themes.py) makes five
examples.

#### The daily Mii exchange

Once a day the Wii Menu sends one Mii to the Wii's friends, and their Menus
read it, unseen, into their hidden Mii databases. sdk/mii picks the Mii and
keeps the date ([its README](../mii/README.md#the-daily-mii-exchange));
`mboard_send_exchange` sends the letter as the Menu 4.3U builds it
(`makeNWC24MsgforExchange_` at 0x814e9630, `commitHiddenDB` at 0x8133ed68):

- **To** every Address Book contact that is a Wii (type 1) and confirmed
  (status 2, or KD's bit, as `NWC24ReadFriendInfo` reads it), in slot order;
  never a pending Wii or an e-mail contact. With more than 8, the Menu's
  shuffle picks 8: for each `k` of the `n`, `seed = (seed + 0x02ED47B1) *
  0x032ED8B7`, then swap `k` with `seed % n`; the first 8 go. `seed` is the
  chain `mii_exchange_pick` used, carried on (NULL: one from the clock).
- **One message** to all of them (an SMTP `RCPT TO` each, one folded `To:`),
  of the Menu's own type with application ID "HACA" and group 0001
  (`X-Wii-AppId: 2-48414341-0001`), the Mii as `X-WiiFace` sent not
  favourite and not local-only, and no text, LED pattern, alt name or board
  headers (`text/plain; charset=us-ascii`, `7bit`, empty).
- **Nothing** when this Wii's Miis do not mingle (`MBOARD_E_ISOLATED`) or no
  Wii qualifies (`MBOARD_E_NO_FRIENDS`).

It mails other people's Wiis: the host tests check its bytes, and no test
sends one from a Wii.

#### A channel's New

A message with `icon_new` set is an app message: the Wii Menu reads its
title code and makes that channel's icon say "New" (the banner's `New`
group), until the Menu next starts. The Menu never deletes app messages; the
channel takes them.

| Name | What it is |
| --- | --- |
| `MBOARD_TEXT_MAX` | 3000 (`3 * MBOARD_BODY_MAX`): the UTF-8 bytes of a taken text at most. |
| `mboard_app_msg` | A taken app message: `id` (its id in the receive box), `from` (the sender's Wii number), `utc` (sent, seconds since 1970 UTC, whole minutes), `text` (UTF-8, NUL-terminated, `\n` between lines, cut at `MBOARD_TEXT_MAX`; `""` when the file is gone or its text is in a form not decoded). |
| `int mboard_app_take(code, out, max)` | Takes this Wii's receive-box app messages (app or app-hidden type) whose `icon_new` is `code`, oldest first: each one's text into `out` (up to `max` of them; `out` NULL or `max` 0: none), then deletes it, as the SDK's `NWC24DeleteMsg()` does. `code` 0: the running title's own code (from ES), as a channel clears its own "New". Returns how many it deleted, all of them, also past `max`. A message the Wii Menu cannot read either (its flags or LED word, `NWC24iIsMsgObjReadable()`) stays. `MBOARD_E_BUSY` when KD will not let go of the mailbox. |

Take deletes only the app messages for its code: letters on the board and
other channels' app messages stay. The icon keeps saying "New" until the Wii
Menu next starts. How the Menu finds them, and what is proven:
[docs/mboard/README.md, "A channel's New"](../../docs/mboard/README.md#a-channels-new).

### The play history

| Name | What it does |
| --- | --- |
| `int mboard_log_play(name_utf8, id, seconds)` | A line in today's "Today's Play History", ending now, as the Wii Menu logs a disc. `name`: UTF-8, on two lines of up to 21 UTF-16 units, as the Wii Menu shows a title's name (`mboard_play_name`). `id`: 1-6 ASCII letters or digits that tell titles apart (a disc's game ID, a channel's four letters); lines with the same name and ID on one day are added together. A line shows as 1 minute to 23:59. The day holds 10 titles, as the Wii Menu's; later ones add their time to its one "other" line (`MBOARD_COMBINED`). Needs AHBPROT. Returns `MBOARD_OK` (a new line today), `MBOARD_COMBINED` or `MBOARD_CREATED` (today's first line, a new message). A new message is headed by the console's ID, as the Wii Menu takes it: `data/nocopy/cdbwiiid.dat` when it is its 0x28 bytes, else `mboard_wiiid` of the wireless MAC; `MBOARD_E_IO` when neither can be read. |

### The Address Book

`/shared2/wc24/nwc24fl.bin`. Each call pauses KD around the file, as KD
reads and writes it too (`MBOARD_E_BUSY` when it cannot).

| Name | What it is |
| --- | --- |
| `MBOARD_FRIENDS` | 100: contacts at most. |
| `MBOARD_FRIENDS_SIZE` | 32864: the file's size in bytes. |
| `MBOARD_NICK_MAX` | 10: a nickname's UTF-16 units at most; the Wii Menu wants a NUL within 11. |
| `mboard_friend` | `slot` (0-99), `type` (1 a Wii, 2 an e-mail address), `confirmed` (both Wiis have registered each other), `wii_number`, `email` (cut at 63 bytes), `nick` (UTF-16, NUL-terminated), `mii_id` (the contact's Mii as its creation ID; 0 for none). |
| `int mboard_friends(out, max)` | Every contact into `out`, up to `max`, in slot order; returns how many. `out` NULL: only counts them. `MBOARD_E_BUSY`, `MBOARD_E_FORMAT` or a NAND error, as for the calls below. |
| `int mboard_friend_add(wii_number, nick_utf8, mii)` | Adds a Wii as the Wii Menu does: pending until both Wiis have registered each other (KD sends the registration). `nick`: 1-`MBOARD_NICK_MAX` units (more is `MBOARD_E_ARG`, as the Wii Menu refuses it). `mii`: a Mii to show for it, or NULL. Returns the slot, `MBOARD_E_FULL`, or `MBOARD_E_ARG` (a number already there, or one that fails `mboard_wii_number_ok`, or a Mii with no creation ID). |
| `int mboard_friend_set(slot, nick_utf8, mii)` | Changes a contact's nickname and Mii (either NULL: keep it). The address cannot change: remove the contact and add it again. Returns the slot, or `MBOARD_E_ARG` (an empty or bad slot, a bad nickname, a Mii with no creation ID). |
| `int mboard_friend_remove(slot)` | Removes the contact in `slot`: `MBOARD_OK`, or `MBOARD_E_ARG` for an empty or bad slot. |

### The cores, on any storage

The calls above read the console's settings and clock, open the files
through IOS, and call these. Define `MBOARD_NO_OGC` to build `mboard.c`
without libogc: then only these exist (HBC builds it so, for its play log,
and `tests/host/mboard_host` runs them on PC images).

| Name | What it does |
| --- | --- |
| `int mboard_utf16(out, max, utf8)` | UTF-8 to UTF-16, at most `max` units; a bad sequence becomes U+FFFD, and a character that needs a surrogate pair with one unit left ends the text there (never half a pair). Returns the units written. |
| `MBOARD_TICKS_PER_SEC` | 60,750,000: libogc's `gettime()` ticks a second, counted from 2000-01-01, local time. |
| `mboard_io` | `{ ctx, read, write }`: reads and writes `len` bytes of a file at a byte offset; each returns 0 when all of them moved, anything else is a failure and the core stops with `MBOARD_E_IO`. `ctx` is passed back as given. |
| `mboard_env` | The Wii number and mail domain (`nwc24msg.cfg`: `"@rc24.xyz"` for WiiLink, `"@wii.com"`), the posting title's four letters and maker code, the UTC time in seconds since 1970, the local time in ticks, and `isolated` (the Mii database's isolation bit, for a Mii sent to another Wii). |
| `MBOARD_RECV_CTL_SIZE`, `MBOARD_SEND_CTL_SIZE` | 0x8000 and 0x4000: `wc24recv.ctl` and `wc24send.ctl`. |
| `int mboard_post_box(ctl, &mbx, &env, &msg)` | Posts into a whole `wc24recv.ctl` (updated in place: write it back when the result is `MBOARD_OK`) and `wc24recv.mbx`. |
| `int mboard_send_box(ctl, &mbx, &env, to, &msg)` | The same for `wc24send.ctl` and `wc24send.mbx`. This Wii's own number as `to` is `MBOARD_E_ARG`: post that instead; so is one that fails `mboard_wii_number_ok`. A face is sent as `mboard_send_msg` sends it, with `env->isolated`. |
| `MBOARD_PLAY_LINE`, `MBOARD_PLAY_NAME` | 21 and 42: a play-history name's line, and its two lines, in UTF-16 units. |
| `mboard_session` | A play session: `name` (`MBOARD_PLAY_NAME` UTF-16 units: line 1 in 0-20, line 2 in 21-41, each NUL-padded), `id` (6 ASCII bytes, NUL-padded), `start` and `end` in ticks, local time (`start` no later than `end`). |
| `int mboard_play_name(name, utf8)` | UTF-8 to a session's `name`: a `\n` starts line 2; without one a name longer than a line goes on into line 2. Each line is cut at 21 units, never in half a surrogate pair. Returns the units kept (0: an empty name). |
| `void mboard_wiiid(mac, wiiid)` | The console's 8-byte ID from its wireless MAC, as the Wii Menu makes `cdbwiiid.dat` (`CDBInitHashedMacAddr`): the first 8 bytes of SHA-1(MAC + `"uyy"`). |
| `int mboard_play_vff(&cdb, &session, now, wiiid)` | Writes a play session into the Wii Menu's `cdb.vff`, with `now` (ticks) as the file's time; results as `mboard_log_play`'s. `wiiid`: the console's 8-byte ID (the first 8 bytes of `data/nocopy/cdbwiiid.dat`, or `mboard_wiiid`) for a new message. `MBOARD_E_ARG` when `end` is before `start` or `wiiid` is NULL. |
| `mboard_book_parse`, `_add`, `_set`, `_remove` | The Address Book on a whole `nwc24fl.bin` image, changed in place; write it back when the result is 0 or more. `mii_id`: a Mii's creation ID (8 bytes at RFLCharData 0x18), or NULL. `mboard_book_parse(fl, NULL, 0)` counts the contacts. |
| `int mboard_exchange_to(fl, &seed, to)` | The exchange letter's recipients from a whole `nwc24fl.bin` image: their Wii numbers (0-8 of them), as `mboard_send_exchange` picks them. |
| `int mboard_exchange_box(ctl, &mbx, &env, fl, face, &seed)` | The exchange letter into a whole `wc24send.ctl` and `wc24send.mbx`, as `mboard_send_box`. `env`'s `app_id` and `group_id` are not used (the letter is the Wii Menu's); `env->isolated` refuses it. |
| `int mboard_take_box(ctl, &mbx, code, out, max)` | `mboard_app_take`'s core on a whole `wc24recv.ctl` (updated in place: write it back when the result is more than 0) and `wc24recv.mbx`. `code`: a title code; 0 or `0x80000000` is `MBOARD_E_ARG`. |

### What it changes on the Wii

| Part | What changes | How long it lasts |
| --- | --- | --- |
| Posting | Writes into this Wii's WiiConnect24 receive box (`/shared2/wc24/mbox/wc24recv.*`), as a game's message to its own Wii is delivered. The Wii Menu files it on the board the next time it starts. | On the board like any other message. The library never deletes one; a full receive box refuses the post (`MBOARD_E_FULL`) rather than dropping old mail as the Wii Menu would. |
| Taking app messages | Deletes the receive box's app messages for one title code (`mboard_app_take`), never a letter or another code's. | For good. |
| Sending, the Mii exchange | Writes into the send box (`wc24send.*`) and asks KD to upload it now; the exchange also reads the Address Book. | Until KD has sent it. |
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
- The address of an existing contact cannot change.

### Files and tests

| File | What it is |
| --- | --- |
| `mboard.h`, `mboard.c` | The library. |
| `examples/minimal/` | The smallest app; CI builds it with `-Werror`. |
| [docs/mboard/README.md](../../docs/mboard/README.md) | Every call, the files and IOS calls, what can go wrong, and the proof on a Wii. |
| [docs/mboard/storage.md](../../docs/mboard/storage.md) | How the board stores a message, and what sets the sender, icon, contents and stationery. |
| [docs/mboard/play-log.md](../../docs/mboard/play-log.md) | The play history. |
| `tests/host/test_mboard.py` (with `tests/host/mboard_host`) | The cores on PC images: posting, sending, the play history (against `tools/msgboard/cdb_log.py`, the reference writer), the Address Book, the Mii exchange letter, damaged and full files. |
| `tests/dolphin/dolphin_mboard.py` | A post and a play-log line in Dolphin, filed by the real Wii Menu 4.3U (`--full`: with a Mii, a photo and board data). |
| `tests/wii/wii_mboard.py` | The same on the bench Wii as queue steps (backup, post, play, full, ...), checked byte for byte. |
| `tests/apps/mboard_app` | The test DOL `wii_mboard.py` and `dolphin_mboard.py` run: posts, play-log lines and the measured runs, every IOS call counted and timed. |
| `tests/apps/wc24new` | A test DOL for a channel's New: `list`, `post CODE TEXT`, `send WIINUMBER CODE TEXT`, `take CODE`. |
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
- **The receive box's folder:** mboard reads and grows a folder to 1024
  entries (64 clusters). The Wii Menu has no such cap; it bounds `/mb` by
  message count (255 received, 127 to send). 255 messages of 2 entries (a
  long-name entry and its 8.3 entry) plus `.` and `..` are 512; the rest is
  room for the deleted entries (0xe5) the VF library leaves before a live
  one. That each name takes exactly 2 is not yet checked on a real full
  `wc24recv.mbx`.

Done as the Wii Menu does it since 2.0.0 (checked the same way):

- **The console ID** (`CDBInitHashedMacAddr` at 0x8148fd3c): the Wii Menu
  reads `cdbwiiid.dat` and uses it only when it is exactly 0x28 bytes;
  otherwise it hashes the wireless MAC and `"uyy"` with SHA-1 and writes the
  20-byte digest and 20 zero bytes there. Every `cdb.vff` message carries
  the digest's first 8 bytes at +8. mboard reads the file by the same rule
  and falls back on the hash; it never writes the file (the Wii Menu does,
  at its next start). Before 2.0.0 it took the ID from a message already in
  `cdb.vff`, reading every used cluster, and an empty file had none.
- **A Wii number** (`NWC24CheckUserId` at 0x814adfac): the number is
  unscrambled (`getUnScrambleId`: an XOR, a rotate, a nibble table, a byte
  order, a rotate and an XOR, in 53 bits), and what is left must be a
  multiple of the polynomial 0x635. Its other refusal, a development
  console's own number, does not apply to a retail Wii. IOS's KD makes the
  numbers the same way (Dolphin's `NWC24MakeUserID`); tests make numbers so
  and check real ones.
- **Play-history names** (`create_playlog_text` at 0x81340dec): a record's
  84-byte name field is two lines of 21 units, line 2 at +42 bytes, shown
  on its own line when its first unit is not 0.
- **A Mii in a letter** (`RFLiSetOfficial2NWC24Msg` at 0x814e93d0, called
  when the Wii Menu sends a letter): the Mii's favourite bit (byte 1 bit 0)
  is cleared, and its local-only bit (byte 0x21 bit 2) set when
  `RFLiGetIsolation` says this Wii's Miis do not mingle (bit 31 of the
  database's word at 0x1CEC; a missing or broken database counts as
  isolated). mboard reads that bit itself, so it needs no other library;
  [sdk/mii](../mii/README.md) names the same bits. A post to this Wii keeps
  the Mii as given.

### Speed

Measured on the bench Wii (2026-12-08, `tests/wii/wii_mboard.py measure`:
`mboard_post_msg` with a Mii, a 140 KiB photo and board data, 232,512 bytes
written, then a play-history line; every IOS call counted and timed by
`tests/apps/mboard_app`):

| | 1.0.1 writes | 2.0.0 writes |
| --- | --- | --- |
| The letter: IOS calls | 851 (418 seeks, 393 writes) | 101 (30 seeks, 31 writes) |
| The letter: seeks and writes | 177 ms | 120 ms |
| The letter: in all | 825 ms | 793 ms |
| A play-history line | 337 ms, 98 ms of it in IOS | 336 ms, 97 ms in IOS (2.1.0: 184 ms) |

2.0.0 writes a run of consecutive clusters in one call (and the FAT's
changed sectors in one call per copy), and seeks once per call. The rest of
the letter's time is not mboard's own I/O: opening `/dev/net/kd/time` (for
the UTC time) took 510 ms, and closing the two written files 141 ms (IOS's
NAND file system saving its state). Finding a free cluster from cluster 2
each time costs about 4 ms, so it stays.

The slow KD open is once per run: KD is still starting after the IOS reload
that launched the app. With two letters in one run (`mboard_app full2`, jobs
20261209-145101-bddc2c and 20261209-145522-c7f9e1, the same both times), the
app's own first open took 790 ms, the first letter's 510 ms, then the
second letter's and every later open 0 ms; the second letter took 361 ms in
all, not 791. The next app's first open, after its own IOS reload, took 790
ms again. It is KD's start, not mboard's work, so mboard leaves it: at most
the first letter of a run pays it. Whether it ends after a time or after
the first opens was not measured.

The play-history line spent 237 ms of its 336 ms finding IOS's permission
check in MEM2, a byte at a time, twice: 119 ms to lift it and 119 ms to put
it back (devwii, job 20261209-145101-bddc2c). Since 2.1.0 the lift reads a
word at a time and keeps where it patched, and the restore goes straight
there: 85 ms and 1 us, and the line takes 184 ms (job 20261209-145522-c7f9e1).
The Homebrew Channel's own patch (`channel/channelapp/source/nandperm.c`)
does the same.

## Licence

Public domain: copy, change and ship it in anything, open or closed, with no
credit needed.
