# mii

*Miis in your homebrew: read them, make them, save them, draw them.*

| | |
| --- | --- |
| **Files** | [`mii.h`](mii.h) and [`mii.c`](mii.c) for the data; [`miidraw.h`](miidraw.h), [`miidraw.c`](miidraw.c), [`miibody.c`](miibody.c) and [`miifx.c`](miifx.c) for drawing |
| **Needs** | libogc 3 (HBC's) or libogc2; `-lwiiuse -lbte -logc -lm` on the Wii. The parts that only touch bytes build on a PC with `-DMII_NO_OGC`. Drawing needs the user's own Wii files on the SD card |
| **Licence** | Public domain |
| **Changes on the Wii** | Only when you save: the Mii database or a Wii Remote's Miis (see [below](#what-it-changes-on-the-wii)) |
| **Needs AHBPROT** | No ([below](#what-needs-ahbprot)) |
| **Since** | HBC 1.10.11 (drawing: 1.10.21) |

Version 2.1.1 (`MII_VERSION`, the data part), drawing 2.6.1
(`MIIDRAW_VERSION`), after HBC 1.16.12; [Versions](#versions) has the history.

**Contents:** [What it does](#what-it-does) · [Quick start](#quick-start) ·
[Add it to your app](#add-it-to-your-app) · [Reference](#reference) ·
[Design notes](#design-notes) ·
[Wii Menu behaviours not implemented](#wii-menu-behaviours-not-implemented) ·
[For someone to add](#for-someone-to-add) · [Versions](#versions) ·
[Docs and tests](#docs-and-tests) ·
[What it changes on the Wii](#what-it-changes-on-the-wii) · [Limits](#limits) ·
[Licence](#licence)

## What it does

`mii` gives homebrew what the Wii's own Mii library (RFL) gives games:

- **A Mii as a struct.** It reads and writes the 74 bytes every Wii file
  holds, and checks a Mii as the Wii does, saying why one fails.
- **New Miis.** It makes a plain Mii to edit or a random one, and gives a Mii
  a new creation ID as the Mii Channel does.
- **`.mii` files.** It imports them, and exports the 74-byte form and the
  76-byte form with a CRC.
- **The Mii database** (`RFL_DB.dat`). It reads, adds, changes and removes
  the Mii Channel's 100 Miis, and the hidden database of Miis met on letters
  and Remotes. It never writes a database whose CRC is wrong.
- **The Wii Menu's habits.** It picks the Mii for the Menu's daily Mii
  exchange between friends and keeps its date, picks hidden Miis at random
  or by age as games get them, and prepares a Mii for a letter as the Menu
  does. Sending a letter is [sdk/mboard](../mboard)'s.
- **A Wii Remote's Miis.** It reads and writes the 10 Miis a Remote carries
  (`mii_remote_read()` and `mii_remote_write()`).
- **Drawing.** It draws a Mii with GX: the head as the Wii draws it, from the
  user's own face models (`sd:/wiimenu/mii/RFL_Res.dat`, saved with HOME > HBC > Save
  Wii Menu art), all seven expressions, and a body, posed. Capture it into a
  texture with alpha, make a head icon, or draw it in your own 3D scene.
  HBC's avatar ([avatar.c](../../channel/channelapp/source/avatar.c)) is the
  worked example: your favourite Mii stands beside the app list, breathes,
  looks around, blinks, smiles and waves, looks at the Wii Remote's pointer,
  and A on it shows the next Mii.

[examples/minimal](examples/minimal) is a whole program that uses the data
part (CI builds it with `make -C sdk/mii/examples/minimal`). It lists this
Wii's Miis and the Miis on Wii Remote 1; A adds a random Mii named "Example"
to the Mii Channel's plaza (it asks first), HOME leaves.
[examples/draw](examples/draw) draws one Mii with GX.

## Quick start

Each call that can fail returns 0 or more, or a negative `MII_E_*` code
(`mii_strerror()` names it). The snippets need:

```c
#include <stdio.h>
#include <string.h>
#include <gccore.h>
#include <ogc/lwp_watchdog.h>   // gettime()
#include <wiiuse/wpad.h>
#include "mii.h"
```

Read every Mii:

```c
mii_db db = { 0 };
mii m;
char name[MII_NAME_UTF8_MAX];

int r = mii_db_load(&db);      // MII_E_NO_FILE: the Mii Channel has never been opened
if (r < 0) {
    printf("%s\n", mii_strerror(r));
    return;
}
for (int i = 0; i < MII_DB_SLOTS; ++i)
    if (mii_db_get(&db, i, &m) == MII_OK) {
        mii_get_name(m.name, name, sizeof(name));
        printf("%d: %s, likes %s\n", i, name, mii_color_name(m.fav_color));
    }
mii_db_free(&db);
```

Make a Mii and add it to the plaza:

```c
uint32_t seed = (uint32_t) gettime();
mii m;
const char *why;

mii_random(&m, MII_ANY, MII_ANY, &seed);   // or mii_default(&m, MII_FEMALE)
mii_set_name(m.name, "Homebrew");
mii_set_name(m.creator, "My App");
m.height = 90;               // 0 shortest .. 128 tallest (64 the middle)
m.build = 40;                // 0 thinnest .. 128 heaviest
m.birth_month = 10;          // 0/0 for no birthday
m.birth_day = 24;
m.fav_color = MII_GREEN;
m.favorite = 1;              // starred in the Mii Channel
m.local_only = 0;            // 0: Mingle on
if (mii_make_id(&m) < 0 || mii_check(&m, &why) != MII_OK)
    return;                  // why says what the Wii would refuse

mii_db db = { 0 };
if (mii_db_load(&db) == MII_OK) {
    int slot = mii_db_add(&db, &m);         // the first free slot, or MII_E_FULL
    int r = slot < 0 ? slot : mii_db_save(&db);
    if (r == MII_E_IO || r == MII_E_VERIFY)
        r = mii_db_save(&db);               // a save that did not finish may be retried
    // MII_E_CHANGED: someone else wrote the file; load it again and add again
    mii_db_free(&db);
}
```

Draw one (all six files, [below](#add-it-to-your-app); the whole program,
with GX set up, is [examples/draw](examples/draw)):

```c
#include "miidraw.h"

static mii_model model;
static mii_body body;
static int anim;

// Once, outside the frame loop, after fatInitDefault() (about 0.1 s).
int load_mii(void) {
    mii_res res;
    mii m;
    int r = mii_res_load(&res, NULL);   // sd:/wiimenu/mii/RFL_Res.dat; MII_E_NO_FILE:
    if (r < 0)                          // ask the user to run Save Wii Menu art
        return r;
    r = mii_get(0, &m);                 // or any Mii you have
    if (r == MII_OK)
        r = mii_model_make(&res, &m, 128, &model);
    mii_res_free(&res);                 // the model keeps what it needs
    if (r < 0)
        return r;
    if (mii_body_load(&body, m.sex == MII_FEMALE ? MII_BODY_FEMALE_PATH
                                                 : MII_BODY_MALE_PATH) == MII_OK)
        mii_model_set_body(&model, &body);   // the Wii's own; else the library's
    anim = 1 + mii_body_anim(&body, "bodyWait");   // 0 without it: stand still
    return MII_OK;
}

// Each frame, in your 3D pass: the Mii in a viewport of w x h pixels,
// framed by mii_view. mii_draw changes GX state: set yours again after.
void draw_mii(const GXRModeObj *rmode, int x, int y, int w, int h, float seconds) {
    // mii_view's aspect is the viewport's shape on the TV, not w / h:
    // see "Ways to draw it" below.
    float screen = CONF_GetAspectRatio() == CONF_ASPECT_16_9 ? 16.0f / 9 : 4.0f / 3;
    float aspect = screen * w * rmode->efbHeight / ((float) h * rmode->fbWidth);
    mii_pose pose = { 0 };
    Mtx44 proj;
    Mtx view;

    pose.anim = anim;
    pose.frame = mii_anim_frame(&body, anim, seconds, NULL);
    pose.expression = MII_EXPR_SMILE;
    GX_SetViewport(x, y, w, h, 0, 1);
    mii_view(&model, &pose, aspect, 0.04f, MII_VIEW_FOVY, proj, view);
    GX_LoadProjectionMtx(proj, GX_PERSPECTIVE);
    mii_draw(&model, &pose, view, NULL);
}
```

## Add it to your app

- Copy `mii.h` and `mii.c` into your project. To draw, copy all six files:
  `mii.h`, `mii.c`, `miidraw.h`, `miidraw.c`, `miibody.c` and `miifx.c`.
  Drawing calls the body and effects code, so without `miibody.c` and
  `miifx.c` the link misses `mii_body_world`, `mii_body_shadow` and
  `mii_fx_draw`. Compile the `.c` files as C.
- Link with

  ```
  -lwiiuse -lbte -logc -lm
  ```

  in that order, as [examples/minimal/Makefile](examples/minimal/Makefile)
  does ([examples/draw](examples/draw) puts `-lfat` first for its SD card).
  The library uses wiiuse for the Remote and libogc's network code for the
  Wi-Fi MAC, even if your app uses neither.
- With `-DMII_NO_OGC`, the parts that only touch bytes build on a PC, for
  tools and tests.
- **Your own matrix maths.** libogc's `guMtxConcat` (paired-single
  `ps_guMtxConcat`) loads a constant with a `psq_l` through `r13`, whose
  offset has 12 bits. devkitPPC's linker scripts put the small-data base
  32 KiB past `.sdata`, so the offset is cut short and the load reads the
  wrong word: every product it makes is off. The library uses the C one.
  For your own calls, use `c_guMtxConcat`, or set the base at the start of
  `.sdata` in your linker script (`_SDA_BASE_ = .;`, as HBC's `newrvl.ld`
  does). Check with `powerpc-eabi-objdump -d app.elf | grep 'psq_l.*(r13)'`:
  the last-but-one number must be 0.
- **Builds with libogc 3 and libogc2.** HBC uses libogc 3; every function
  here also compiles and links with devkitPPC r41-2 and libogc2.
- **Your GX FIFO in MEM1** (if you draw). Make it a static array
  (`static u8 fifo[SIZE] ATTRIBUTE_ALIGN(32);`), not `memalign` from the
  heap: once MEM1's part of the heap runs out, the heap gives MEM2, and a
  GPU fed its commands from MEM2 stalled at random on a real Wii (never in
  Dolphin). HBC lost days to this when linking this library grew its .bss
  ([docs/history/1.10.md](../../docs/history/1.10.md), 1.10.26). A Mii adds
  under 2 KB of commands a frame (its lists and arrays stay in memory, where
  the GPU reads them).

### What needs AHBPROT

Nothing. The database goes through IOS's file calls, the Remote through
wiiuse, the Wi-Fi MAC through libogc's network calls and drawing through GX;
the library reads no Hollywood register.

## Reference

### Rules for every call

- A call that can fail returns 0 or more, or a negative `MII_E_*` code
  ([errors](#errors)).
- No call changes the `mii` you pass in. `mii_db_put` and the others store a
  copy, which may differ (`local_only`, `favorite`): read the slot back to
  see what was stored.
- Call from one thread. The Wii calls share static buffers.
- The Wii calls block ([times](#limits)): call them outside your frame loop.

### Read and check

| Name | What it does |
| --- | --- |
| `const char *mii_strerror(int result)` | Names an `MII_E_*` code. |
| `const char *mii_color_name(int fav_color)` | `"red"` to `"black"`; `"?"` out of range. |
| `void mii_unpack(const uint8_t raw[MII_SIZE], mii *m)` | The 74 bytes to the struct. Checks nothing. |
| `void mii_pack(const mii *m, uint8_t raw[MII_SIZE])` | The struct to the 74 bytes of a `.mii` file. Keeps only each field's own bits (a value out of range is cut). |
| `int mii_check(const mii *m, const char **why)` | `MII_OK` if the Wii would accept the Mii (RFL's `RFLiCheckValidInfo`, every field in range, creation ID not 0); else `MII_E_INVALID`, and `*why` (if not NULL) names the first problem, such as "eyebrow Y below 3". The Wii drops a Mii it refuses on a letter or a Remote without a word, so check one you built yourself. |
| `int mii_set_name(uint16_t name[MII_NAME_MAX], const char *utf8)` | UTF-8 in. Returns the UTF-16 units kept, at most 10. A longer name is cut at a whole character; bytes that are not UTF-8 become U+FFFD. |
| `int mii_get_name(const uint16_t name[MII_NAME_MAX], char *utf8, size_t size)` | UTF-8 out. Returns the length written, always NUL ended. A buffer under `MII_NAME_UTF8_MAX` bytes may cut the name, at a whole character. |
| `int mii_get(int slot, mii *m)` | One Mii from the 100 slots, without keeping the database. |

### Make and edit

| Name | What it does |
| --- | --- |
| `void mii_default(mii *m, int sex)` | A plain Mii to edit: every part in range, named "Mii", height and build in the middle, no creation ID. `sex` is `MII_MALE` or `MII_FEMALE`. |
| `void mii_random(mii *m, int sex, int age, uint32_t *seed)` | A random Mii in the Wii's proportions. `sex`: `MII_MALE`, `MII_FEMALE`, `MII_ANY`. `age`: `MII_CHILD`, `MII_ADULT`, `MII_ELDER`, `MII_ANY`. `*seed` is any number (the time, say) and is advanced, so a loop makes a different Mii each time. Named "Mii", no creation ID. |
| `int mii_make_id(mii *m)` | A new creation ID on `m`, from this Wii's clock and Wi-Fi MAC. Each call gives a new ID, even within the same 4 seconds. |
| `int mii_is_home(const mii *m)` | 1 if `m` was made on this Wii: its ID's second word is this Wii's, and it is not a DS or temporary ID (RFLiIsMyHomeID). |
| `int mii_wifi_mac(uint8_t mac[6])` | This Wii's Wi-Fi MAC, which RFL builds its IDs from. Needs no `net_init()`. Just after an app is launched from HBC the first call waits up to 8 s for IOS's network module. The answer is kept; after `MII_E_IO` the next call asks again at once. |
| `int mii_id_empty(id)`, `int mii_same_id(a, b)` | Is the creation ID all zero (no Mii), and are two IDs equal. |
| `uint32_t mii_id_flags(id)`, `uint32_t mii_id_time(id)` | The flags (`MII_ID_NORMAL`, `MII_ID_DS`, `MII_ID_TEMP`) and the creation time: seconds since 2006-01-01 00:00 (local time on the Wii that made it), a multiple of 4. |
| `void mii_id_make(id, uint64_t ticks, const uint8_t mac[6])` | The ID RFL makes, from the time alone (`ticks`: libogc's `gettime()`, 60.75 MHz since 2000-01-01). Two IDs made within the same 4 seconds are the same; `mii_make_id` avoids that. |
| `uint32_t mii_id_home(const uint8_t mac[6])` | The ID's second word for a MAC. A Mii whose second word matches was made on that Wii (RFL's "home" Mii). |
| `uint16_t mii_crc16(const void *data, size_t size)` | CRC-16/XMODEM (polynomial 0x1021, start 0), as every Mii CRC on the Wii. |
| `void mii_store(raw, uint8_t out[MII_STORE_SIZE])` | The 74 bytes plus the CRC: the 76-byte form (RFLStoreData). |
| `int mii_import(const void *file, size_t size, mii *m)` | A 74-byte (`.mii`) or 76-byte file. The CRC of the 76-byte form must match (`MII_E_CRC`). Any other size, such as a 3DS or Wii U Mii, is `MII_E_ARG`. The Mii is not checked: call `mii_check` before storing it. |

### The Mii database

`/shared2/menu/FaceLib/RFL_DB.dat`: 100 slots in the Mii Channel's order (its
plaza), and the hidden database of up to 10,000 Miis this Wii has met (on
letters, from Remotes, by mingling), oldest first, that games can see; the
Mii Channel shows them only as the Mii Parade's crowd (newest first), where
the user can delete one or bring it to the plaza. Start from a zeroed `mii_db`, or one `mii_db_free`
emptied; read its fields only through these calls.

| Name | What it does |
| --- | --- |
| `int mii_db_load(mii_db *db)` | Reads `RFL_DB.dat` (about 780 KB, from the heap) and checks it. Any title may. `MII_E_NO_FILE` if the Mii Channel has never been opened. If the Wi-Fi MAC cannot be read, `db->home` stays 0 and other Wiis' Miis are stored as given. |
| `int mii_db_save(mii_db *db)` | Writes the changes back, then reads them back. `MII_E_CHANGED` if someone else wrote the file since the load. After `MII_E_IO` or `MII_E_VERIFY`, call it again. |
| `int mii_db_attach(mii_db *db, uint8_t *file, size_t size)` | Uses a database already in memory (`MII_DB_FILE_SIZE` bytes, kept by you and not freed by `mii_db_free`); `MII_E_FORMAT` unless the Wii could read it. For PC tools. On a Wii, `mii_db_save` would write it over the Wii's file only if that file still has the CRC this one had. |
| `void mii_db_free(mii_db *db)` | Frees what `mii_db_load` took. |
| `int mii_db_get(db, slot, mii *m)` | A copy of the slot's Mii; `MII_E_EMPTY` for none. |
| `int mii_db_count(db)` | How many slots are used. |
| `int mii_db_free_slot(db)` | The first free slot, or `MII_E_FULL`. |
| `int mii_db_find(db, id)` | The slot holding that creation ID, or `MII_E_EMPTY`. |
| `int mii_db_put(db, slot, m)` | Puts a copy of `m` in the slot, replacing what is there. Must pass `mii_check` and not have a temporary ID (`MII_E_INVALID`), and must not be in another slot (`MII_E_EXISTS`). As RFL does: a hidden-database entry with the same creation ID is removed (one Mii, one place), and a Mii made on another Wii (`db->home` known and not matching) is stored local only. |
| `int mii_db_add(db, m)` | The same in the first free slot; returns the slot, or `MII_E_FULL`. |
| `int mii_db_remove(db, slot)` | Empties the slot. |
| `int mii_db_isolated(db)` | 1 if the Mii Channel's mingling is off for the whole Wii ("isolation"). RFL then stores Miis put on a Remote as local only; do the same. Also 1 with no database (`NULL`, or none attached), as RFL answers when the database is missing or broken (RFLiGetIsolation). |
| `int mii_hidden_count(db)` | How many hidden Miis. |
| `int mii_hidden_first(db)`, `int mii_hidden_next(db, index)` | Walk the hidden database oldest first: `for (i = mii_hidden_first(db); i >= 0; i = mii_hidden_next(db, i))`. Both return -1 at the end. An index stays the Mii's until it is removed. |
| `int mii_hidden_get(db, index, m)` | A hidden Mii. Hidden Miis keep no birthday, favourite or creator's name. `MII_E_FORMAT` if the data and its table name different Miis, or the Mii fails `mii_check` (RFL calls it broken). |
| `int mii_hidden_find(db, id)` | The index holding that creation ID. |
| `int mii_hidden_put(db, m)` | Adds or updates a copy, as RFL does: in its own place if there, else in a free one, else in place of the oldest. Returns the index. `MII_E_INVALID` if it fails `mii_check`, has a temporary ID or is local only; `MII_E_EXISTS` if it is in the 100 slots, or is one of this Wii's own (`db->home`) already there, which RFL never updates. Isolation is not checked: the Wii Menu refuses a Mii that comes on a letter while `mii_db_isolated` (RFLiNWC24Msg2HiddenAsync), so do the same for Miis from letters. |
| `int mii_hidden_remove(db, index)` | Removes a hidden Mii. |
| `int mii_hidden_pick(db, how, sex, n, int *out, uint32_t *seed)` | Up to `n` hidden Miis' indexes into `out`, as RFL's "middle database" gives them to games: `MII_PICK_RANDOM` picks at random among those of `sex` (`MII_MALE`, `MII_FEMALE` or `MII_ANY`; `*seed` is any number and is advanced, as in `mii_random`); `MII_PICK_OLDEST` and `MII_PICK_NEWEST` take them from either end and want `sex` `MII_ANY` (`MII_E_ARG` otherwise): the Wii Menu's RFL filters by sex only its random picks. Returns how many; Miis `mii_hidden_get` refuses are left out, so it can be fewer than `n`. |
| `int mii_db_format(uint8_t *file, size_t size)` | A new database in memory (`MII_DB_FILE_SIZE` bytes) as RFL formats one: no Miis, and isolation on, as the Wii Menu makes a database that a Mii reaches before the Mii Channel ever ran. `mii_db_attach` takes it. `mii_db_load` never makes the file. |

### The daily Mii exchange

Once a day, when it starts, the Wii Menu sends one Mii to up to 8 of the
Wii's friends, and the other Wiis' Menus read it, unseen, into their hidden
databases: this is how Miis travel from friend to friend. These calls are
the Mii's half of it, as the Menu 4.3's RFL does it
(`makeNWC24MsgforExchange_`); dates are month 1-12 and day 1-31 in the
Wii's local time (`localtime()`: `tm_mon + 1`, `tm_mday`).

| Name | What it does |
| --- | --- |
| `int mii_exchange_due(db, month, day)` | 1 if the Menu would send today: mingling on (not `mii_db_isolated`) and no exchange yet on this month and day. |
| `int mii_exchange_pick(db, uint32_t *seed, uint8_t face[MII_SIZE])` | The Mii to send, as the letter's 74 bytes: one picked at random from up to 100 random hidden Miis and up to 20 random Miis of the 100 slots, all valid and not local only; sent not favourite and not local only, a hidden one without a birthday or a creator's name. `*seed` as in `mii_random`. `MII_E_ISOLATED` if mingling is off, `MII_E_EMPTY` if no Mii may go. |
| `int mii_exchange_sent(db, month, day)` | Records the exchange as sent (database bytes `0x1CFD`, the month 0-11, and `0x1CFE`, the day); then `mii_db_save`. |
| `int mii_exchange_last(db, int *month, int *day)` | The date of the last exchange; `MII_E_EMPTY` if none. |
| `MII_EXCHANGE_APP_ID`, `MII_EXCHANGE_FRIENDS` | `0x48414341` ("HACA"), the letter's application ID, by which the other Wii's Menu knows it; 8, the most friends it goes to. |

The letter is [sdk/mboard](../mboard/README.md#the-daily-mii-exchange)'s
(2.1.0): `mboard_send_exchange` sends one letter of the Menu's own type
(`NWC24_MSGTYPE_WII_MENU`, application ID "HACA", no text) with the Mii as
its face, to every Address Book contact that is a Wii and confirmed, or to
8 of them picked by the Menu's shuffle on the same random chain when there
are more. The Menu records the date only once the letter is made; so does
an app doing it in the Menu's place:

```c
time_t now = time(NULL);
struct tm *t = localtime(&now);
uint32_t seed = (uint32_t) gettime();
uint8_t face[MII_SIZE];

if (mii_exchange_due(&db, t->tm_mon + 1, t->tm_mday) == 1 &&
    mii_exchange_pick(&db, &seed, face) == MII_OK &&
    /* the HACA letter with face to up to 8 confirmed Wii friends */
    mboard_send_exchange(face, &seed) >= 0) {
    mii_exchange_sent(&db, t->tm_mon + 1, t->tm_mday);
    mii_db_save(&db);
}
```

Leave it to the Wii Menu unless your app replaces it: both keep the same
date, so a Wii sends at most once a day whichever does it.

### A Wii Remote's Miis

Ten slots (`MII_REMOTE_SLOTS`) in the Remote's own memory (EEPROM): the Mii
Channel's "Wii Remote" page. A slot is empty when its creation ID is 0. The
Remote holds two copies, from `MII_REMOTE_ADDR` (`0x0FCA`), each
`MII_REMOTE_BLOCK` (`0x2F0`) bytes: "RNCD", the slots, a CRC.

| Name | What it does |
| --- | --- |
| `int mii_remote_read(int chan, mii_remote *r)` | Reads channel 0 to 3 (about 1 s). Call `WPAD_Init()` first and have the Remote connected (`WPAD_Probe(chan, NULL) == WPAD_ERR_NONE`; a few seconds after `WPAD_Init`, or a button press). |
| `int mii_remote_read_raw(int chan, uint8_t mem[2 * MII_REMOTE_BLOCK])` | Both copies as the Remote holds them, to keep as a backup; `mii_remote_parse` reads them. |
| `int mii_remote_write(int chan, const mii_remote *r)` | Writes `r` to both copies, each read back (about 8 s). It reads the Remote first and writes first the copy a reader does not take, so the other survives an interruption. `MII_E_FORMAT`, nothing written, if the Remote holds a damaged set. |
| `int mii_remote_parse(const uint8_t *mem, size_t size, mii_remote *r)` | Parses both copies (2 x `MII_REMOTE_BLOCK` bytes). Like RFL it drops slots marked deleted and Miis the Wii would refuse, so writing the set back removes those. `MII_E_FORMAT` if a copy is there but neither copy's CRC is right: do not write over that Remote. |
| `void mii_remote_build(const mii_remote *r, uint8_t block[MII_REMOTE_BLOCK])` | One copy, for writing. |
| `int mii_remote_get(r, slot, m, int include_secret)` | A copy of the slot's Mii; `MII_E_EMPTY` for none. A secret slot (one that came from the hidden database) reads as empty too unless `include_secret`, as RFL's own reader (RFLiGetControllerData) skips it unless asked. |
| `int mii_remote_free_slot(r)` | The first empty slot, else the first secret slot, or `MII_E_FULL`. A Remote the Mii Channel saved with mingling on holds a secret Mii in every slot the user left empty; RFL hides those, and the Mii Channel clears and refills them on every save, so they are free. |
| `int mii_remote_put(r, slot, m)` | A copy of the Mii into the slot you name, used or not: find an empty one with `mii_remote_free_slot`. Stored not favourite (RFL clears it), and as one of the Wii's own (its secret bit cleared). `MII_E_INVALID` unless it passes `mii_check`. When `mii_db_isolated`, set `local_only` first. |
| `int mii_remote_remove(r, slot)` | Empties the slot. |

### Drawing

Declared in `miidraw.h`. Described under [Drawing Miis](#drawing-miis-miidraw).

| Name | What it does |
| --- | --- |
| `mii_res_load(&res, path)`, `mii_res_attach`, `mii_res_free` | The face models (`RFL_Res.dat`; path `NULL`: `sd:/wiimenu/mii/RFL_Res.dat`). |
| `mii_art_fopen(path)`, `mii_art_read(path, &data, &size)` | Open, or read whole (at most 16 MiB, yours to `free`), one of the user's files: one in `sd:/wiimenu/mii` that is not there is looked for in `sd:/mii`, where HBCs before 1.16.2 saved them. The `_load` calls use it. |
| `mii_model_make(&res, &m, mask_size, &model)` | Builds a Mii with every expression. |
| `mii_model_build(&res, &m, &opts, &model)` | The same with `mii_model_opts` (face size, expressions, cache, levels, GPU faces); `opts` NULL: 128 px, every expression. |
| `mii_model_set_mask_size`, `mii_model_make_faces`, `mii_model_free`, `mii_mesh_free` | Resize a model's faces, draw its pending GPU faces, free it. |
| `mii_cache_new`, `mii_cache_free`, `mii_cache_stats` | One cache shared by a crowd. |
| `mii_body_load(&body, path)`, `mii_body_attach`, `mii_body_free`, `mii_model_set_body` | The Wii's own body (`maleBody.brres`, `femaleBody.brres`) under a model. `mii_body_attach` refers to your copy, like `mii_res_attach`: keep it until `mii_body_free`, which leaves it. |
| `mii_body_anim(&body, name)`, `mii_anim_frame` | Animations by name, and their frame. |
| `mii_fade_weight(seconds)`, `mii_fade_smooth(seconds, length)` | The cross-fade's weight: the Mii Channel's 10 frames in a straight line, or eased over a length you choose. |
| `mii_anim_rate(&body, anim, speed, slow_run)`, `mii_anim_speed(height)` | How fast the Mii Channel plays an animation, and its speed for a Mii's height. |
| `mii_anim_cues(&body, anim, from, to, out, max)`, `mii_anim_cues_from(last_anim, last_frame, anim, frame, step)` | The frames the Mii Channel acts on that an animation passed: steps, thuds, effects; and where each frame's window starts. |
| `mii_anim_face(&body, anim)`, `mii_face_mode`, `mii_face_step` | The face as the Mii Channel moves it: blinking, talking, eyes shut. |
| `mii_body_make_lods`, `mii_body_lod_for`, `mii_pixels_tall` | Coarser levels for Miis far off, and the choice of level. |
| `mii_mask_size_for(&model, px)`, `mii_face_pixels(&model, px)` | The face size for a Mii `px` pixels tall on screen, and the face texture's height there. |
| `mii_view`, `mii_draw` | A camera that frames the Mii; draw it into your scene. |
| `MII_LIGHT_ICON`, `MII_LIGHT_MID`, `MII_LIGHT_SOFT` | The lights for `pose.light` (a `mii_light`). |
| `mii_gpu_begin`, `mii_gpu_end`, `mii_gpu_ticks` | The GPU's time for a draw, with no wait. |
| `mii_capture`, `mii_icon`, `mii_icon_fx` | Draw into a texture with alpha; a head icon (with effects). |
| `mii_smooth_init`, `mii_smooth_capture`, `mii_smooth_draw`, `mii_smooth_free` | Smooth edges for a Mii drawn each frame: twice the size between frames, then that texture in the frame (opt-in; costly on the GPU). |
| `mii_body_pose`, `mii_body_world`, `mii_body_matrices`, `mii_body_matrices_posed`, `mii_body_skin`, `mii_body_shadow`, `mii_model_bounds`, `mii_strips`, `mii_tex_size`, `mii_tex_rgb5a3`, `mii_tex_rgb5a3_size` | The posed bones and matrices, the shadow's placement, bounds, triangle strips, a texture's bytes (every level, in its GX format) and the faces' RGB5A3 packing, for tests and your own drawing. |

### Effects

Declared in `miidraw.h`, built from `miifx.c`.

| Name | What it does |
| --- | --- |
| `mii_fx_load(&fx, breff_path, breft_path)`, `mii_fx_attach`, `mii_fx_free` | Read the Mii Channel's effect files (`NULL`: `sd:/wiimenu/mii/effect_nigaoe.*`). |
| `mii_fx_find(&fx, name)` | An emitter by name (`"Nc_zzz01"`), or -1. |
| `mii_fx_init(&fxs, &fx, seed)` | Starts a `mii_fx_state`. |
| `mii_fx_play(&fxs, emitter, at)`, `mii_fx_move`, `mii_fx_stop`, `mii_fx_playing` | Start an emitter at a world matrix, follow, stop it, ask if it still runs. |
| `mii_fx_place(&model, &pose, head, at)`, `mii_fx_place_in(..., place, at)` | A place in the Mii's own space (head or ground), or in the world for a Mii drawn with a `place`. |
| `mii_fx_step(&fxs, frames)`, `mii_fx_draw(&fxs, view)` | Move on (60 frames a second) and draw. |
| `mii_fx_draw_alpha(&fxs, view)` | Draw into a pass you copy out with alpha (an RGBA6 EFB, as `mii_icon_fx` does), so a sparkle's fading edge keeps its alpha over a clear background. |
| `mii_fx_particles(&fxs, out, max)` | Lists each particle (PC tests). |

### Errors

| Code | What to do |
| --- | --- |
| `MII_E_NO_FILE` | No database: the Mii Channel has never been opened. The library does not create one. For drawing: a file the user has not saved yet; ask them to run Save Wii Menu art. |
| `MII_E_FORMAT` | The database or a Remote's set is not as the Wii makes it. Leave it alone: nothing was written. |
| `MII_E_CHANGED` | Someone else saved the database since you loaded it. Load it again and make the change again. |
| `MII_E_IO`, `MII_E_VERIFY` | A save did not finish. Call `mii_db_save` again. |
| `MII_E_INVALID` | The Mii fails the Wii's check: `mii_check(&m, &why)` says why. |
| `MII_E_EXISTS` | That creation ID is in another slot. |
| `MII_E_FULL` | No free slot. |
| `MII_E_EMPTY` | No Mii there. |
| `MII_E_CRC` | A 76-byte Mii whose CRC does not match. |
| `MII_E_ARG` | A bad argument: a slot out of range, a NULL, a bad size. |
| `MII_E_MEM` | Out of memory. |
| `MII_E_DENIED` | IOS refused the file. |
| `MII_E_NO_REMOTE`, `MII_E_TIMEOUT` | Wake the Remote and try again. libogc drops a Remote left idle for 5 minutes. |
| `MII_E_UNSUPPORTED` | The Remote calls did not find wiiuse's Remote table in this libogc's code. devkitPro's libogc 3 and libogc2 both have it. |
| `MII_E_ISOLATED` | Mingling is off on this Wii (`mii_db_isolated`): no Mii leaves it by the daily exchange. |

Limits that the structs carry: `MII_SIZE` 74, `MII_STORE_SIZE` 76,
`MII_NAME_MAX` 10 UTF-16 units (also the creator's name), `MII_NAME_UTF8_MAX`
31, `MII_ID_SIZE` 8, `MII_DB_SLOTS` 100, `MII_HIDDEN_SLOTS` 10000,
`MII_DB_FILE_SIZE` `0xBE6C0` (779,968 bytes, as the Wii Menu makes it),
`MII_REMOTE_SLOTS` 10. Favourite colours run `MII_RED` to `MII_BLACK` (0 to
11). The ranges of every field are in the comments of the `mii` struct in
[mii.h](mii.h); `brow_y` (3 to 18) is the only part with a lower limit above
0.

### More examples

#### Change a Mii

```c
mii_db db = { 0 };
mii m;

if (mii_db_load(&db) == MII_OK && mii_db_get(&db, 3, &m) == MII_OK) {
    m.height = 128;
    m.local_only = 1;        // Mingle off
    if (mii_db_put(&db, 3, &m) == MII_OK)
        mii_db_save(&db);
}
mii_db_free(&db);
```

`mii_db_put` stores a copy. It makes a Mii made on another Wii local only,
as RFL does, so read the slot back to see what was stored.

#### A .mii file

```c
uint8_t buf[MII_STORE_SIZE + 1];
FILE *f = fopen("sd:/mii/friend.mii", "rb");   // after fatInitDefault()
size_t n = f ? fread(buf, 1, sizeof(buf), f) : 0;
mii m;

if (f)
    fclose(f);
if (mii_import(buf, n, &m) == MII_OK && mii_check(&m, NULL) == MII_OK)
    ;                        // add it as above (keep its creation ID)

uint8_t raw[MII_SIZE], with_crc[MII_STORE_SIZE];
mii_pack(&m, raw);           // the 74-byte .mii
mii_store(raw, with_crc);    // the 76-byte form
```

#### A Mii on Wii Remote 1

```c
WPAD_Init();                 // once, early: a Remote connects a few seconds later
u64 end = gettime() + secs_to_ticks(10);
while (WPAD_Probe(0, NULL) != WPAD_ERR_NONE && gettime() < end)
    usleep(100 * 1000);

mii_remote rm;
if (mii_remote_read(0, &rm) == MII_OK) {   // about 1 s; MII_E_FORMAT: leave it alone
    int slot = mii_remote_free_slot(&rm);  // never write over the user's Miis
    if (slot >= 0 && mii_remote_put(&rm, slot, &m) == MII_OK)
        mii_remote_write(0, &rm);          // about 8 s: both copies, each read back
}
```

If `mii_db_isolated()` says the Wii has mingling off, set `m.local_only = 1`
before putting it on a Remote, as RFL does.

#### A Mii on a Message Board letter

```c
#include "mboard.h"                        // sdk/mboard

uint8_t face[MII_SIZE];
// As the Wii Menu puts a Mii on a letter: not favourite, local only when
// mingling is off. MII_E_INVALID if the other Wii would drop it.
if (mii_letter_face(&m, mii_db_isolated(&db), face) < 0)
    return;
mboard_msg msg = { 0 };
msg.title = "My App";
msg.body = "Hello from my Mii.";
msg.face = face;
mboard_post_msg(&msg);
```

`int mii_letter_face(const mii *m, int isolated, uint8_t face[MII_SIZE])` is
the Menu's `RFLiSetOfficial2NWC24Msg`. See [sdk/mboard](../mboard) for the
letter side.

### Drawing Miis (miidraw)

[miidraw.h](miidraw.h) and [miidraw.c](miidraw.c) draw a Mii with GX: its
head as the Wii draws it, from the console's own face models, and a body to
go with it. HBC's avatar ([channel/channelapp/source/avatar.c](../../channel/channelapp/source/avatar.c))
is the worked example in an app, [examples/draw](examples/draw) the smallest
whole program, and [Quick start](#quick-start) the calls.

#### The user's files

- **The face models are the user's.** `RFL_Res.dat` is Nintendo's: never
  ship it. HBC's HOME > HBC > Save Wii Menu art (or `hbc.py mii-faces`) copies
  the Wii's own to `sd:/wiimenu/mii/RFL_Res.dat`, where `mii_res_load(&res, NULL)`
  looks. An app cannot read the Wii Menu's copy itself. `MII_E_NO_FILE`
  means: ask the user to save it.
- **The bodies and effects are the user's too.** Save Wii Menu art also copies
  `maleBody.brres` and `femaleBody.brres` from the Mii Channel to `sd:/wiimenu/mii`.
  The effect files (`effect_nigaoe.breff`, `effect_nigaoe.breft`) are
  Nintendo's as well: the user copies their own to `sd:/wiimenu/mii`. Nothing ships
  them.

#### Building a model

- **`mii_model_make`** builds everything once: the head's shapes placed as
  RFL places them, the face composited for all seven expressions
  (`MII_EXPR_*`), a body in the Mii's colours (shirt in the favourite
  colour, trousers grey or gold for a special Mii) scaled by height and
  build, and each part as a GX display list. About 343 KiB with 128 px
  faces (351,096 bytes of heap on the Wii, 2.4.0); most of it is the seven
  faces.
- **Textures as RFL keeps them.** The face, cap, nose line and glasses
  textures stay in `RFL_Res.dat`'s own GX format, size and wrap (I4, I8,
  IA8, RGB5A3: `mii_tex.fmt`; `mii_tex_size` gives the bytes); the Wii
  uploads those bytes as they are. The faces are RGB5A3 with RFL's smaller
  levels (mipmaps, `mii_tex.levels`) down to 32 px: 256, 128, 64 and 32 px
  faces have 4, 3, 2 and 1 level and take 170, 42, 10 and 2 KiB each.
  Each level is drawn afresh at its own size, as RFL makes them, not
  filtered down from the one above; the Wii samples them trilinear
  (`GX_LIN_MIP_LIN`), so a far Mii's face does not shimmer, and a 256 px
  face drawn small costs the GPU no more than a 128 px one.
- **Colours are TEV konstants**, as `RFLDrawOpaCore` and `RFLDrawXluCore`
  colour: each part's own colour (`mii_mesh.color`: the skin, the cap's
  favourite colour, the glasses', hair and beard) goes in konstant 0 at
  full precision, and TEV stage 0 mixes it with the texture by the part's
  kind (the skin under the face texture's make-up, the cap half-lit, the
  glasses tinted); stage 1 multiplies by the light. Nothing is baked into
  a texture, so the forehead, nose and faceline are one skin colour.
- **Normals are s16 with 14 fraction bits**, as RFL's; positions and
  texture coordinates s16 too, drawn indexed.
- **`mii_model_build`** takes `mii_model_opts`: the face size (32 to 256
  px) and which expressions to build (`MII_EXPR_BIT`; the normal face is
  always built, and one not built draws as it). With 128 px faces and the
  normal one only, a Mii takes about 73 KB; with 32 px, about 33 KB (the
  2.3.0 figures, 67 and 37 KB, with the levels added and the baked
  textures gone).
- **The face size by the size on screen.** `mii_mask_size_for(&model, px)`
  gives the smallest of 32, 64, 128 and 256 with a texel for each pixel
  the face texture spans for a Mii `px` pixels tall (`mii_pixels_tall`);
  `mii_face_pixels` gives that span. The texture covers the whole face
  layer (`MII_PART_MASK`), about 0.43 of a default Mii's height with
  `mii_view`'s camera (a third for a tall Mii, three fifths for a short
  one). HBC's avatar, about 155 pixels tall beside the list, gets a 67
  pixel face and a 128 texture. Larger is no sharper (the GPU samples the
  level for the size on screen) and takes four times the memory: seven 256
  px faces are 1,218,560 bytes, seven 128 px ones 301,056. On devwii a
  256 face drawn at that size cost the GPU the same as a 128 one (96-100
  against 97-99 µs). Build with it (`mii_model_opts.mask_size`) or pass it
  to `mii_model_set_mask_size`; for a Mii drawn smoothed (`mii_smooth`)
  pass the size as shown, not as drawn twice the size.

#### Ways to draw it

- **`mii_draw()`, each frame,** with a projection and camera: your own (the
  Mii in your 3D scene, placed by `place`), or `mii_view()`'s, which frame
  the Mii in a viewport of the aspect you pass (set your viewport there
  first). That aspect is the viewport's width over height on the TV, not in
  pixels: the Wii spreads the whole framebuffer over a 4:3 or a 16:9 screen
  (`CONF_GetAspectRatio()`), so the whole screen is 16/9 on a 16:9 Wii and
  4/3 on a 4:3 one, whatever the framebuffer's size. Pass the pixels' `w / h`
  and a 16:9 Wii draws the Mii a third too wide. [miidraw.h](miidraw.h) has
  the formula for part of the screen. `fovy` picks the lens: `MII_VIEW_FOVY`
  (20 degrees) or `MII_ICON_FOVY` (about 9.9, the Wii Menu's icon camera,
  nearly twice as far back: a flatter Mii, the same size on screen). Give the Mii a wide depth range: its face's layers break up on a
  real Wii in a thin one (Dolphin hides it). HBC's avatar does this: the
  whole range in front of its slot, then its rectangle's depth put back.
- **`mii_capture()`** into a texture with alpha, framed whole (or the head:
  `pose.head_only`). It draws twice the size and box-filters down, so the
  edges are smooth. For icons and stills.
- **`mii_smooth`** (opt-in): smooth edges for a Mii drawn each frame. Drawn
  in place, its outline and hair are jagged (the EFB has one sample a
  pixel). `mii_smooth_init(&sm, w, h)` once for the Mii's area in EFB
  pixels (at most 320 x 264); each frame, between frames as `mii_capture`,
  `mii_smooth_capture` draws it at twice the size in the EFB's corner and
  box-filters it into `sm.tex`; in the frame, `mii_smooth_draw` draws that
  texture where the Mii goes (set the viewport to `sm.w` x `sm.h` there,
  near and far at its depth), then `mii_fx_draw` puts the effects in place
  over it. The texture holds colour times alpha, so there is no dark
  fringe. `sm.efb_clear = 1` skips the clearing copy when your last screen
  copy cleared the EFB and nothing drew in the corner since. It costs the
  GPU about six times a draw in place: on devwii (2026-12-10,
  `tests/wii/wii_avatar_lights.py`, HBC's avatar about 155 pixels tall,
  128 face) the capture took 522-550 µs and the textured quad 83 µs,
  against 97-99 µs for the Mii in place; the CPU 111-116 µs against
  73-75. HBC's avatar is smoothed: it is the centrepiece and the frame has room
  (`hbc.py avatar jagged` draws it in place).
- **`mii_icon()`**: a head icon framed as the Wii Menu's.

**`mii_pose`**: the whole Mii's turn, head yaw/pitch/roll, the expression,
`head_only`; for the library's own body arms out and forward, legs, a bob,
breathing; for a Wii body `anim` and `frame` (with a cross-fade from the one
before); `reuse` (the last draw's bones), `lod` (a coarser level), `shadow`
and `shadow_drop`; `light`. All zero stands still. [miidraw.h](miidraw.h) has each
field.

**The light** (`pose.light`, a `mii_light`: a light's colour, an ambient
colour, and where the light stands in the world). RFL lights only icons,
so there is no Nintendo light for a whole Mii; pick one:

| Preset | Light | Ambient | From | Looks |
| --- | --- | --- | --- | --- |
| `MII_LIGHT_ICON` (NULL) | white 255 | 160 | (1600, 1500, 6000): in front, up, the viewer's right | RFL's icon light (`mii_icon`). On a whole Mii most of what faces you is lit to full: flat, bright |
| `MII_LIGHT_MID` | grey 170 | 128 | the same | shaded, from RFL's side |
| `MII_LIGHT_SOFT` | grey 170 | 112 | (-900, 1100, 1400): up, the viewer's left | HBC's avatar, and sdk/mii before 2.2.0: nothing facing you reaches full |

A part's colour is times (ambient + light × cos of the angle to it),
clamped at full. Over the half of a Mii that faces the camera that sum
averages about 246 of 255 for `ICON` (82% at full), 226 for `MID` (42%) and
195 for `SOFT` (21%): `MID` is about halfway on both.

**The GPU's time.** `mii_gpu_begin()` and `mii_gpu_end()` around a
`mii_draw` send two draw-sync tokens; the pixel engine's interrupt stamps
each as the GPU gets there, and `mii_gpu_ticks()` gives the last pair's
time base ticks, with no wait (they take GX's draw-sync callback). HBC's
avatar reports it as `gpu_us` (`hbc.py status`), beside `draw_us`, the
CPU's time to send the same draw. On devwii (2026-12-10,
`tests/wii/wii_avatar_lights.py`: a whole Mii on the Wii body, about 250
pixels tall) the GPU took 97-98 µs with a 128 face and 135-140 µs with a
256 one, the CPU 72-74 µs to send it; with 2.4.0's face levels a 256 face
costs what a 128 one does (96-100 µs, HBC's avatar about 155 pixels tall).

#### The Wii's own bodies

With `sd:/wiimenu/mii/maleBody.brres` and `femaleBody.brres`, `mii_body_load` reads
one and `mii_model_set_body` puts it under a model: Nintendo's skeleton, the
shirt and trousers skinned on the GPU from the Mii Channel's own display
lists (a matrix per bone a frame), and its animations. Pose it with
`pose.anim = 1 + mii_body_anim(&body, "bodyWait")` (or `bodyGreeting`,
`bodyWalk`, `bodyRun`, `bodyTalk`, ...) and `pose.frame` at 60 a second; 0
stands still.

- **Cross-fade.** When you change animation, keep the one before in
  `pose.from_anim` / `from_frame` with
  `pose.from_weight = mii_fade_weight(seconds_since)`: as the Mii Channel
  does, the one before gives way in a straight line over 10 frames (1/6 s),
  1 at the change, 0.9 a frame later, 0 from the 10th frame (2.1.0; before,
  a smoothstep over a length you gave, now `mii_fade_smooth(seconds,
  length)`). A looping animation plays on as it fades; a finished one-shot
  (a wave) holds its last frame, since frames wrap and it would otherwise
  fade toward its own start.
- **Speed and cues** (2.1.0). The Mii Channel walks and runs faster than
  the file's 60 frames a second, and a tall Mii more slowly:
  `pose.frame = seconds * 60 * mii_anim_rate(&body, anim,
  mii_anim_speed(m.height), slow_run)` (`bodyWalk` 1.45 x speed, `bodyRun`
  4.0 x speed or 2.2 x speed with `slow_run`, as the channel's code runs
  the Mii objects it makes in groups and one at a time, which screen
  showing which kind not checked: see Design notes; the rest 1). Each
  frame, `mii_anim_cues(&body, anim, last_frame, pose.frame, out, max)`
  lists what the channel does at the frames just passed: a foot down
  (`MII_CUE_STEP`), the body hitting the ground (`MII_CUE_GROUND`), an
  effect to start (`MII_CUE_EFFECT`, its name in `effect`). A looping
  animation's cues come again each time round, so pass frames as they
  count on, not wrapped. In place of `last_frame`, pass
  `mii_anim_cues_from(last_anim, last_frame, anim, pose.frame, step)`
  (2.1.1; `step`, the frames since the last call): the last frame while
  the animation goes on, a step before this one for a new animation or one
  begun again (its frame fell back), so a cue at frame 0 comes and none
  from before the restart comes again.
- **Loop or once.** Each `mii_anim` says which it is (`loop`, from the file:
  `bodyWait`, `bodyWalk`, `bodyRun`, `bodyTalk`, `bodyTalk_01` and
  `bodyCatnap_00` go round; the rest play once). `mii_anim_frame(&body,
  anim, seconds, &done)` gives the frame for either: unwrapped for a
  looping one, counting on past its end (frames wrap as they are drawn, and
  `mii_anim_cues` needs them counted on), held at the end for a one-shot,
  with `done` set once it has ended.
- **Height and build** scale each bone with the formula of Nintendo's
  later library (FFL), which the Mii Channel uses too (see
  [Design notes](#design-notes)).
- **Without the files** the model keeps a body of the library's own.

```c
static mii_body body;
if (mii_body_load(&body, m.sex == MII_FEMALE ? MII_BODY_FEMALE_PATH
                                             : MII_BODY_MALE_PATH) == MII_OK)
    mii_model_set_body(&model, &body);           /* body outlives model */
pose.anim = 1 + mii_body_anim(&body, "bodyWait");
pose.frame = seconds * 60;
```

#### The Mii Channel's look (1.4.0)

Read from the body's own materials:

- **Shading.** The shirt and trousers use no lamp. Each one's colour is
  lifted by the square of `env0`, a 32 × 32 light texture, looked up by
  where each normal points as the camera sees it. This gives the soft
  highlight on the chest. A body file without `env0` is lit as before.
- **Shadow.** `pose.shadow = 1` draws the body's own shadow under the
  feet: a 75-unit square with a radial texture, in the material's colour,
  on the floor at any height and build (1.5.1; before, it rose and sank
  with the leg length, up a tall Mii's legs, under a short one's feet).
  The animation sizes it: it shrinks to nothing as the Mii is lifted
  (`bodyGetDown`) and stretches as the Mii falls flat (`bodySlip_00`). For
  a Mii carried above the ground, set `pose.shadow_drop` to the distance
  down to the ground; the shadow stays there and is smaller the higher the
  Mii is. `mii_body_shadow` gives its placement, for drawing it yourself.
- **Faces** (2.1.0). The file does not say which face goes with which
  animation; the Mii Channel's program does, and `mii_face` moves the face
  as it does. Keep one `mii_face` per Mii (a `seed` of your own, so Miis
  blink apart), and each frame call
  `mii_face_mode(&face, mii_anim_face(&body, pose.anim))` and
  `pose.expression = mii_face_step(&face, 1)`. It blinks about every 5
  seconds, for about 5 frames; through `bodyTalk` and `bodyTalk_01` the
  mouth opens and shuts about 4 times a second with a pause of about a
  second 1 time in 5; the eyes stay shut asleep (`bodyCatnap_00`) and
  through the sneeze (`bodysnart_00`, `_01`); every other animation
  blinks, waking, slaps and slips too. The Mii Channel never smiles in the
  plaza, nor shows anger, sorrow or surprise: only Normal, Blink and the
  open mouth. Any other face is your app's choice (HBC's own Mii smiles now
  and then, and looks surprised when held up). Before 2.1.0,
  `mii_anim_expression` gave faces of the library's own, by eye.

#### Effects (`miifx.c`)

The Mii Channel's particle effects: a sneeze's splash, speech balloons, dust
from running, slipping and landing, the Zzz of a nap, the sparkles of a
favourite and of a changed face part. They are in its
`Character.szs/effect` as `effect_nigaoe.breff` (14 emitters) and
`effect_nigaoe.breft` (6 textures). These are Nintendo's, like the bodies:
the user copies their own to `sd:/wiimenu/mii`, and nothing ships them.

- `mii_fx_load` reads them. A `mii_fx_state` (about 25 KB, no allocation
  after that) plays up to 16 emitters and 128 particles; when it is full,
  the oldest goes, and `fxs.replaced` counts the emitters that went that
  way, by `mii_fx_play` or by the children particles start in
  `mii_fx_step` (1.5.0).
- `mii_fx_play` starts an emitter, placed by a matrix in the world that you
  give. `mii_fx_place(&model, &pose, head, at)` makes it in the Mii's own
  space: on the head bone as posed (`head` 1: the sneeze in front of the face
  and where it points, talk balloons before the mouth, zzz over the head; the
  same place the animations give as `pSphere14`), or on the ground under the
  Mii's lowest bone (0: dust where the feet, or the back, hit), turned with
  the Mii and sized by its height. For a `head_only` pose the chin is the
  origin.
- That is the world only for a Mii drawn without a `place`: for one drawn
  with `mii_draw(&model, &pose, view, place)`, use
  `mii_fx_place_in(&model, &pose, head, place, at)` (1.5.0), or its effects
  play at the world's origin.
- Placed after the Mii is drawn, with `pose.reuse = 1`, they take the bones
  it was drawn with and pose nothing again (`mii_body_pose` too).
- `mii_icon_fx` draws an icon with the effects over it: play them on a
  `head_only` pose's place, scaled to about half, to keep them inside.
- `mii_fx_step` moves the effects on, at 60 frames a second. `mii_fx_draw`
  draws them as squares that face the camera, coloured and blended as the
  file says, and leaves Z writes on (1.5.0: an emitter's Z mode with writes
  off, left to the frame's copy, kept that copy from clearing Z, and the next
  frame drew nothing where the Miis had stood: a crowd of them in the clear
  colour). Draw them after the opaque parts of the scene.
- `Nc_zzz01` goes on until `mii_fx_stop`.
- On the PC, `mii_fx_particles` lists each particle (`tests/host/test_miifx.py`).

```c
static mii_fx fx;
static mii_fx_state fxs;
if (mii_fx_load(&fx, NULL, NULL) == MII_OK)      /* sd:/wiimenu/mii/effect_nigaoe.* */
    mii_fx_init(&fxs, &fx, 1);
float head[3][4];
mii_fx_place_in(&model, &pose, 1, place, head);  /* place: as mii_draw's, or NULL */
int zzz = mii_fx_play(&fxs, mii_fx_find(&fx, "Nc_zzz01"), head);
/* each frame, after mii_draw(&model, &pose, view, place): */
pose.reuse = 1;                                  /* the bones just drawn */
mii_fx_place_in(&model, &pose, 1, place, head);
mii_fx_move(&fxs, zzz, head);                    /* follow the head */
mii_fx_step(&fxs, 1);
mii_fx_draw(&fxs, view);                         /* after the Miis */
```

#### Many Miis

A crowd is what the Wii's CPU and memory allow, not its GPU, until the CPU's
part is small. What helps, all measured on the bench Wii
([docs/history/1.11.md](../../docs/history/1.11.md), 1.11.6 to 1.11.10):

- One `mii_cache` for the crowd (`mii_model_opts.cache`): Miis share each
  part that comes out the same, byte for byte (the same hair, face shape,
  textures). With 32 px faces and the normal one only, a random Mii then
  took about 12 to 24 KB in HBC 1.11's crowds; the bench Wii held 5,855.
- `mii_body_make_lods(&body, NULL, 0)` once per body,
  `mii_model_opts.lods = MII_HEAD_LODS` for each Mii, then each frame
  `pose.lod = mii_body_lod_for(&body, pixels_tall)`: four coarser levels of
  body and head for Miis under 90, 39, 30.5 and 25 pixels tall (chosen by
  eye on a real Wii), each changing the Mii by under half a pixel there,
  made on the Wii from the user's own files. A head of about 490 triangles
  goes to about 380, 340, 270 and 180 (the hair folds at half the
  tolerance: its thin pieces cracked), the body's 750 to about 490, 410, 320
  and 240, all drawn as strips. The GPU's time in a crowd is vertices.
  `tests/apps/mii_app parade` walks Miis through the levels over lines on the
  grass where each begins.
- Drawing is the hardware's work: each head level a display list the GPU
  fetches itself, the body skinned by the GPU from a matrix palette whose
  cache lines are claimed with `dcbz`, each bone's scale applied on the
  paired-single unit (the bones' products use libogc's C `guMtxConcat`, see
  [Add it to your app](#add-it-to-your-app)). A Mii far off that shares its
  pose costs the CPU about 16 us a frame, one posing its own about 70 us
  ([docs/mii/README.md](../../docs/mii/README.md), "The body"). Build with
  `-DMII_PROFILE` to see where (`mii_profile`).
- `mii_model_opts.gpu_faces = 1`: faces drawn by the GPU, as RFL draws them
  (`RFLiMakeTexture`): about 0.08 ms each against 1 to 6 ms on the CPU.
  They use the EFB, so call `mii_model_make_faces` between frames on the
  thread that draws. The two agree closely. Measured on a Wii
  (`tests/wii/wii_mii.py faces`: its 3 Miis, every expression and level,
  each channel as drawn, colour times alpha, of 255):

  | Face size | Mean difference | Largest | Sampled at the centre (2.5.0): mean, largest |
  | --- | --- | --- | --- |
  | 32 px | 0.121 | 73 | 0.268, 110 |
  | 64 px | 0.068 | 73 | 0.175, 110 |
  | 128 px | 0.040 | 73 | 0.095, 110 |
  | 256 px | 0.024 | 73 | 0.046, 110 |

  2.6.0 samples each CPU pixel 1/32 px right of and below its centre
  (2.5.0: at the centre). What is left is where the GPU samples within a
  pixel: thin, turned strokes at the 32 px level (an eyebrow about 6.6 by
  5.9 px from a 36 by 32 texture), whose edge texels the GPU draws more or
  less opaque than the CPU. On one Mii the best offset was 1/32 px at
  128 px and nearer 1/20 by 1/16 px at 32 px; a single offset for all
  sizes cannot match both, and neither snapping the corners to 1/8 to
  1/16 px nor 1/128 texel coordinates explained the rest.
- Faces by distance: `mii_model_set_mask_size` (32 px far, 128 near); with
  GPU faces it marks them, and `mii_model_make_faces` draws them between
  frames.
- Walk in step: Miis at the same frame of the same animation pose once (the
  body remembers its last 16 poses), so give a crowd a few phases, not one
  each.
- `pose.reuse` for a Mii far off: draw it with the bones its last draw
  posed, posing every second or fourth frame. Place its effects after the
  draw with `reuse` set too: they take those bones, not posed again.

```c
/* Once: a cache for the crowd, the bodies' levels. */
mii_cache *cache = mii_cache_new();
mii_body_make_lods(&body, NULL, 0);
mii_model_opts o = { 32, MII_EXPR_BIT(MII_EXPR_NORMAL), cache, MII_HEAD_LODS, 1 };
for (i = 0; i < n; ++i)
    if (mii_model_build(&res, &miis[i], &o, &crowd[i]) == MII_OK)
        mii_model_set_body(&crowd[i], &body);

/* Each frame, before drawing: faces still to draw (the GPU, between frames). */
for (i = 0; i < n; ++i)
    if (crowd[i].faces_pending)
        mii_model_make_faces(&crowd[i], &res, clear_colour);
/* ... set your GX state, projection and camera, then for each Mii: */
float px = mii_pixels_tall(&crowd[i], view, place, proj, rmode->efbHeight);
pose.lod = mii_body_lod_for(&body, px);
pose.reuse = pose.lod >= 3 && (frame + i) % 2;   /* far: pose every other frame */
mii_draw(&crowd[i], &pose, view, place);

/* At the end: the models, then the cache and the body. */
```

#### GX rules

- **Between frames.** `mii_capture` and `mii_icon` draw in the EFB's corner
  (RGBA6 while they draw), copy it out and clear it: call them after your
  last screen copy and before you draw the next frame, then set your GX
  state again (pixel format, viewport, scissor, projection, copy filter,
  vertex format, colour channel). `mii_draw` changes the vertex format,
  lighting, TEV, Z, culling and blending.
- **Z writes on at your copy.** A copy that clears (`GX_CopyDisp(xfb,
  GX_TRUE)`) clears Z only while Z writes are on (`GX_SetZMode`), on the
  Wii and in Dolphin. `mii_draw`, `mii_fx_draw` and `mii_model_make_faces`
  leave them on; if your own drawing ends with them off, turn them on
  before the copy, or the next frame is drawn against this one's Z.
- **Testing in Dolphin.** An EFB copy stays on Dolphin's GPU unless
  `Graphics.Hacks.EFBToTextureEnable=False`, so a CPU read of `mii_capture`'s
  texture sees zeros there; drawing it works either way.
- **On the PC.** With `-DMII_NO_OGC` everything but drawing builds
  (`tests/host/miidraw_host` writes a Mii's meshes as OBJ and its faces as RGBA;
  with `MII_BODY`, a Wii body posed by `MII_ANIM` and `MII_FRAME`; with
  `--anim`, the Mii Channel's timing on a body without files;
  `tests/host/miifx_host` plays an effect and prints its particles).
- **Files.** `miidraw.c` (faces, the built body, drawing), `miibody.c` (the
  Wii's bodies) and `miifx.c` (the effects) with `mii.c`, all four on the
  Wii; on the PC `miidraw.c` and `mii.c` link alone.

## Design notes

- **The head is RFL's numbers, not its code.** The head's numbers come from
  RFL as the CC0 decompilations show it; the code is this library's own.
  [docs/mii/rendering.md](../../docs/mii/rendering.md) has the sources. The
  data side was also checked against the Wii Menu 4.3's own RFL
  (2026-12-08): the database's checks, the hidden database's order and
  mask, the creation IDs.
- **Its own BRRES reader.** `miibody.c` and `miifx.c` read the Mii
  Channel's MDL0, CHR0 and effect files themselves rather than through
  [sdk/wiifmt](../wiifmt): they read only what a Mii needs, checked as they
  go, and the library stays six files with no other SDK under it.
- **Who owns a buffer.** `mii_db_attach`, `mii_res_attach` and
  `mii_body_attach` refer to your copy: keep it until the matching `_free`,
  which leaves it. The `_load` calls read a file into a buffer of their own
  and their `_free` frees it. `mii_fx_attach` copies what it needs, so your
  buffers may go at once.
- **The head's display lists send what they change through libogc.** A
  list records the GX commands libogc sends while it records, and libogc's
  own copy of the state is put back after; so after the lists `mii_draw`
  sets again, through libogc, everything they changed. Stage 0's TEV order
  shares one register with stage 1's, so that includes stage 0's order:
  libogc then sends your stage 1's back.
- **Still to measure on a Wii.** `mii_draw` sets its state up for each Mii,
  invalidating the vertex cache (`GX_InvVtxCache`) each time, and again
  for a Wii body. In a crowd, a flag like the one for freed textures would
  save one invalidate a Mii. Measure first: the GPU time of a 150-Mii
  crowd (`tests/apps/mii_app party`) with and without, on hardware (Dolphin
  does not time the GPU).
- **The Mii Channel's timing is read from its program** (drawing 2.1.0).
  The body files hold only the motion. What the channel does with it was
  read from its main program (version 6) in Ghidra on 2026-12-08; the
  addresses are in that program, and every constant was read from its
  memory. The Wii Menu draws no 3D Mii at all, only 76 x 76 icons.
  - Cross-fade: a switch (0x80015dd8) starts the new animation at weight 0
    and each update (0x80016e38) adds 0.1 (0x803be484), clamped to 1, the
    old one getting 1 minus that. Each frame (0x8001e448) the body updates
    before the actions switch animation, so `n` frames after the switch
    the old one's weight is 1 - 0.1 `n`: `mii_fade_weight`.
  - Rates (set on a switch, 0x80022d40, and again 0x80022be4): `bodyWalk`
    1.45 (0x803be478) x speed; `bodyRun` 4.0 (0x803be47c) or 2.2
    (0x803be480) x speed, by the kind of Mii object (4.0 for kind 0, the
    groups; 2.2 for kinds 1 and 2); `bodyWait` 1, 0 on an Empty body; the
    rest 1. Speed (0x80022bd0) is 0.6 (0x803be474) over the body's height
    scale.
  - Body scale (0x8001e448, constants 0x803be318 to 0x803be32c): height
    0.5 + 0.77 h / 128, width 0.4 + b (0.47 h / 128 + 0.4) / 128 +
    0.23 h / 128 (h and b the Mii's height and build, 0 to 127): FFL's
    formula. The channel uses it as it is; this library divides by a
    middle Mii's (0.8325 and 0.885), so a middle Mii is the file's size.
  - Cues (0x80022584): each fires when the last frame <= its frame < this
    frame, the last frame 0 again on each switch. Steps: Walk 13 and 33,
    Run 15 and 35 (the footstep sounds). `bodySlap_00` lands at 30, 59, 80
    and 120 and `bodySlap_03` at 70, 98, 119 and 159 (the thuds), each but
    the last with smoke a frame before (`Nc_slapsmoke01`, `01`, `02`);
    `bodyGetDown` thuds at 1 and smokes at 5; `bodySlip_00` starts
    `Nc_bodyslip01` at 27; `bodysnart_01` starts `Nc_sneeze01` at 13;
    `bodyGreeting` 23 and `bodyTalk` 0 are frames the program waits for.
  - Faces (mode 0x80006cc8, a frame 0x80006dfc, constants 0x803be040 to
    0x803be068): the phase moves 0 to 2 a frame (a 64-bit LCG,
    0x80019a88). Blinking: Blink from 295, back to 0 past 300, starting
    anywhere below 250. Talking: the open mouth from 68, past 75 back to
    60, or to 0 one time in 5, starting at 60 to 65. Asleep and sneezing:
    Blink held. The Empty bodies get Normal in place of blinking. The
    program sets only Normal, Blink and the open mouth.
  - Talk balloon (`Nc_talk01`, scale 0.8): as `bodyTalk` starts
    (0x80020704), then while talking a counter: past 100 frames 1 chance in
    100 a frame, at 200 at the latest. Run smoke (`Nc_run_smoke01`): at
    random while running (below).

  Still open, not traced:

  - How the body scale reaches the bones: the channel keeps it at Mii
    object +0x64c (width) and +0x650 (height); its readers (a search for
    the constant 0x64c) were not followed, so whether it scales each bone
    as `mii_body_pose` does is unknown.
  - Where effects go: 0x800297d0 places one by a translation only, no
    turn (0x8014a40c, then 0x800295d8); the slap smoke at object +0x634
    plus an offset at +0x7c4, the sneeze at the matrix at +0x6dc and the
    balloon at +0x70c, both at scale 0.8. Which bone fills those was not
    traced; `mii_fx_place` is this library's own.
  - Run smoke: the channel puffs when its counter passes T and a random
    number below T is 0, T = (a 16-bit setting at offset 6 of the object
    the pointer at 0x803bd448 points to, + 50) / 2; the setting's value is
    unknown. HBC puffs at each
    `bodyRun` step instead.
  - Which kind of Mii object walks the plaza: kind 0 comes from 0x80023258,
    0x80055334 and 0x80040ecc (groups), kind 1 from 0x80010f2c (one Mii),
    kind 2 from 0x8002548c. Which screen each is was not checked, so
    `slow_run` is the app's choice.
  - HBC's way out of the wave with the 10-frame fade (`test_miidraw.py`,
    "held" under 2 units a frame) runs only with `MII_REAL_BODIES` and has
    not been run since 2.1.0.

## Wii Menu behaviours not implemented

What the Wii Menu 4.3's RFL does that this library leaves to the app, from
a read of the Menu's own code (2026-12-08):

- **Sending the daily Mii exchange.** The library picks the Mii and keeps
  the date ([The daily Mii exchange](#the-daily-mii-exchange), 2.1.0);
  the letter itself is sdk/mboard's `mboard_send_exchange` (mboard 2.1.0).
- **Isolation on a Mii arriving by letter.** The Menu drops a Mii that
  comes on a letter while `mii_db_isolated`. `mii_hidden_put` does not check
  it: do so before you call it for a Mii from a letter.
- **Making the database file.** When the file is missing, the Menu makes an
  empty database with isolation on. `mii_db_load` returns `MII_E_NO_FILE`
  instead and never creates the file; `mii_db_format` (2.1.0) makes one in
  memory, isolated as the Menu's. Until a database is attached,
  `mii_db_isolated` answers 1, as RFLiGetIsolation does for a missing or
  broken one.
- **A shorter database file.** The Menu reads the first `0x1F1E0` bytes and
  checks only the CRC; `mii_db_attach` also wants the whole
  `MII_DB_FILE_SIZE` and both magic words. No Wii's file has been seen
  shorter; if one is, the library refuses it.

## For someone to add

The SDK uses everything in the Mii Channel's body and effect files (1.5.0).
These are the parts it does not have yet. Each one needs knowledge from
outside those files.

- **Height and build as the Wii applies them.** The Mii Channel's formula
  is FFL's, the one `mii_body_pose` uses (2026-12-08, Design notes), but
  the channel does not divide it by a middle Mii's, and how it puts the
  scale on the bones was not traced. To check it: follow the readers of
  its object's +0x64c and +0x650, or pose a tall, thin Mii and a short,
  wide one in the Mii Channel in Dolphin and compare with
  `mii_body_pose`.
- **Wii U and 3DS Miis.** `mii_import` takes only the Wii's 74- and 76-byte
  forms. The Wii U and 3DS store a Mii in 96 bytes (FFLStoreData, Ver3),
  with more hair styles, eye and lip colours, and a different creation ID.
  Converting one to a Wii Mii means choosing the nearest Wii part for each
  new one. Nintendo's own Mii transfer between Wii and Wii U is a reference
  for those choices.
- **Wii U drawing.** FFL lights each part with its own material: a rim
  light, a specular light on the hair, and textures in more formats. The
  Wii has none of these, so drawing a Wii U Mii as the Wii U does would
  need FFL's shader values (FFLShaderData) and a TEV version of them.
- **Where the Mii Channel places its effects.** The frames are known
  (2.1.0, `mii_anim_cues`); the matrices each effect is placed by are
  not (Design notes). `mii_fx_place` puts talk and the sneeze on the head,
  smoke on the ground; zzz fits neither exactly.
- **pSphere14.** Nineteen animations move a node that the body does not
  have. It is the head bone's place in model space, baked in, and the
  effects on the head are placed by it: `mii_fx_place` uses the head bone,
  which gives the same place without reading it.

## Upgrading from drawing 2.1

What an app written for drawing 2.1 (HBC 1.16.6) changes for 2.6, newest
last in each item:

- **`mii_view` takes the field of view** (2.2.0), after `margin`:
  `mii_view(&model, &pose, aspect, margin, MII_VIEW_FOVY, proj, view)` is
  2.1's camera (20 degrees); `MII_ICON_FOVY` is RFL's icon camera, from
  nearly twice as far back.
- **The light is yours** (2.3.0): `pose.light`, and NULL is now
  `MII_LIGHT_ICON`, RFL's icon light, white from in front: brighter and
  flatter than 2.1. For 2.1's look set `pose.light = MII_LIGHT_SOFT` (grey
  170 from up and to the left, ambient 112, HBC's avatar);
  `MII_LIGHT_MID` is between them, or pass your own `mii_light`. `mii_icon`
  always uses the icon light.
- **`mii_tex` has `fmt` and `levels`** (2.4.0). On the Wii a shape's
  texture stays in `RFL_Res.dat`'s own format (I4, I8, IA4, IA8 or RGB5A3:
  `fmt`), coloured by TEV when drawn, so its `gx` is no longer always
  RGB5A3 and its size is `mii_tex_size(t)`, not `w * h * 2`. A face is
  RGB5A3 with its smaller levels after it (`levels`, down to 32 px).
  `mii_tex_rgb5a3_size(w, h, levels)` takes the level count: pass 1 for
  2.1's size. On a PC `rgba` is the shape's texture as the file holds it,
  not coloured.
- **`mii_draw` sets more GX state** (2.4.0): two TEV stages (it leaves one,
  as `GX_Init` does), konstant colour 0, and with a Wii body
  `GX_TEVREG0`. Its comment in `miidraw.h` lists all it changes; set yours
  again after.
- **Smooth edges** (2.5.0, opt-in): `mii_smooth_init`, `mii_smooth_capture`,
  `mii_smooth_draw` and `mii_smooth_free` draw a Mii each frame with its
  edges averaged, without an anti-aliased EFB. Nothing changes unless you
  call them.
- **The face size for a Mii's size on screen** (2.5.0): build with
  `mii_model_opts.mask_size = mii_mask_size_for(&model, pixels_tall)`, or
  pass that to `mii_model_set_mask_size`; `mii_face_pixels` gives the face
  texture's height on screen.
- **`mii_gpu_begin` chains your draw-sync callback** (2.6.0). From 2.3.0
  to 2.5.0 it replaced yours with its own. Now it puts its callback in
  front of yours at each call and passes on every token but its two
  (0x4D49 and 0x4D4A: use others). A callback you set later is chained at
  the next `mii_gpu_begin`; until then it also gets sdk/mii's two (ignore
  them). To take yours out, `GX_SetDrawSyncCallback(NULL)`.
- **Effects in an icon or capture** (2.6.0): in a pass you copy out with
  alpha (an RGBA6 EFB, as `mii_icon_fx` does), call `mii_fx_draw_alpha`
  instead of `mii_fx_draw`, so a sparkle's fading edge keeps its alpha
  over a clear background. `mii_fx_draw` is unchanged for the screen.
- **libogc2** (2.6.0): the examples' and `tests/apps/mii_app`'s Makefiles
  take `LIBOGC=`: `make DEVKITPPC=$DEVKITPRO/devkitPPC-r41-2
  LIBOGC=$DEVKITPRO/libogc2` builds them against libogc2 (libogc 3 is the
  default).

## Versions

| Part | Version | History |
| --- | --- | --- |
| `mii.h`, `mii.c` (`MII_VERSION`) | 2.1.1 | First shipped with HBC 1.10.11 ([CHANGELOG.md](../../CHANGELOG.md)) and proven on a real Wii Remote in 1.10.12; `MII_VERSION` began at 1.1.0 with the 1.10.13 audit. See below. |
| `miidraw.h` and the drawing files (`MIIDRAW_VERSION`) | 2.6.1 | See below. |

The two parts have their own version numbers. "sdk/mii 2.0" in the
changelog (HBC 1.11.2 and 1.11.3) is the name of a plan for the drawing
API, [docs/plans/mii-sdk-2.md](../../docs/plans/mii-sdk-2.md), not a
release: its first steps shipped as drawing versions 1.1.0 to 1.5.1. The
2.0.0 of both parts (HBC 1.16.5) is the 2026-12-08 clean-up, which changed
the API.

The data part:

- **1.1.1** (HBC 1.11.0): after a failed MAC lookup (`MII_E_IO`) the next
  call asks again at once instead of keeping the failure.
- **2.0.0** (HBC 1.16.5): `mii_remote_get` takes `include_secret` and skips
  secret slots without it, as RFL's own reader does; `mii_remote_write`
  refuses a Remote whose set is damaged; `mii_hidden_get` checks the Mii
  (`MII_E_FORMAT` for one the Wii would refuse); as the Wii Menu's RFL:
  `mii_is_home` is false for a temporary ID, `mii_hidden_put` leaves this
  Wii's own hidden Miis alone (`MII_E_EXISTS`) and sets the sex bit only
  for a new entry; `mii_check(NULL, &why)` clears `why`.
- **2.0.1** (HBC 1.16.5): `mii_remote_free_slot` gives a secret slot when no
  slot is empty, as the Mii Channel treats them (issue #47).
- **2.1.0** (HBC 1.16.7): what the Wii Menu 4.3 does with the database, read
  from its code: the daily Mii exchange's Mii and date (`mii_exchange_due`,
  `mii_exchange_pick`, `mii_exchange_sent`, `mii_exchange_last`,
  `MII_E_ISOLATED`); `mii_hidden_pick`, hidden Miis at random (by sex) or by
  age, as RFL's middle database; `mii_db_format`, a new database, isolated;
  `mii_db_isolated` answers 1 with no database, as RFL (it answered 0);
  `mii_letter_face`, a Mii as the Menu puts it on a letter (for issue #45).
- **2.1.1** (after HBC 1.16.12): a clean-up, no API change. Every call in
  `mii.h` has its comment; `mii_remote_read` reads into the Remote's own
  buffer (one static copy fewer); `MII_E_UNSUPPORTED` says what it means:
  libogc2's `WPAD_Rumble` has the same code as libogc 3's, so the Remote
  calls find their table there too. `MII_VERSION`'s history moved here.

The drawing code first shipped with HBC 1.10.21. Its history:

- **1.1.0** (HBC 1.11.0): the Wii's body, `mii_view`.
- **1.1.1**: its depth.
- **1.2.0** (HBC 1.12.0): crowds.
- **1.2.1**: levels by eye, hair whole.
- **1.3.0**: animations loop or play once (`mii_anim_frame`), 4-byte rotation
  keys (`bodyWallow`).
- **1.4.0**: the Mii Channel's look (env shading, the shadow, faces for the
  animations).
- **1.4.1**: the C matrix product, not libogc's paired-single one.
- **1.5.0**: Z writes left on (the effects, GPU faces: a crowd in the clear
  colour), `mii_fx_place_in`, `mii_fx_state.replaced`, `pose.reuse` for
  `mii_body_pose` and `mii_fx_place`.
- **1.5.1**: the shadow on the floor at every height and build, not lifted
  with the feet.
- **1.6.0** (HBC 1.16.2): the files in `sd:/wiimenu/mii`, with `sd:/mii` as
  the fallback (`mii_art_fopen`).
- **2.0.0** (HBC 1.16.5): `mii_body_attach` refers to your copy, like
  `mii_res_attach` (it used to take the buffer over and free it);
  `mii_art_read`, the one whole-file reader; `mii_draw` sends your TEV
  stage 1's order back after the head's display lists; `mii_anim_frame`
  takes a NULL body.
- **2.0.1** (HBC 1.16.5): `miidraw.h` in the order an app calls it: the face
  models, a Mii built and its GPU faces, the body, posing, drawing, icons,
  effects; `mii_body` and `mii_fx_state` are struct tags, declared before
  the model and the icons. `mii_view` and `mii_pixels_tall` build on a PC
  too (with `-DMII_NO_OGC`, `Mtx` and `Mtx44` are plain float arrays), and
  the host tests check them against a projection worked out by hand. On a
  PC `mii_view` writes the camera out; it agrees with libogc's
  `guPerspective` and `guLookAt` to a few float steps, not bit for bit, so
  the Wii build still calls libogc.
- **2.1.0** (HBC 1.16.6): the Mii Channel's timing, read from its program:
  `mii_fade_weight(seconds)` is its 10-frame straight-line cross-fade (the
  eased one, with a length, is `mii_fade_smooth`); `mii_anim_rate` and
  `mii_anim_speed` play Walk and Run at its speeds; `mii_anim_cues` gives
  the frames it steps, lands and starts effects on; `mii_face`,
  `mii_face_mode`, `mii_face_step` and `mii_anim_face` blink and talk as it
  does, in place of `mii_anim_expression` and its faces by eye;
  `mii_body.empty` marks its Empty bodies.
- **2.1.1** (HBC 1.16.6): `mii_anim_cues_from` gives where each frame's
  `mii_anim_cues` starts; a loop the app begins again starts over like a
  one-shot, so last time round's cues do not come again.
- **2.2.0** (HBC 1.16.11): `mii_view` takes the field of view (`fovy`): `MII_VIEW_FOVY`
  (20 degrees, as before) or RFL's icon camera, `MII_ICON_FOVY`. As the
  Wii Menu's RFL draws: the face mask's colour is straight, not times its
  alpha (its edges were drawn darker: issue #58); one white light at
  (1600, 1500, 6000) and a 160 grey ambient, its icon light (#59);
  `mii_fx_draw` leaves Z after the alpha compare, as `mii_draw` does (#60);
  the GPU faces and the captures draw without dither (#61).
- **2.3.0** (HBC 1.16.11): the light is the app's (`mii_light`, `pose.light`):
  `MII_LIGHT_ICON` (2.2.0's, and NULL's), `MII_LIGHT_MID` and
  `MII_LIGHT_SOFT` (before 2.2.0); the GPU's time for a draw
  (`mii_gpu_begin`, `mii_gpu_end`, `mii_gpu_ticks`).
- **2.4.0** (HBC 1.16.11): coloured as RFL colours (`RFLDrawOpaCore`, `RFLDrawXluCore`):
  each part's colour a TEV konstant, its texture kept in `RFL_Res.dat`'s
  own format (`mii_tex.fmt`, `mii_tex_size`), two TEV stages, s16 normals;
  nothing baked any more. The faces have RFL's smaller levels down to
  32 px, each drawn afresh at its size (`mii_tex.levels`;
  `mii_tex_rgb5a3_size` takes a level count). Icons and captures keep the
  translucent layers' own alpha (a glasses' soft edge over a clear
  background).
- **2.5.0** (HBC 1.16.11): smooth edges for a Mii drawn each frame, opt-in
  (`mii_smooth`, `mii_smooth_init`, `mii_smooth_capture`,
  `mii_smooth_draw`, `mii_smooth_free`); the face size for a Mii's size on
  screen (`mii_mask_size_for`, `mii_face_pixels`); the CPU's faces and
  `mii_tex_rgb5a3` cut each channel to its bits as the GPU's copy does
  (they rounded: a step off the GPU's faces at many edges).
- **2.6.0** (HBC 1.16.11): effects in an icon keep their alpha (`mii_fx_draw_alpha`,
  which `mii_icon_fx` uses: a sparkle's fading edge was opaque over a
  clear background, issue #62); `mii_gpu_begin` chains the app's
  draw-sync callback instead of replacing it; the Wii body's shadow keeps
  its alpha in captures (`mii_smooth_capture`); the CPU's faces sample
  each pixel 1/32 px right of and below its centre, nearer the GPU's
  (mean difference halved, largest 110 to 73 of 255); the GPU's faces
  invalidate the texture cache for each expression (a part's texture in
  memory the last one freed drew a stray texel from the old one); the
  examples build with libogc2 (`LIBOGC=`). Upgrading from 2.1: see above.
- **2.6.1** (after HBC 1.16.12): a clean-up, no API change. The free calls
  say what they free and when; `mii_fx_draw_alpha` is in the effects
  table; the memory figures agree between `miidraw.h` and this README;
  `MIIDRAW_VERSION`'s history moved here.

## Docs and tests

- [docs/mii/README.md](../../docs/mii/README.md): the Mii data, the database, the hidden
  database, a Remote's Miis, the creation ID and the CRCs, each with its
  source, and the proof on a Wii.
- [docs/plans/mii-sdk-2.md](../../docs/plans/mii-sdk-2.md): an old plan for a
  larger drawing rewrite, once called "sdk/mii 2.0"; partly done, the rest
  never started, and not the 2.0.0 above.
- [docs/mii/rendering.md](../../docs/mii/rendering.md):
  the sources for the drawing.
- [sdk/mboard](../mboard): Message Board letters with a Mii as the icon.
- [examples/minimal](examples/minimal) and [examples/draw](examples/draw):
  whole programs (`make -C sdk/mii/examples/minimal`, `.../draw`).

Tests: `tests/host/test_mii.py` on the PC, `tests/dolphin/dolphin_mii.py` in Dolphin, and
`tests/wii/wii_mii.py` on the bench Wii. For drawing: `tests/host/test_miidraw.py`,
`tests/host/test_miifx.py`, `tests/host/miidraw_host`, `tests/host/miifx_host` and
`tests/apps/mii_app`.

## What it changes on the Wii

| Part | What changes | How long it lasts |
| --- | --- | --- |
| Memory | `mii_db_load` reads the database (about 780 KB) from the heap; a model takes about 33 KB (32 px faces, the normal one only) to 343 KiB (128 px, every expression), more with 256 px faces (see [Building a model](#building-a-model)); a `mii_fx_state` about 25 KB. | Until you free it or the app ends. |
| `RFL_DB.dat` | `mii_db_save` writes the file `/shared2/menu/FaceLib/RFL_DB.dat`, in one open, hidden Mii data before the table that points to it, and reads it back. Only when you call it. | Permanent, in the Wii's NAND. |
| A Wii Remote | `mii_remote_write` writes both copies of the Remote's Miis, each read back. | Permanent, in the Remote. |
| The screen | Drawing changes GX state; see [GX rules](#gx-rules). | Until you set yours again. |

Reading changes nothing. The library installs nothing and writes no files on
the SD card.

## Limits

- **Time.** The Wii calls block:
  - loading the database takes about 0.7 s, and saving about 0.2 s;
  - the first call that needs the Wi-Fi MAC waits up to 8 s just after an app
    starts;
  - reading a Remote takes about 1 s, and writing one about 8 s.

  Call them outside your frame loop, from one thread.
- **What it refuses to do.**
  - **Write a database it cannot trust.** If the file's CRC, size or hidden
    database links are wrong, nothing is written (`MII_E_FORMAT`). The Wii
    Menu deletes and recreates a database it cannot read, so a repair would
    only hide that the Miis were already lost.
  - **Store a Mii the Wii would refuse.** Every put checks the Mii first.
  - **Save over someone else's write** (`MII_E_CHANGED`).
  - **Treat a damaged Remote as an empty one.** A Remote whose two copies are
    both broken reads as `MII_E_FORMAT`, and `mii_remote_write` refuses it the
    same way.
  - **Pick a Remote slot for you.** `mii_remote_put` writes the slot you name,
    so use `mii_remote_free_slot`.
- **Interrupted writes.** `mii_remote_write` writes first the copy a reader
  does not take, then the other, each read back, so a whole set survives an
  interruption.
- **Save from your own program,** not while the Mii Channel or a game using
  RFL runs. They keep their own copy and would write it back over yours.
- **The database must exist.** The library does not create `RFL_DB.dat`
  (`MII_E_NO_FILE`).
- **Wii Miis only.** `mii_import` does not take Wii U or 3DS Miis.
- **Drawing needs the user's files** (`RFL_Res.dat`, and for the Wii's bodies
  and effects the other Mii Channel files). Without the bodies the model keeps
  a body of the library's own.
- **Remote calls** find wiiuse's Remote table in libogc's own code
  (`WPAD_Rumble`). devkitPro's libogc 3 and libogc2 have the same code
  there; with libogc2 they have not yet run on a Wii. Another libogc gets
  `MII_E_UNSUPPORTED`.

## Licence

Public domain: copy, change and ship it in anything, open or closed, with no
credit needed. The face models, bodies and effects the drawing code reads are
Nintendo's and are not part of it: never ship them.
