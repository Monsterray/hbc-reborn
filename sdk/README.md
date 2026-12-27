# SDKs for Wii homebrew

*Small libraries for any libogc app, from the Homebrew Channel reborn.*

Each SDK works in any libogc app, not only with HBC. The small ones are one or
two files you copy into your project; the bigger ones build as a library.
Each folder has a README with a quick start that compiles as written, the
API, and exactly what the library changes on the Wii, and an
`examples/minimal` app you can build and send to a Wii.

## The SDKs

| SDK | Version | What it gives your app | Licence | Changes on the Wii |
| --- | --- | --- | --- | --- |
| [netjoin](netjoin/README.md) | 1.1.0 | A network start that waits up to 60 s for a slow Wi-Fi, where libogc gives up after 10 s, and a check for a lost address | Public domain | Nothing |
| [hbc_netlog](hbc_netlog/README.md) | 2.2.0 | Your app's `printf` output on the PC, through `tools/hbc.py log` | Public domain | Nothing lasting: a TCP connection to the PC while the app runs |
| [hbc_agent](hbc_agent/README.md) | 1.1.10 | HBC's tools inside your running app: files, status, restart, crash reports, a HOME overlay, the app's last output kept in MEM2 for `hbc.py lastlog` | **GPL v2+** | Listens on TCP 4299 while the app runs; writes files only when the PC asks |
| [wiispk](wiispk/README.md) | 1.2.2 | Clean Wii Remote speaker sound, and any PCM WAV file as the speaker's 6 kHz sound | zlib | Nothing saved; the remote's Bluetooth link stays in sniff mode once set, as the Wii's own software leaves it |
| [slotled](slotled/README.md) | 1.2.0 | The disc-slot light: levels, effects, IOS patterns, the saved setting | zlib | Only the light, except `slotled_save_level`, which writes one byte of SYSCONF |
| [mboard](mboard/README.md) | 2.2.1 | Message Board posts, mail to other Wiis, the daily Mii exchange letter, a channel's New, the address book, the play history | Public domain | Writes the WiiConnect24 mail boxes and address book on the NAND; the play history needs AHBPROT |
| [mii](mii/README.md) | 2.1.1 (drawing 2.6.1) | Miis: read, make, edit and draw them, the Mii database, a Remote's Miis, the Wii Menu's daily Mii exchange | Public domain | Writes the Mii database or a Remote's Miis only when the app saves |
| [usbguard](usbguard/README.md) | 2.0.2 | An app that survives a stuck USB drive: guarded calls, mounts and IOS reloads, a warning, the software unplug | Public domain | Nothing, except `usbguard_free`, which disables every USB port with a drive on it until the drive is replugged |
| [wiifmt](wiifmt/README.md) | 0.2.1 | The Wii's own file formats, read in place: packed files, U8 archives, textures, fonts, layouts and their animations, models | Public domain | Nothing |
| [lytgx](lytgx/README.md) | 0.11.1 | The Wii's own layouts (BRLYT) drawn with GX: pane tree, pictures, windows, text in the system font | Public domain | Nothing |
| [kbd](kbd/README.md) | 0.5.1 | Text entry without the drawing, the keyboard SDK's core: the QWERTY board and symbols, the phone pad (multi-tap and T9), a text with a cursor, word prediction from the Wii's dictionaries | Public domain | Nothing; the app saves the learned words if it wants |
| [kbdui](kbdui/README.md) | 0.29.3 | The Wii Menu's software keyboard from the user's own copy of its art: QWERTY, phone pad, symbols, word prediction; start, poll, read the text | Public domain | Nothing; the app saves the learned words if it wants |

Planned: [sdk/wc24](../docs/plans/wc24.md), all of WiiConnect24. Ideas for later
are in [docs/review.md](../docs/review.md)'s open items.

### What needs AHBPROT

AHBPROT is open when the app's `meta.xml` has `<ahb_access/>` (and any IOS it
reloads keeps it). Only these features need it; everything else in every SDK
works without it. Each library reads no `0x0d8xxxxx` register but
`HW_AHBPROT` while it is closed; its README's "What needs AHBPROT" has the
details.

| SDK | Needs AHBPROT for | Without it |
| --- | --- | --- |
| hbc_agent | The way out's last reset (`HW_RESETS`) for a wedged IOS | STM's reset or the reload stub |
| mboard | The play history (`mboard_log_play`) | `MBOARD_E_NO_AHBPROT` |
| usbguard | Seeing pulls and replugs on the EHCI ports, `usbguard_free`, `usbguard_check` | The replug is waited for by time; no software unplug |
| slotled, hbc_netlog, netjoin, wiispk, mii, wiifmt, lytgx, kbd, kbdui | Nothing | |

## Using one

You need devkitPPC and libogc (HBC itself builds with libogc 3.1.0; see each
README's Needs for others). Then, for any SDK:

1. **Read its README's Quick start.** It gives the Makefile lines (`CFLAGS`,
   `LDFLAGS`, `LIBS` in link order) and a short example;
   `tests/host/test_sdk_quickstarts.py` compiles every quick start as written.
2. **Add it to your build**, one of two ways:
   - **Source:** `netjoin` (one header), `hbc_netlog` (one header, and
     netjoin's), `mboard` and `mii`. Copy the files
     into your project, or point your compiler at the folder and compile its
     `.c` files with yours:

     ```make
     CFLAGS += -I<hbc-reborn>/sdk/mboard -I<hbc-reborn>/sdk/hbc_netlog
     ```

   - **Library:** `hbc_agent`, `wiispk`, `slotled`, `usbguard`, `wiifmt`,
     `lytgx`, `kbd` and `kbdui`. `make -C sdk/<name>` builds
     `sdk/<name>/lib<name>.a` (`libhbcagent.a` for the agent); link it with
     the README's line.
3. **Build its example**, `make -C sdk/<name>/examples/minimal`, and send the
   DOL to a Wii (`python3 tools/hbc.py run sdk/<name>/examples/minimal/<app>.dol`,
   or any Wiiload). Every example shows on the TV what it is doing.

Some SDKs build on others; build those first and link them after:

| SDK | Needs | Link order |
| --- | --- | --- |
| lytgx | wiifmt | `-llytgx -lwiifmt` |
| kbdui | lytgx, kbd, wiifmt | `-lkbdui -llytgx -lkbd -lwiifmt` |

Every other SDK needs only libogc (and the libogc libraries its README
names: libfat, wiiuse, bte, ...).

**More examples:** `sdk/mii/examples/draw` draws Miis; HBC itself uses most
SDKs (`channel/channelapp/Makefile` names each one and what it is for), and the
test apps in `tests/apps/` (`mboard_app`, `mii_app`, `slotled_app`,
`usbguard_app`, `agent_app`, `netlog_app`) drive theirs on a Wii for the
tests.

`hbc_agent.h` and `hbc_netlog.h` used to sit directly in `sdk/`. HBC 1.16.0
removed those paths: use `-I<hbc-reborn>/sdk/hbc_agent` and
`-I<hbc-reborn>/sdk/hbc_netlog`.

## Licences

HBC itself is GPL v2 or later ([COPYING](../COPYING)). The SDKs are licensed
so that apps of any licence can use them, apart from the agent:

- **Public domain** (`hbc_netlog`, `netjoin`, `mboard`, `mii`, `usbguard`, `wiifmt`, `lytgx`, `kbd`, `kbdui`): no conditions. Copy,
  change and ship them in anything, open or closed, with no credit needed.
- **zlib** (`wiispk`, `slotled`): use them in anything, including closed apps,
  on three conditions:
  - don't claim you wrote the original;
  - mark changed copies as changed;
  - keep the licence notice at the end of the `.c` file.

  Credit in your app's documentation is welcome but not required.
- **GPL v2+** (`hbc_agent`): it is built from HBC's own code. An app that
  *ships* with it linked in must be GPL-compatible. For any other app, keep the
  agent in development builds only, for example behind an `#ifdef`.

A file's header says its licence; it wins over this page.

## Adding an SDK

An SDK is a folder, `sdk/<name>/`, with its source, a header named after it
that defines `<NAME>_VERSION`, a `README.md`, and `examples/minimal`.
[hbc_netlog](hbc_netlog/README.md) is the model README; usbguard, slotled
and wiispk follow it. In order:

1. **What it is:** `# <name>: what it does for an app`, then a few short
   paragraphs: what it does and needs, the licence, what it changes on the
   Wii, and a Version line: `Version x.y.z (<NAME>_VERSION)`, the HBC it came
   with, and a one-line history.
2. **Quick start:** the Makefile lines (`CFLAGS`, `LDFLAGS`, `LIBS` in link
   order), a short example, and a pointer to `examples/minimal`. Compile and
   link the example with exactly the documented lines before committing them.
3. **Reference:** in the header's order, tables of every public name, one
   line each, with its error values and limits, and **What it changes on the
   Wii** (part, what changes, how long it lasts).
4. **Design notes:** why it works as it does, its limits, the evidence, and
   its tests.
5. **Versions** (a table: version, HBC, changes) once a line no longer holds
   the history, then **Licence**.

Bump `<NAME>_VERSION`, the Version line and the row above with every change
to the library: the patch number for a fix, the minor for something new, the
major for an API break.

`examples/minimal` is the smallest whole app, on a text console: its Makefile
builds the library first if there is one, links it with the README's line,
and passes `EXTRA_CFLAGS` to the compiler (CI sets `-Werror`). Add it to the
"Build the test apps" step in `.github/workflows/ci.yml`.

Write for people first: what it does and a working example before the details.
Then for agents: exact names, error values and limits in tables, so a search
finds them. Every number comes from a measurement or the code; say which.
Keep the header valid C++ (`extern "C"`, no C-only constructs such as
`_Static_assert`) and add it to `tests/host/test_sdk_cxx.py`. Add a host test
for the parts that run without a Wii.

Then list it everywhere an SDK is listed; the tests named fail until it is:

- this page: a row in the SDK table, in What needs AHBPROT, and under its
  licence (`tests/host/test_sdk_catalog.py`);
- `CHECKED` in `tests/host/test_sdk_quickstarts.py` (its quick start compiles);
- `PAGES` in `tools/wiki.py` (its wiki page; `tests/host/test_wiki.py`);
- the top-level README's SDK table and licence paragraph.
