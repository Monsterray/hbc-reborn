# A universal channel forwarder: research and plan

Research note and phased plan, 2026-11-10. Status: **decided**. Monty chose a
new repository, **forward-reborn**, with our own code, taking ideas from the
forwarders below without copying them. Its `docs/plan.md` carries the plan on
from section 4, and phase 1 (the forwarder as a DOL) is done there. This note
stays as the survey.

A *forwarder* is a NAND channel whose only job is to start something else: a
homebrew DOL or ELF, a USB loader (often with one game), Nintendont with one
GameCube game, or another channel. This note surveys the forwarders that exist,
lists what the System Menu offers a channel, and proposes one forwarder that
covers all of it.

How to read the evidence marks:

- **src**: read in the source (repo and file named; line numbers are from the
  commit named in [Sources](#sources)).
- **doc**: from the project's own README or wiki page.
- **2nd**: a summary or a search snippet only (GBAtemp pages refuse automated
  readers). Treat these as leads and confirm them before relying on them.

## 1. Summary

- Every forwarder with readable source is the same 2009-2011 program, copied
  forward: The Lemon Man's forwarder, then Dimok's, then FIX94/oggzee's
  "forwarder with meta.xml support". It mounts SD then USB, tries a fixed list of
  `boot.dol`/`boot.elf` paths, reads `<arguments>` from `meta.xml`, copies a small
  app booter to MEM2 and jumps. On failure it goes back to the Wii Menu. The two
  Nintendont forwarders and the 2026 Empty Slot Creator follow the same pattern.
- None of them:
  - reads `<ahb_access/>` or `<no_ios_reload/>`;
  - lets the user cancel or pick a fallback;
  - can launch a NAND title, a disc or a GameCube game by ID with arguments;
  - has a HOME button exit;
  - checks parental controls;
  - uses WC24 or the save-data folder.
  Their IOS and AHBPROT come only from the TMD; they never reload IOS.
- Banner, icon and sound come from PC tools (CustomizeMii, ForwardMii, ModMii,
  Benzin-based hand editing). Empty Slot Creator is the only one that makes a
  channel on the Wii itself. It writes the target path after a `FWDPATH=` marker
  in the DOL and re-encrypts and fakesigns the WAD with IOS's crypto.
- The parts a universal forwarder needs already exist in code we maintain:
  - HBC's ELF/DOL loader, argv, `meta.xml` parser and reload stub;
  - HBC's banner tools (PNG to TPL, WAV to BNS, IMET);
  - HBC's WAD packer;
  - Priiloader's hardened `LaunchTitle` and NANDBOOTINFO writer;
  - Nintendont's NIN_CFG argv boot and its launcher caps record (our fork);
  - d2x's `IOCTL_ES_SET_FAKE_SM_LAUNCH` for "return to this channel";
  - FIX94's tiny vWii NAND loader.
- Recommendation: one forwarder DOL that reads its target from a **separate
  config content** in its own title, with an ordered fallback list. One PC tool
  (Python, in this repo's style) builds the banner and the WAD. An on-Wii creator
  can come later. Section 5 has the phases.

## 2. Forwarders found

### 2.1 Comparison table

"Missing" means what the forwarder does when its target isn't found.

| Forwarder | Source / binary | Finds the target | IOS / AHBPROT | Missing | Return | Banner / sound | Known bugs | Worth borrowing |
|---|---|---|---|---|---|---|---|---|
| **FIX94 "forwarder with meta.xml support"** (2011; Lemon Man, Dimok, oggzee lineage) | Mirror: [saulfabregwiivc/wii-forwarder-metaxml](https://github.com/saulfabregwiivc/wii-forwarder-metaxml); original GBAtemp thread 273165 | SD, then USB1..n; for each, four fixed paths (`/apps/usbloader/boot.dol`, `/apps/usbloader_cfg/boot.dol`, then the two `.elf`). argv[0] = path, plus `<arguments>` from that folder's `meta.xml` (src `main.c:57-79, 156-237`) | No IOS reload: TMD IOS and TMD AHBPROT bit as installed (src) | Writes Priiloader's `Pune` word to `0x8132FFFB`, then `SYS_RETURNTOMENU`, with no message (src `main.c:81-87, 284-302`) | None; the app's own exit | Supplied by the WAD tool | Black screen on failure, no message; `fclose(NULL)` on the not-found path (src `main.c:286`); fixed paths compiled in; DolLZ apps get no argv | `meta.xml` args; the `Pune` word so Priiloader doesn't autoboot again; MEM2 staging (`0x92000000` app, `0x93000000` booter) |
| **Nintendont Forwarder for Priiloader** (jmlee337, 2019) | [jmlee337/Nintendont-Forwarder-for-Priiloader](https://github.com/jmlee337/Nintendont-Forwarder-for-Priiloader) | The FIX94 forwarder above with Nintendont paths (`apps/Nintendont`, `apps/Nintendont Slippi`, `apps/NintendontForMelee`; case-sensitive) (doc, src) | As above | `SYS_RETURNTOMENU` (src `main.c:74`) | None | None (it is an HBC app for Priiloader to autoboot) | Case-sensitive folder names (doc) | Shows the "Priiloader autoboots a forwarder DOL" use, which needs no NAND title |
| **nintendont-autoboot-forwarder** (FIX94, 2017) | [FIX94/nintendont-autoboot-forwarder](https://github.com/FIX94/nintendont-autoboot-forwarder) | `sd:/apps/nintendont/boot.dol`, then `.../Nintendont/...`. Reads `sd:/nincfg.bin`, sets `AUTO_BOOT`, clears `USB`, sets `GamePath="di"` and passes the NIN_CFG as argv[1] (src `main.c:52-125`) | As installed (Wii VC: the inject's IOS) | Prints "boot.dol not found!" or "nincfg.bin not found!", waits 2 s, returns from `main` (src) | None | Comes from the Wii VC inject | One game per build (the disc is the inject); settings are compile-time edits | The NIN_CFG-in-argv boot that Nintendont accepts (see 2.2) |
| **Empty Slot Creator** (cmyksoda, Nov 2026, GPLv3) | [cmyksoda/empty-slot-creator](https://github.com/cmyksoda/empty-slot-creator) | Path after a `FWDPATH=` marker in the DOL (247 chars). SD, then USB with 20 x 250 ms spin-up retries; `.dol`, then `.elf`. argv[0] = full path (src `forwarder/main.c:13, 123-152`) | As installed; the WAD reuses USB Loader GX's forwarder ticket and TMD (doc) | Message on screen for 5 s, then `SYS_RETURNTOMENU` (src `main.c:175-180`) | None | Copies the Wii Menu's own empty-slot layout from the user's System Menu, blank names in all languages, 4 s of white-noise ADPCM (doc `how-it-works.md`) | No `meta.xml` args (only argv[0]); vWii needs a second WAD with FIX94's NAND loader, and the wrong WAD freezes a Wii U (doc) | **On-Wii WAD creation**: decrypt with the common key through IOS, patch the marker, re-encrypt, fakesign (doc). A position-independent boot stub in MEM2 with a segment plan (src). Wii/vWii detection by `HW_CHIPREVID` `0xCAFE` (doc). Python `lyt.py`/`tpl.py`/`build_sound.py`/`build_wad.py` tools |
| **USB Loader GX "UNEO" forwarder** (GX team, v5.1 AHBPROT) | Binary WAD only; linked from [wiidev/usbloadergx](https://github.com/wiidev/usbloadergx) README. No source in that repo (2nd) | `usb:/apps/usbloader_gx/boot.dol` and SD (2nd) | AHBPROT bit set in the TMD; "IOS must not be reloaded before launching boot.dol" ([GX issue 2234](https://sourceforge.net/p/usbloadergx/issues/2234/), 2nd) | Unknown | GX's "Return To" setting `UNEO` (doc) | Fixed banner | Without the AHBPROT build, GX lost NAND access (issue 2234, 2nd) | The return-to-forwarder convention: a loader writes the forwarder's title ID into its own exit stub |
| **WiiFlow / WiiFlow Lite forwarders** (FIX94 v14b, title IDs `DWFA` / `WFLA`) | [WiiFlow Channel Installer](https://oscwii.org/library/app/wiiflow_channel_installer) (FIX94, title `000100014E30DD0C`, makes NAND changes); themed WADs such as [wyndchyme/wiiflow-forwarder](https://github.com/wyndchyme/wiiflow-forwarder), [NFX28/WiiFlow-Lite-WFLA](https://github.com/NFX28/WiiFlow-Lite-WFLA) (banner XML for Benzin, prebuilt DOL) | `apps/wiiflow` / `apps/wiiflow_lite` boot.dol (2nd) | IOS58 with AHBPROT (2nd, [WiiFlow wiki](https://sites.google.com/view/wiiflow-wiki/forwarder-channels)) | Unknown | A **hidden second forwarder** is installed so WiiFlow comes back after a plugin, GameCube or homebrew launch (2nd) | Theme packs with 16:9 and 4:3 banners (doc) | The Wii WADs freeze vWii; a separate vWii build is needed (2nd) | The hidden return channel; the theme-pack idea |
| **CustomizeMii + ForwardMii** (Leathl; djdynamite123; WiiDatabase mod) | [Brawl345/customizemii](https://github.com/Brawl345/customizemii) (C#); [ForwardMii page](https://www.sites.google.com/site/completesg/useful-tools/customizemii/forwardmii) | Simple mode: one folder name gives `SD:/apps/<name>/boot.dol` (then `.elf`, USB). Complex mode: up to 16 `SD:/` or `USB:/` paths, compiled at build time with devkitPPC (doc; src `CustomizeMii_Forwarders.cs:39-72`) | ForwardMii DOL is "based on the usbloadergx forwarder source" (2nd) | Unknown | None | **Full banner editor**: TPL import, BNS/WAV/AIFF sound, IMET names, optional 4:3/16:9 loading screen (doc) | Windows-only (.NET); needs devkitPPC for complex mode | The 16-path list; the per-language name editor; the loading-screen idea |
| **ModMii "Forwarder DOL/ISO Builder"** (XFlak) | [ModMii usage](https://modmii.github.io/usage.html) (closed batch-file tool) | Targets: an SD/USB app, an installed channel, or the Internet Channel opened to a URL. Output: a DOL for HBC/Priiloader, or a forwarder injected into an ISO (doc) | Unknown | Unknown | Unknown | DOL or ISO only, no banner | Not open source | Target kinds beyond apps: a channel, and a URL in the Internet Channel |
| **Narolez NForwarder** | Named on [WiiBrew: WAD](https://wiibrew.org/wiki/WAD) as "source exists and is easily modifiable"; no repo found | Unknown | Unknown | Unknown | Unknown | Template WAD | Unknown | (Historical) |
| **TriiForce / Mighty Channels** (Wiimm-era; Marc Robledo v11.1) | [triiforce export](https://github.com/QuiCkxTHOMASx/triiforce); [Mighty Channels](https://gamebrew.org/wiki/Mighty_Channels_Wii) | Launches an installed or emulated-NAND channel: reads the TMD, loads the boot content DOL from NAND, ES_Identify as that title (src `main.c:690-830`) | Reads the IOS from TMD offset `0x18B`, loads a cIOS with that base, writes `0x3140`/`0x3188` (src `main.c:708-828`) | Error text | **`tell_cIOS_to_return_to_channel()`**: d2x/Waninkoko ES ioctl `0xA1` with the launcher's own title ID, so the title's "Wii Menu" button comes back to the launcher (src `tools.c:606-640`). Mighty Channels also renames the virtual NAND's System Menu ticket to force a reboot on return (2nd) | n/a | Needs cIOS; Mighty Channels' ticket rename breaks SNEEK (2nd) | Return-to-channel via d2x `0xA1` (handler in [d2x-cios `source/es-plugin/plugin.c:511-525`](https://github.com/wiidev/d2x-cios)); copying SYSCONF into the emulated NAND to fix remotes and aspect (2nd) |
| **tiny-vwii-nand-loader** (FIX94; megazig stub, TinyLoad, Dimok) | [FIX94/tiny-vwii-nand-loader](https://github.com/FIX94/tiny-vwii-nand-loader) | A boot content that loads the forwarder DOL from the channel's own contents (doc README) | n/a | TinyLoad heritage: falls back to HBC `JODI` (doc) | n/a | n/a | — | Required for every vWii build: vWii jumps to the entry point and skips the forwarder's crt0 stub (Empty Slot doc) |
| **Boot2vWii** (WiiDatabase, 2026) | [WiiDatabase/Boot2vWii](https://github.com/WiiDatabase/Boot2vWii) | Wii U side: `CMPTLaunchTitle(TID)` or `CMPTLaunchMenu` (src `main.c`) | n/a | n/a | n/a | Wii U Menu icon (128x128 PNG), DRC splash | Not a VC inject: no GamePad control (doc) | A vWii target is a Wii U `.wuhb` plus our Wii channel |
| **Wii VC injectors** (TeconMoon mod, UWUVCI) | [timefox/TeconMoon-s-WiiVC-Injector-Mod](https://github.com/timefox/TeconMoon-s-WiiVC-Injector-Mod), [UWUVCI-AIO-WPF](https://github.com/stuff-by-3-random-dudes/UWUVCI-AIO-WPF) | Replace the inject's `main.dol` with a forwarder; TeconMoon has a "vWii NAND Title Launcher" by title ID (2nd) | Inject's IOS | — | Wii U Menu | Wii U icon, banner, DRC | GamePad and menu-return behaviour undocumented | Out of scope except as a packaging target |
| **WiiVC Launch** (Lynx64, Aroma plugin 2.0.2) | [hb-app.store](https://hb-app.store/wiiu/WiiVCLaunch) | Wii U side | — | — | — | — | — | "Preserve SYSCONF on Wii VC launch" (2nd) |
| **Priiloader autoboot** (alternative, not a channel) | Our fork, priiloader-reborn | Autoboots a DOL or a title; `LaunchTitle` writes NANDBOOTINFO and calls `ES_LaunchTitle` (src `titles.cpp:626-762`, `state.cpp:176-200`) | Settings "Use System Menu IOS" / "IOS to use" | Back to Priiloader's menu | Return-to setting: System Menu, Priiloader or file (src `settings.h:129-132`) | n/a | Re-install on each target update (jmlee337 doc) | The most careful title-launch sequence we have; the magic words `Daco`/`Pune`/`Abra` at `0x8132FFFB` (src `main.cpp:23-27, 2583-2594`) |

The research found no source for these names, so they are left out:
"Forwarder Generator 1.7", "Wii-Forwarder-Creator", "FWDR", "WadForwarder",
Rodries/blackb0x forwarders, Neogamma/YAL forwarders, neek2o/UNEEK forwarders
and postLoader's forwarder ("use the forwarder channel, Priiloader can't pass
AHBPROT on 4.3", [gamebrew](https://gamebrew.org/wiki/Postloader_Wii), 2nd).
Collections of prebuilt WADs:
[cmyksoda/Wii-Forwarders](https://github.com/cmyksoda/Wii-Forwarders),
[ForwarderFactory](https://github.com/ForwarderFactory) (also `wii-banner-renderer`
and `wii-banner-documentation`, worth reading in phase 3),
[gamebrew Forwarder Collection](https://gamebrew.org/wiki/Forwarder_Collection_Wii).

### 2.2 How the loaders take a target

The forwarder starts these loaders the way they already expect, so none needs
patching.

- **Homebrew DOL/ELF**:
  - HBC passes argv[0] = full path plus the `<arguments>` from `meta.xml`
    (`channel/channelapp/source/xml.c:200-245`).
  - It honours `<ahb_access/>` by patching the AHBPROT reset and reloading to
    `APPS_IOS_VERSION`, and skips the reload for `<no_ios_reload/>`
    (`main.c:1024-1052`, `xml.c:330-335`).
  - The loader is `loader_reloc.c:266-289`, and `set_argv` checks `ARGV_MAGIC` at
    entry+4.
- **USB Loader GX**: a 4- or 6-character argument with no `=` or `-` is a game ID
  to boot straight away (`QuickGameBoot`). `-ios=`, `-bootios=`, `-usbport=` and
  `-config=` are options (usbloadergx `source/StartUpProcess.cpp:117-180, 314`).
- **WiiFlow Lite**: the same 4/6-character game ID, plus `ios=`, `waitdir=` and
  `Waitloop` ([Fledge68/WiiFlow_Lite](https://github.com/Fledge68/WiiFlow_Lite)
  `source/main.cpp:51-67`).
- **Nintendont**:
  - argv[1] is a raw NIN_CFG. It boots without a menu only if the magic is
    `0x01070CF6`, `Version == NIN_CFG_VERSION`, `MaxPads` is in range and
    `NIN_CFG_AUTO_BOOT` (bit 7) is set (`loader/source/main.c:614-628`).
  - The version is `0x0B` upstream and `0x0C` in our fork
    (`common/include/CommonConfig.h:8`). A wrong version silently drops to the
    picker. One researcher's claim that "mainline doesn't take argv" is wrong:
    this path dates from FIX94's commit `ad9ad25`.
  - Our fork adds a `$$NinCfgCaps` record to the loader DOL, with the accepted
    versions and the bits a launcher may set (`CommonConfig.h:98-104, 174-189`,
    commit `47d8d69`). USB Loader GX reads it (`source/GameCube/GCGames.cpp:719-740`)
    and builds NIN_CFG in `source/usbloader/GameBooter.cpp:1799-1919`.
  - Never delete the user's `nincfg.bin`: GX did, and Nintendont then showed its
    chooser ([GX issue 2297](https://sourceforge.net/p/usbloadergx/issues/2297), 2nd).
- **A NAND title**:
  - libogc `WII_LaunchTitle` / `WII_LaunchTitleWithArgs` write NANDBOOTINFO
    (`argbuf` 0x1000 bytes) and call `ES_LaunchTitle` (libogc `wiilaunch.c:246-338`).
  - Priiloader's `LaunchTitle` adds play-log, WC24 clean-up, state, video and
    mount shutdown first.
  - In this repo, `tests/apps/launch_title` records that a direct
    `WII_LaunchTitle` hung on a black screen on the bench Wii, and that the HBC
    reload stub path worked. The forwarder should launch titles through a stub
    like HBC's (`channel/channelapp/stub/stub.c:40-152`), not from a running libogc.
- **How loaders see a forwarder**: USB Loader GX's channel launcher treats a
  title with TMD `title_type == 0 && group_id == 0` as a forwarder. It reloads IOS
  keeping rights instead of booting it as a game (`source/Channels/channels.cpp:208, 434`).
  Our TMD should keep those fields so GX and WiiFlow launch it correctly.

## 3. What the System Menu offers a channel

The "Handled by" column names the forwarders above that do anything with each
feature.

| Feature | What it is | Handled by |
|---|---|---|
| **Banner, icon, sound** | `opening.bnr` is content 0 ([WiiBrew: Opening.bnr](https://wiibrew.org/wiki/Opening.bnr)). See the notes below the table | Generators only (CustomizeMii, ForwardMii, Empty Slot's Python tools, HBC's own `channel/banner`); forwarder DOLs never touch it |
| **Title layout** | `/title/00010001/<id>/content` (TMD + contents) and `/data` (save data). The TMD carries the IOS at `0x184`, title type, group ID `0x198`, region `0x19C`, access rights `0x1D8` (bit for full PPC hardware access = AHBPROT; DVD-video) and the boot index `0x1E0` ([WiiBrew: Title metadata](https://wiibrew.org/wiki/Title_metadata)). Types: `00010001` channel, `00010002` system, `00010004` game channel, `00010008` hidden | UNEO and WiiFlow set the AHBPROT bit; WiiFlow uses a hidden channel for return; all reuse a template ticket/TMD |
| **Save data / Data Management** | A channel's `data/` folder; a `banner.bin` there gives the save its icon and name in Data Management ([WiiBrew: Savegame files](https://wiibrew.org/wiki/Savegame_files), not yet read; confirm in phase 3). Data Management also lists the channel's size and deletes it | **None** |
| **HOME menu, Reset, Power** | Nintendo's HOME Menu library (remote settings, speaker volume, rumble) belongs to the SDK; homebrew draws its own. Reset and Power are SYS callbacks. The System Menu's HOME is off while the channel runs | **None.** Every forwarder runs a second or two and ignores buttons |
| **Return to the Wii Menu** | `SYS_RETURNTOMENU` / `WII_ReturnToMenu` (title `1-2`), or the HBC reload stub (`STUBHAXX` at `0x80001804`, return title at `0x80002f00/08`; see [return-path.md](return-path.md)) | FIX94 forwarder (with `Pune`); Empty Slot; Nintendont forwarders |
| **Return to the channel** | A loader writes the channel's ID into its exit stub (GX "Return To", `source/lstub.cpp:11-81`); d2x ES ioctl `0xA1` replaces the System Menu launch (TriiForce); a hidden return channel (WiiFlow) | UNEO, WiiFlow, TriiForce |
| **Parental controls** | SYSCONF `IPL.PC`: on/off and a maximum age, plus the PIN ([WiiBrew: SYSCONF](https://wiibrew.org/wiki/SYSCONF)); libogc has `CONF_GetParentalPassword` (`conf.c:491`) but no on/off getter. The System Menu applies ratings to discs and the Shop; a channel can check them itself | **None** |
| **Video and language settings** | SYSCONF `IPL.AR` (16:9), `IPL.PGS` (progressive), `IPL.LNG`, region (`CONF_Get*` in libogc `conf.c:304-570`) | Implicit: `VIDEO_GetPreferredMode` only |
| **WiiConnect24** | Download tasks (`nwc24dl.bin`), Message Board mail, slot light, title boot from mail via NANDBOOTINFO ([WiiBrew: NANDBOOTINFO](https://wiibrew.org/wiki//shared2/sys/NANDBOOTINFO)). This repo: `sdk/mboard` (mail, address book), `sdk/slotled`, and the [wc24 plan](../plans/wc24.md) | **None** |
| **Mii** | Channels may read the Mii database (`sdk/mii`) | None (not needed) |
| **Launch arguments** | NANDBOOTINFO `argbuf` gives a NAND title its argv ("may also be used to pass something like argv to titles launched from NAND", WiiBrew) | None of the forwarders *receive* arguments, so a Message Board link can't pick a target |
| **vWii** | Different WAD: needs FIX94's NAND loader as the boot content; detect with `HW_CHIPREVID` (`0x0d8005a0`, `0xCAFE` in the top half; `channel/channelapp/stub/ios.c:373`) | WiiFlow (separate WAD), UNEO vWii, Empty Slot (builds both) |

Banner, icon and sound in detail:

- The IMET header holds sizes and 10 language names of 84 bytes each, then a U8
  archive with `meta/banner.bin`, `meta/icon.bin` and `meta/sound.bin`.
- `banner.bin` and `icon.bin` are IMD5 + LZ77 U8 archives holding BRLYT, BRLAN
  and TPL files.
- `sound.bin` is one of:
  - BNS: DSP-ADPCM with an intro and a loop point;
  - WAV: 16-bit PCM, with an intro and a loop, optionally LZ77;
  - AIFF: plays once.
- The page states no size limits. Measure them in phase 3.

## 4. Design of the universal forwarder

Working name: **`fwd`**. Its parts are the *channel* (a WAD), the *target*
(what it starts) and the *builder* (the PC tool).

### 4.1 Features

1. **Targets**, any of:
   - `app`: a DOL or ELF by path or by HBC folder name, with `meta.xml` args,
     `<ahb_access/>` and `<no_ios_reload/>` honoured as HBC does;
   - `loader-game`: USB Loader GX or WiiFlow Lite plus a game ID;
   - `gc-game`: Nintendont plus a game path or ID and NIN_CFG settings, checked
     against the loader's caps record;
   - `title`: an installed channel or system title by title ID, with optional
     NANDBOOTINFO arguments;
   - `disc`: the inserted disc, via the System Menu's disc channel or a TinyLoad-style
     launch, as a last resort;
   - `hbc`: the Homebrew Channel (any of `OHBC`, `LULZ`, `JODI`, `HAXX`);
   - `menu`: the Wii Menu.
2. **An ordered fallback list.** Each entry is a target plus its devices
   (`sd`, `usb`, `usb2`). The forwarder takes the first one that exists. This
   replaces the four or sixteen fixed paths. The last entry is always `hbc`, then
   `menu`.
3. **Device handling.** SD first, then USB with a spin-up wait (Empty Slot: 20 x
   250 ms). Use `sdk/usbguard` so a stuck drive can't hang the forwarder (see
   the usbguard and stuck-USB notes). Unmount before the hand-off.
4. **A short, visible start.** The text console is never a black screen. It
   shows "Starting X from SD..." and the chosen fallback. **B or HOME during the
   first 1.5 s** opens a small menu: retry, the other targets, HBC or the Wii
   Menu. A Reset press goes back to the Wii Menu. Power turns the Wii off.
5. **A clear failure screen.** It names every path tried and why each failed,
   and offers HBC or the Wii Menu. No silent `SYS_RETURNTOMENU`.
6. **Return.**
   - The app's exit comes back to the forwarder or the Wii Menu, as configured.
   - For apps, install an HBC-compatible reload stub with the return title set.
     For loaders, pass the forwarder's title ID where the loader takes one. For
     titles, use d2x `0xA1` when a d2x cIOS is present.
   - Write `Pune` before going to the Wii Menu, so Priiloader doesn't autoboot.
7. **IOS.**
   - Default: keep the TMD's IOS (58) and AHBPROT, like every forwarder that works.
   - Per target, allow reloading to a named IOS or cIOS while keeping AHBPROT,
     using HBC's `patch_ahbprot_reset` path and usbguard's reload.
   - Never reload IOS before a loader that needs the forwarder's rights
     (GX issue 2234).
8. **System Menu features.**
   - The banner, icon and sound, with names in all 10 languages, are built by
     the PC tool.
   - An optional **parental-controls gate**: if `IPL.PC` is on and the target is
     marked restricted, ask for the PIN.
   - **Launch arguments**: if the forwarder was started with NANDBOOTINFO args
     (a Message Board link or another app), they pick or override the target.
   - A **save banner** in `data/`, so Data Management shows the forwarder with
     its own icon. It also gives the forwarder somewhere to remember the last
     working fallback.
   - Optional slot-light blink while loading (`sdk/slotled`).
9. **vWii.** The builder makes a second WAD with FIX94's NAND loader as the boot
   content. The forwarder checks `HW_CHIPREVID` and refuses a Wii-only target on
   vWii.

### 4.2 How a target is configured

- The config is a small versioned text file, `fwd.cfg` (INI-like, ASCII, under
  4 KiB). It is stored as **its own content in the forwarder's title** and read
  at start with `ES_OpenContent` on the running title.
  - The DOL stays byte-identical across forwarders. The banner and DOL contents
    can be shared.
  - Changing a target means swapping one content and re-hashing it in the TMD,
    which is what Empty Slot does to one string inside the DOL.
- Fallback for a DOL boot (testing from HBC or Wiiload): read
  `sd:/apps/<folder>/fwd.cfg` next to the DOL, or argv.

Example:

```ini
version = 1
name = Nintendont: Melee
countdown_ms = 1500
return = menu          ; menu | forwarder | hbc
parental = 12          ; ask for the PIN if IPL.PC limits below this age

[target]
kind = gc-game
loader = /apps/nintendont/boot.dol
game = /games/GALE01/game.iso
nin.config = memcard_emu, auto_boot
nin.video = auto
devices = sd, usb

[target]
kind = loader-game
loader = /apps/usbloader_gx/boot.dol
game = GALE01

[target]
kind = hbc
```

- **Title ID.** The builder takes a 4-character ID or makes one from the target,
  as Empty Slot does from the path, so rebuilding replaces the old channel. It
  warns about IDs that are already in use: `OHBC`/`LULZ`/`JODI`/`HAXX`, `UNEO`,
  `ULNR`, `DWFA`, `WFLA`, Nintendo's ranges.
- **Hidden companion** (optional, WiiFlow-style). The builder makes a second,
  hidden `00010008` title with the same DOL and config, for loaders whose
  "return to" setting must point at an ID that isn't on the grid.

### 4.3 Fallbacks, in order

1. Each `[target]` in order. A target counts as present when its file exists and
   parses, for Nintendont when the caps record accepts our NIN_CFG version, and
   for a title when its TMD is on NAND.
2. The last target that worked, from `data/` (it moves to the front only for
   that boot, and is shown).
3. HBC: the first installed of `OHBC`, `LULZ`, `JODI`, `HAXX`.
4. The Wii Menu, with `Pune` written first.

Every step is logged on the console and, in a debug build, to `sd:/fwd.log`
and to the `netlog` port as HBC tests do.

### 4.4 The builder

- `tools/fwd/build.py` (Python; packages in `.venv`). It takes:
  - `fwd.cfg`;
  - a banner source: PNG images (icon 128x48, banner 608x456), a WAV sound
    with optional loop points, and the 10 names; or a theme folder; or an
    existing `opening.bnr`;
  - the title ID.
- It writes `<name>-<ID>.wad` and, with `--vwii`, `<name>-<ID>-vWii.wad`.
- It reuses this repo's `channel/banner` tools (`png2tpl.py`, `mkbns`, `lz77`,
  `addimd5.py`, `join-imet.py`) and `channel/title`'s pywii-based WAD packing.
- It fakesigns like the HBC WAD build. Keys never enter the repo.
- Later, an on-Wii creator (an HBC app) can do the same with IOS crypto, as
  Empty Slot does.

### 4.5 Where it lives

Two options, for Monty to choose:

- **`docs/research/` + `sdk/fwd` + `tools/fwd` in hbc-reborn.** It reuses the
  banner tools, WAD packer, stub, loader, `xml.c`, usbguard, slotled and the
  Dolphin/bench harness directly, and its tests join `tests/dolphin` and
  `tests/wii`. Cost: HBC's repo grows a second product, and versions get mixed
  (HBC's `x.y.z` bump rule would apply to forwarder pushes).
- **A new repo, `fwd-reborn` (recommended).** It has its own version, releases
  and WADs, and takes hbc-reborn's loader, stub and banner tools as a subtree or
  copies them with a sync check. Its tests use the wii-bench template
  (`template/tools/dolphin_nand.py`, `dolphin_run.py`) rather than HBC's test
  folder. This research note stays here.

**No new repo is created until Monty says so.**

## 5. Phased plan

Each phase ends with a check. NAND writes and WAD installs on a real Wii happen
only in the phases marked **[Wii install: needs Monty's OK]**, only on `devwii`
(`--wii devwii`, never lrwii or prod), and with BootMii and Priiloader in place.

**Phase 0: decisions (Monty).**
- Pick the repo (4.5).
- Pick the name.
- Agree the config format and the target kinds for 1.0.
- Choose whether the GPLv3 Empty Slot code may be reused or only read. HBC is
  GPLv2; the FIX94-lineage forwarder is zlib.

**Phase 1: the forwarder as an HBC app (DOL only, no NAND).**
- Build `fwd.dol` from HBC's loader (`loader_reloc.c`), argv and `xml.c`.
- Read `fwd.cfg` from its own folder.
- Implement the `app`, `hbc` and `menu` targets, the SD/USB search with
  usbguard, the console screen, the B/HOME countdown menu, the failure screen
  and `Pune`.
- Host tests (`tests/host`): the config parser, the fallback order, and the
  argv builder against HBC's, including a fuzz pass on the parser.
- Dolphin: boot the DOL with an emulated SD holding `tests/apps/netlog_app`.
  Check argv over netlog, the missing-target screen (`hbc.py screen` / frame
  dump) and the HOME menu with the scripted DSU pad (see the Dolphin pad-menu
  notes).
- Bench (`--wii dev`): `hbc.py send` the DOL and confirm that the target app
  reports its argv. The forwarder exits to HBC, so the job leaves the Wii in HBC.

**Phase 2: loader and GameCube targets (still DOL only).**
- `loader-game`: GX and WiiFlow Lite with a game ID.
- `gc-game`: NIN_CFG from config, checked against `$$NinCfgCaps`, never
  deleting `nincfg.bin`.
- Dolphin: GX quick boot with a test image, and Nintendont boot to the game's
  first frame.
- Bench: the same through `hbc.py send`. GameCube needs a game file on SD
  (`hbc.py put`); no disc needed.

**Phase 3: the channel (WAD build; Dolphin NAND only).**
- `tools/fwd/build.py`: banner, icon and sound from PNG/WAV, 10 names, config
  content, TMD with IOS58 + AHBPROT, `title_type`/`group_id` as GX expects.
- Measure the banner and sound limits in Dolphin.
- Host checks: parse the ticket/TMD, content sizes and SHA-1s, IMET MD5, and
  round-trip the banner through usbloadergx's `OpeningBNR`/banner code or
  ForwarderFactory's renderer.
- Dolphin: install the WAD into a throwaway NAND (`dolphin_smoke.py <wad>` or
  wii-bench `dolphin_nand.py install_wad`) and boot it. With cheats on (so
  `HBReload` keeps out), check:
  - the channel starts the target;
  - the target's exit returns to the channel or the menu, as configured;
  - `ES_OpenContent` reads the config content;
  - the banner shows in the real Wii Menu (with a System Menu NAND, as
    `dolphin_mboard.py --restore` does).

**Phase 4: titles and return-to.**
- The `title` target, through an HBC-style stub with NANDBOOTINFO.
- Return-to through d2x `0xA1` when d2x is present (all three Wiis have d2x
  11.1.0 in 248-251).
- Receiving NANDBOOTINFO args.
- The hidden companion title.
- Dolphin first. Dolphin has no cIOS, so `0xA1` can only be checked on a Wii.

**Phase 5: the first real install. [Wii install: needs Monty's OK]**
- On devwii only:
  1. Install one forwarder WAD in one version-checked job, with the installer
     sent `--no-wait` (see the install-then-test note).
  2. Run the target matrix from phases 1, 2 and 4 from the Wii Menu.
  3. Test return-to-channel through d2x.
  4. Uninstall in the same session.
- Starting a channel from the Wii Menu takes a remote press on the Wii Menu,
  which the bench can't do blind. Plan this as an **attended run**, with
  numbered steps for Monty. Alternatively, start the installed title from a
  test app through the HBC stub, which is the path `tests/apps/launch_title`
  already uses.

**Phase 6: System Menu extras.**
- The parental gate.
- The save banner in `data/`.
- The slot light.
- A Message Board mail whose link starts a given target (with `sdk/mboard`;
  needs the WC24 boot research).
- Optional: an `<ahb_access/>`-style per-target IOS reload.
- Check each on Dolphin, then on devwii.

**Phase 7: vWii and the on-Wii creator.**
- The vWii WAD with FIX94's NAND loader (no Wii U on the bench, so this needs a
  tester with a Wii U).
- An HBC app that writes forwarder WADs to `sd:/wad` using IOS crypto, as Empty
  Slot does. It does not install them.

## 6. Open questions

- What the System Menu does with parental controls for NAND channels:
  - whether it blocks a channel by a rating;
  - where the TMD or IMET would carry one, if anywhere.
- The `data/banner.bin` format and whether Data Management shows a channel's
  save without it. Read WiiBrew's Savegame and Content.bin pages in phase 3.
- The `opening.bnr` size limits and the BNS loop-point encoding.
  `channel/banner/tools/mkbns.c` already writes loop points; measure the limits.
- Whether Dolphin's NAND launch of a title with NANDBOOTINFO args matches a
  real Wii.
- Why `WII_LaunchTitle` from a running libogc app hung on the bench Wii
  (`tests/apps/launch_title`). The plan avoids it by using a stub; the cause
  is still worth knowing.
- The UNEO and FIX94 v14b forwarder sources: GX's SourceForge SVN history may
  have them.
- How a Wii VC inject's GamePad and Wii U Menu return behave with our DOL as
  `main.dol`.

## Sources

Read in the source (commit used):

- [saulfabregwiivc/wii-forwarder-metaxml](https://github.com/saulfabregwiivc/wii-forwarder-metaxml) `6cd7b32`: `source/main.c`
- [FIX94/nintendont-autoboot-forwarder](https://github.com/FIX94/nintendont-autoboot-forwarder) `7a7cafe`: `source/main.c`, README
- [jmlee337/Nintendont-Forwarder-for-Priiloader](https://github.com/jmlee337/Nintendont-Forwarder-for-Priiloader) `ea66e56`: README, `source/main.c`
- [cmyksoda/empty-slot-creator](https://github.com/cmyksoda/empty-slot-creator) `45073eb`: README, `docs/how-it-works.md`, `forwarder/main.c`
- [FIX94/tiny-vwii-nand-loader](https://github.com/FIX94/tiny-vwii-nand-loader): README
- [WiiDatabase/Boot2vWii](https://github.com/WiiDatabase/Boot2vWii) `5c4f712`: `source/main.c`, README
- [Brawl345/customizemii](https://github.com/Brawl345/customizemii) `e95fa87`: `CustomizeMii/CustomizeMii_Forwarders.cs`
- [TriiForce export](https://github.com/QuiCkxTHOMASx/triiforce) `7829548`: `source/main.c`, `source/tools.c`
- [Fledge68/WiiFlow_Lite](https://github.com/Fledge68/WiiFlow_Lite) `69c0d4d`: `source/main.cpp`
- Our forks (Monsterray on GitHub):
  - usbloadergx: `source/StartUpProcess.cpp`, `source/Channels/channels.cpp`,
    `source/lstub.cpp`, `source/usbloader/GameBooter.cpp`,
    `source/GameCube/NIN_Config.h`, `GCGames.cpp`,
    `source/homebrewboot/BootHomebrew.cpp`, `source/system/IosLoader.cpp`
  - Nintendont: `common/include/CommonConfig.h`, `loader/source/main.c`
  - priiloader-reborn: `src/priiloader/source/titles.cpp`, `state.cpp`,
    `main.cpp`, `include/settings.h`
  - d2x-cios: `source/es-plugin/ioctl.h`, `plugin.c`
- libogc (devkitPro): `libogc/wiilaunch.c`, `libogc/conf.c`
- This repo: `channel/channelapp/source/{main.c,loader_reloc.c,xml.c}`,
  `channel/channelapp/stub/{stub.c,ios.c}`, `channel/banner/`, `channel/title/`,
  `tests/apps/launch_title/main.c`, [return-path.md](return-path.md)

Documentation and wiki pages:

- [WiiBrew: Opening.bnr](https://wiibrew.org/wiki/Opening.bnr)
- [WiiBrew: Title metadata](https://wiibrew.org/wiki/Title_metadata)
- [WiiBrew: NANDBOOTINFO](https://wiibrew.org/wiki//shared2/sys/NANDBOOTINFO)
- [WiiBrew: SYSCONF](https://wiibrew.org/wiki/SYSCONF)
- [WiiBrew: WAD](https://wiibrew.org/wiki/WAD)
- [ForwardMii](https://www.sites.google.com/site/completesg/useful-tools/customizemii/forwardmii)
- [ModMii usage](https://modmii.github.io/usage.html)
- [WiiFlow Channel Installer](https://oscwii.org/library/app/wiiflow_channel_installer)

Secondary (summaries or snippets; confirm before relying on them):

- [WiiFlow wiki: forwarder channels](https://sites.google.com/view/wiiflow-wiki/forwarder-channels)
- [USB Loader GX issue 2234](https://sourceforge.net/p/usbloadergx/issues/2234/)
- [USB Loader GX issue 2297](https://sourceforge.net/p/usbloadergx/issues/2297)
- [Mighty Channels](https://gamebrew.org/wiki/Mighty_Channels_Wii)
- [postLoader](https://gamebrew.org/wiki/Postloader_Wii)
- [TeconMoon's WiiVC Injector](https://www.gamebrew.org/wiki/TeconMoons_WiiVC_Injector)
- [WiiVC Launch](https://hb-app.store/wiiu/WiiVCLaunch)
