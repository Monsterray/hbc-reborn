# Changelog

One line per version, from the commit that set it. Findings, measurements and hardware
results for each version are in [docs/history/](docs/history/).

## 1.16 ([details](docs/history/1.16.md))

- **1.16.16** (2026-12-28): the menu no longer freezes when IOS hangs as HBC starts: the check that restarts HBC for a dead network read the NAND, which waited for the hung IOS too; two Wii tests brought up to date (`wii_net_restart.py`, `wii_file_errors.py`)
- **1.16.15** (2026-12-27): HBC starts wherever its `.bss` ends: malloc takes its memory from MEM2 only, where some builds were handed memory past MEM1's end and died at the start (#73; 1.16.14 is not one of them); HBCS `mem1_unused`, and the build warns when MEM1 runs short; the TV shows the list of timed IOS calls again when the menu draws nothing for 20 s, and the call that asks ES for the channel's contents is in that list, before the first frame; HBC starts itself again once when its network does not start (two failed starts, or a start or clean-up that hangs), where it used to try for ever in an IOS that never recovers (`hbc.py net-hang wait` turns it off); a lost address is noticed and the network started again; RESET, Exit and power off that hang behind a black screen end in a reset after a time limit (30 s for HBC's clean-up, 15 s for the way out itself), and so do RESET and Power in a menu that has drawn nothing for 10 s; with a dialog or the HOME menu open they close it and HBC exits (Dolphin shows HBC ask for the reset; the reset itself has not run on a Wii); an exit during a join waits up to 3 s for it to stop; `hbc.py find` finds HBC again after a discovery error; netjoin 1.1.0 (`netjoin_lost()`, no handle leaks, 60 s for WiiConnect24's start-up) and hbc_agent 1.1.10 (no network start while the app exits, a lost address is noticed; apps link it again, which they did not on develop since 1.16.14 (#74))
- **1.16.14** (2026-12-25): the network start waits up to 60 s for a slow Wi-Fi, where libogc gives up after 10 (sdk/netjoin 1.0.0, used by HBC, hbc_agent 1.1.8 and hbc_netlog 2.2.0); the HOME overlay no longer crawls while the Wii joins the network (hbc_agent 1.1.8); three NAND file-size buffers got a cache line of their own; `tests/apps/netprobe` shows why a Wii does not join, and its joins run in Dolphin with the CPU cache emulated; `tests/wii/wii_install.py` also checks that the installed HBC joins the network after a relaunch
- **1.16.13** (2026-12-13): every SDK cleaned up for outside use (headers, quick starts checked by a test, minimal examples; bug fixes in mboard 2.2.1, mii 2.1.1, wiifmt 0.2.1, wiispk 1.2.2, slotled 1.2.0, hbc_agent 1.1.7, kbd 0.5.1, lytgx 0.11.1, kbdui 0.29.3, usbguard 2.0.2); hbc_netlog 2.1.0 starts the network and connects again, so an app's log is not lost after an IOS reload (#63); `hbc.py log` reads each app on its own thread, so a crashed app no longer stops it (#65); the move tests pass with a space in TMP (#64)
- **1.16.12** (2026-12-13): the reload stub sets DBAT1L (its `asm.h` numbered it as DBAT1U since the original HBC, so the uncached mapping kept the previous app's lower half); the stub's assembly rebuilds when its headers change; usbguard 2.0.1 (a mount given up on keeps its own arguments (#55)); grey and 16-bit PNG icons decode right, other layouts are refused (#57)
- **1.16.11** (2026-12-11): mii drawing 2.6.0, as the Wii Menu's RFL draws and sharper where it counts: the mask colour straight (#58), RFL's icon light and camera (#59, `MII_ICON_FOVY`), late Z for effects (#60), no dither in faces and captures (#61), effects keep their alpha in icons (#62); lights as a choice (`MII_LIGHT_ICON`, `MID`, `SOFT`; HBC's avatar uses SOFT); konstant TEV colours, native part textures, s16 normals; face mipmaps down to 32 px; `mii_smooth_*` smooth edges (HBC's avatar is smoothed); `mii_mask_size_for`; `mii_gpu_*` GPU timer; examples build with libogc2; `hbc.py avatar` and HBCS avatar timing
- **1.16.10** (2026-12-09): a badge's clear texels write no depth, so the Updated pill has no grey square round it; mboard 2.2.0 (a channel's New: `msg.icon_new` posts or sends an app message that makes a channel's icon say "New", and `mboard_app_take` takes a channel's own; `tests/apps/wc24new`); nandget, nandput and mii_res_probe build HBC's `nandperm.c`
- **1.16.9** (2026-12-09): CI: git in the devkitPPC container trusts the checkout, so test_check_secrets runs there
- **1.16.8** (2026-12-09): mboard 2.1.0 (`mboard_send_exchange` sends the Wii Menu's daily Mii exchange letter to up to 8 confirmed Wii friends, chosen as the Menu chooses them (#51)); the NAND permission patch in mboard and HBC puts back only the sites it lifted, so a play-history line takes 184 ms instead of 336 (#53); mboard's README explains the 510 ms first network-time open as once per run (#54); host tests run on CI's Linux runners (leaks, glibc, case-sensitive paths, gcc 12 ASan hang)
- **1.16.7** (2026-12-08): kbdui 0.29.2 (a board change leaves the text box's scroll arrows fading, as the Wii Menu's does, instead of jumping them to their end (#36)); HBC's keyboard playground, keyboard test, Mii picker and Mii playground pulse the controller whose D-pad moves their focus, as HBC's other views do (#33); HBC's D-pad rumble goes to the controller that pressed the D-pad, not one resting a thumb on it (#39); HBCS `usb_drives` stays inside its buffer when the reply is cut (#49); sdk/README.md lists sdk/kbd (#46); HBC's Mii plays an animation asked for (or the playground's carry and landing) on across the avatar's hourly clock restart, where it stood at its first frame; the avatar's timing runs on the PC (`tests/host/test_avatar.py`); sdk/mii's Wii drawing runs on the PC against a GX that records what it sends (`tests/host/miigx_host`): a behaviour test in place of the source-text check that the head's display lists leave TEV stage 1's order as the app set it; mii 2.1.0 (the Wii Menu's daily Mii exchange: the Mii it would send and its once-a-day date, `mii_exchange_*`, refused while mingling is off; hidden Miis at random by sex or by age, `mii_hidden_pick`; `mii_db_format`, a new database isolated as the Menu makes one, and `mii_db_isolated` 1 with no database, as RFL; `mii_letter_face`, a Mii as the Menu puts it on a letter); sdk/kbd's header has `KBD_VERSION` (0.5.0) and the kbd, kbdui and lytgx READMEs a Version line, checked against sdk/README.md's table (#52); mboard 2.0.0: the play log's console ID comes from the wireless MAC when `cdbwiiid.dat` is missing, as the Wii Menu makes it, so an empty `cdb.vff` gets a play log (#41); a Wii number must pass the Wii Menu's check, so a mistyped one is refused (#42); a title's name fills the play log's two lines of 21 units, as the Wii Menu shows it (#44); a Mii sent to another Wii goes as the Wii Menu sends one, no one's favourite and local-only when Miis do not mingle (#45); API: `mboard_session.name` is two lines, `mboard_play_vff` needs the ID, `mboard_env.isolated`; HBC's `playlog.bin` has a new layout; mboard writes a run of clusters in one IOS call, so a 140 KiB letter makes 101 IOS calls instead of 851 (#43); hbc_agent 1.1.6 (builds on a PC with `-DAGENT_HOST`, no change on the Wii: `agent.c`, `overlay.c` and `sysmenu.c` run against a libogc stub (`tests/host/hbc_agent_host/ogc_test.c`), whose behaviour tests replace the source-text checks and count what a pointer costs the HOME overlay); mboard's Wii half runs on the PC against a folder standing in for the NAND (`tests/host/mboard_host/wii.c`): a post and the play log write what the PC's cores write with one seek per call, the play log's console ID, and a sent Mii's isolation read from the Mii database
- **1.16.6** (2026-12-08): hbc_agent 1.1.5 (DEV > Info names a vWii a Wii U with AHBPROT closed too, by its Wii Menu version); HBC's own HBCS reply that does not fit ends at its last whole member with `"truncated":true`, as the agent's does; mii drawing 2.1.1 (the Mii Channel's timing, read from its program: the 10-frame straight cross-fade, Walk and Run rates by height, the frames it steps, lands and starts effects on (`mii_anim_cues`, each frame's window from `mii_anim_cues_from`), the face blinking about every 5 s and the mouth going as it talks in place of faces by eye; HBC's Mii takes them, walking and running at the rates the channel's code gives a Mii made on its own, for its height, keeping its own smiles, surprise and run smoke); sdk/mii's drawing example and Quick start give `mii_view` the TV's shape (the Wii's 16:9 or 4:3 setting), not the framebuffer's 4:3, so a 16:9 Wii no longer draws the Mii a third too wide (#50)
- **1.16.5** (2026-12-08): small-SDK clean-up: hbc_netlog 2.0.2 (builds as C++ too), usbguard 2.0.0 (a slow error with the drive still in is not a pull; d2x's give-up time decides a mount; `usbguard_can_free` is `usbguard_ahbprot_open`), slotled 1.1.3 (a save outlives `WPAD_Shutdown`; the timer's decisions in a pure `tick()`; no AHBPROT register; `IPL.IDL` only as the 2 bytes the Wii Menu reads), wiispk 1.2.1 (the decoder stays in step after odd blocks and failed sends; the WAV reader refuses what it cannot read), hbc_agent 1.1.4 (a version number in place of `HBC_AGENT_HAS_*`, HBCS `agent_version`; the link line names `-lm`; libogc2's thread priorities in the kept log; HBCS, HBCH and HBCL replies stop at their buffer's end, and a JSON one cut short ends with `"truncated":true`; no monitor before init; a failed `hbc_leave()` resets through STM or HW_RESETS; the first of Reset and Power counts; a 63-character toast shows whole; `hbc_agent_home_fb` refuses the framebuffer on screen; an Exit whose reset fails leaves for HBC; Find says when the speaker does not start; the GameCube, Classic and Nunchuk sticks move the overlay's highlight; the Log page copies the app's output only when it changed; a slot menu's item is pressed by one helper; `mkfont.py` stops when a glyph's value does not fit `ov_glyph`; the cost table says 60 fps holds only without a pointer), mboard 1.0.1 (the play history keeps the Wii Menu's 10 titles, its "other" line and its sent-letter log; a receive box's folder holds all 255 messages; a damaged play history is refused; nicknames stop at 10 units; a folder is read to 1024 entries, so a message behind deleted ones is found; a UTF-8 byte F5-FF starts no character; the quick start compiles), wiifmt 0.2.0 (a damaged BRLYT, MDL0, texture or font can no longer lead a read outside the buffer; a U8 file past 31 folders is never taken for another; CMPR decodes as GX does; "LZ77" with type 0x11 unpacks; `wf_u8_find` in one walk; HBC's Mii body save unpacks Yaz0 with it), mii 2.0.1 and drawing 2.0.1 (`mii_remote_get` skips secret slots unless asked, as RFL does, and `mii_remote_free_slot` takes one when no slot is empty, as the Mii Channel does; a Remote whose set is damaged is never written; a hidden Mii the Wii would refuse is `MII_E_FORMAT`; home IDs, hidden updates and the sex bit as the Wii Menu's RFL; `mii_body_attach` refers to the caller's copy; `mii_draw` sends the app's TEV stage-1 order back; one file reader, `mii_art_read`; `examples/draw`; drawing needs all six files; `miidraw.h` in the order an app calls it; `mii_view` and `mii_pixels_tall` build on a PC, checked against a hand projection and libogc's camera, which the Wii build still calls); each has a README with a quick start, a reference and design notes, and an `examples/minimal` that CI builds; each SDK says what needs AHBPROT and touches no AHBPROT register while it is closed (`MBOARD_E_NO_AHBPROT`; the agent's `hw_reset` status is false on a vWii)
- **1.16.4** (2026-12-08): keyboard SDK clean-up and kbdui_app helper
- **1.16.3** (2026-12-06): HOME > HBC's keyboard item is the keyboard playground; the keyboard test is reachable only from the PC (HBCB k)
- **1.16.2** (2026-12-06): the Wii Menu's software keyboard as libraries (sdk/kbd, sdk/kbdui 0.8 with bases, options and presets, sdk/lytgx, sdk/wiifmt), with the keyboard test and the keyboard playground under HOME > HBC; Exit reaches the System Menu and Priiloader; badges are a theme option and Phosphor is a theme; `hbc.py move` with op H's card hashes
- **1.16.1** (2026-11-10): the Updated badge clears and fades in from the button's top edge; the start-up call log fits; the agent takes its big buffers only when used
- **1.16.0** (2026-11-09): release; a stuck USB drive no longer holds HBC on a black screen (sdk/usbguard)

## 1.15 ([details](docs/history/1.15.md))

- **1.15.21** (2026-11-09): a pulled drive leaves status; a file that is not a DOL is refused instead of crashing HBC
- **1.15.20** (2026-11-09): a stuck USB drive no longer holds HBC on a black screen (sdk/usbguard)
- **1.15.16** (2026-11-05): hbc.py send --no-wait for apps that take over the Wii
- **1.15.15** (2026-11-05): slotled audit fixes; its open questions left to contributors
- **1.15.14** (2026-11-05): slotled works without AHBPROT; Wii Settings agrees with its save
- **1.15.13** (2026-11-05): slotled: a flash no longer leaves the light stuck on
- **1.15.12** (2026-11-05): the keyboard's IOS report buffer has a cache line of its own
- **1.15.11** (2026-11-05): queued agent keys are dropped when HOME closes
- **1.15.10** (2026-11-05): a failed tree delete says how far it got
- **1.15.9** (2026-11-05): a listing name cannot leave the folder get -r writes into
- **1.15.8** (2026-11-05): badge widths on a tiny theme tile are clamped
- **1.15.7** (2026-11-05): a network upload waits for the scan before it is added
- **1.15.6** (2026-11-05): a scan marks every app seen whatever the badge setting
- **1.15.5** (2026-11-05): a badge record goes only after two whole scans miss it
- **1.15.4** (2026-11-05): a table that read as missing is not written over the file
- **1.15.3** (2026-11-05): an accept() network reset closes the listener
- **1.15.2** (2026-11-05): a Restart network keeps its watchdog
- **1.15.1** (2026-11-05): the crash-loop guard ends in the Wii Menu on a real Wii
- **1.15.0** (2026-11-05): release; the crash handler leaves by HBC's own stub and shows more

## 1.14 ([details](docs/history/1.14.md))

- **1.14.33** (2026-11-05): slotled check: a second STM handle opens on a real Wii
- **1.14.32** (2026-11-05): slotled saves Slot illumination on a real Wii
- **1.14.31** (2026-11-04): a network hang leaves HBC running; reloading is a developer setting
- **1.14.30** (2026-11-04): slotled's first check on a real Wii
- **1.14.29** (2026-11-03): SDK READMEs: what each changes on the Wii, licences; slotled's open questions
- **1.14.28** (2026-11-03): sdk/slotled, the disc-slot light; the WiiConnect24 SDK's plan
- **1.14.27** (2026-11-02): the keyboard in HOME and the crash screen's reset, on the Wii
- **1.14.26** (2026-11-02): app badge records are locked, read whole or not written
- **1.14.25** (2026-11-02): HBCU answers only a 16-byte query, never a reply from port 4299
- **1.14.24** (2026-11-02): no rm -r pattern in a device root or apps folder; log never guesses
- **1.14.23** (2026-11-02): the USB keyboard drives HOME; rollover and skipped devices
- **1.14.22** (2026-11-02): the crash screen from the first instruction, and once only
- **1.14.21** (2026-11-02): HBCU discovery answers on a real Wii
- **1.14.20** (2026-11-02): a slow IOS cleanup after a cancelled start is not a hang; no unreachable Reinit
- **1.14.19** (2026-11-02): merge PR 22, recover from network starts and cleanups that IOS never finishes
- **1.14.18** (2026-11-02): hbc.py finds a Wii by itself only for commands that read; --timeout=N
- **1.14.17** (2026-11-02): merge PR 21, find Wiis on the network with a UDP query (HBCU)
- **1.14.16** (2026-11-02): no wildcard rm -r at a device's top; the network thread gets 12 KB
- **1.14.15** (2026-11-02): merge PR 20, delete progress, and trees and patterns in one request
- **1.14.14** (2026-11-02): app badges keep their record in one file per device, as theme-coloured pills
- **1.14.13** (2026-11-02): merge PR 17, app badges for new and updated apps
- **1.14.12** (2026-11-02): a remote that goes away is no longer kept sideways
- **1.14.11** (2026-11-02): merge PR 23, a sideways remote stays sideways through brief upright readings
- **1.14.10** (2026-11-02): the docs say what PR 19 shows; TODO.md for later work
- **1.14.9** (2026-11-02): merge PR 19, the folder for every transfer
- **1.14.8** (2026-11-02): the USB keyboard types, and never holds up an exit
- **1.14.6** (2026-11-02): merge PR 15, a USB keyboard as a Wii Remote
- **1.14.5** (2026-11-02): the stick scrolls from every GameCube port too
- **1.14.4** (2026-11-02): merge PR 13, all four GameCube ports
- **1.14.3** (2026-11-02): the crash screen shows its text again
- **1.14.2** (2026-11-02): the Wii Remote queue wrap returns void, and never leaves a queue at 0
- **1.14.1** (2026-11-02): merge PR 14, a fourth Wii Remote or a Balance Board no longer crashes the channel
- **1.14.0** (2026-11-02): release; sideways remotes, transfers you can follow, packed DOLs again

## 1.13 ([details](docs/history/1.13.md))

- **1.13.16** (2026-11-02): packed DOLs start again: the "sc" handler is back (fixes #12)
- **1.13.15** (2026-11-02): the network tries again by itself after a failed start
- **1.13.14** (2026-11-02): the turn icon sits at the top right, half the size
- **1.13.13** (2026-11-02): an icon shows which way a turning remote is read
- **1.13.12** (2026-11-02): Sideways remote in HOME's Controller settings
- **1.13.11** (2026-11-01): Wii Remote icon drafts, kept for later
- **1.13.10** (2026-11-01): D-pad repeat and Grid edges: Turn page in the app list
- **1.13.9** (2026-11-01): sdk/mboard puts MEM2_PROT back after the play log
- **1.13.8** (2026-11-01): the Wiiload receive dialog names the file
- **1.13.7** (2026-11-01): hbc.py put and sync read each upload back
- **1.13.6** (2026-11-01): a develop branch; pushes run CI on master only
- **1.13.5** (2026-11-01): AGENTS.md: compute numbers with a tool, re-check before acting
- **1.13.4** (2026-11-01): HBCS reports Options, for the progress test on the Wii
- **1.13.3** (2026-11-01): a progress circle for transfers, in Options; a USB keyboard as a Wii Remote
- **1.13.2** (2026-11-01): transfer labels show the app folder; Wii groups, and the manager pins, unpins and regroups; a freeze marker no longer outlives its dispatcher; a fourth Wii Remote or a Balance Board no longer crashes the channel
- **1.13.1** (2026-11-01): Dolphin test runs delete their profiles; read all four GameCube ports
- **1.13.0** (2026-11-01): release; the Mii picker, and HBC built on libogc 3.1.0 again

## 1.12 ([details](docs/history/1.12.md))

- **1.12.9** (2026-10-29): CI builds with libogc 3.1.0, as the bench PC does
- **1.12.8** (2026-10-29): a WAD installer for the bench, and the exit to the System Menu in Dolphin
- **1.12.7** (2026-10-26): Dolphin tests refuse to start while another Dolphin holds port 4299
- **1.12.6** (2026-10-29): the shadow on the floor for every height and build
- **1.12.5** (2026-10-29): Z writes on at the copy, and the effects API's gaps
- **1.12.4** (2026-10-29): a party of Miis, to find how many the Wii can draw
- **1.12.3** (2026-10-29): the audit after the sliver
- **1.12.2** (2026-10-29): the Mii picker and playground, effects, and the whole Mii
- **1.12.1** (2026-10-28): the levels where they look right, and the hair whole
- **1.12.0** (2026-10-27): release; Miis by the hundred, and the SDK's audit

## 1.11 ([details](docs/history/1.11.md))

- **1.11.10** (2026-10-27): levels by likeness, a fourth level, and the hardware doing the drawing
- **1.11.9** (2026-10-27): coarser heads, faces drawn by the GPU, the skin in one colour
- **1.11.8** (2026-10-27): levels of detail from the user's own body, and a crowd walking in and out
- **1.11.7** (2026-10-27): packed parts, shared parts, a pose worked out once
- **1.11.6** (2026-10-27): a Mii keeps only what it draws
- **1.11.5** (2026-10-27): what a Mii costs: crowd tests on the bench Wii, and a Mii made through the SDK
- **1.11.4** (2026-10-27): the avatar out of its wave without a jump
- **1.11.3** (2026-10-27): sdk/mii 2.0 step 1: the Mii Channel body skinned on the GPU, and cross-fades
- **1.11.2** (2026-10-27): the plan for sdk/mii 2.0 (docs/mii-sdk-2.md)
- **1.11.1** (2026-10-27): the Mii's face whole on a real Wii; bump a turn that waits for HBC
- **1.11.0** (2026-10-26): release; the Mii avatar and SDK, the bounded way out, the GX FIFO in MEM1

## 1.10 ([details](docs/history/1.10.md))

- **1.10.26** (2026-10-25): the Mii Channel's own bodies, and HBC's GX FIFO back in MEM1
- **1.10.24** (2026-10-25): the way out never hands a wedged IOS to the stub, and shows itself
- **1.10.22** (2026-10-25): the agent links without f_chmod and refuses a stub it can't run
- **1.10.21** (2026-10-24): Miis drawn (sdk/mii/miidraw) and HBC's avatar
- **1.10.20** (2026-10-24): HOME > HBC > Save Mii faces
- **1.10.19** (2026-10-24): way-out hardware results; Mii rendering research and probe
- **1.10.18** (2026-10-24): the way out, reviewed and fixed
- **1.10.16** (2026-10-24): audit of rename, move and attributes
- **1.10.15** (2026-10-24): every FAT attribute, read and set, as a normal FS shows them
- **1.10.14** (2026-10-24): release; the agent leaves a wedged IOS without a power cycle; rename and move (HBCF op R, hbc.py mv); the way out proven on the bench Wii; STM and refused-launch resets on hardware, BootMii note; wii_way_out.py's TV recorder no longer holds the job's log
- **1.10.13** (2026-10-24): release; sdk/mii audit, robust and easy to use; the monitor shows each Wii as a line, a card and a lane; "used outside the queue" needs two missed probes; Wii cards wrap the job's name and keep their notes at the bottom; a Wii can lack a part; dev lacks a disc drive
- **1.10.12** (2026-10-23): release; sdk/mii proven on a real Wii Remote
- **1.10.11** (2026-10-23): release; sdk/mii, Miis from homebrew
- **1.10.10** (2026-10-23): release; HOME's Test and Calibrate switch a MotionPlus on
- **1.10.9** (2026-10-22): sdk/mboard, posts to the Wii Message Board from homebrew; the Message Board library on the bench Wii, docs/mboard.md; docs/mboard.md: the WiiStation message seen on the bench board; docs/messageboard-messages.md: board record auth, icon, info; sdk/mboard's full message: a Mii, a photo, board data; mboard tests: the full message on the bench, and the Wii number; docs/mboard.md: the full message on the bench Wii's board; sdk/mboard sends to another Wii: mboard_send_msg; nandget and nandput pause WiiConnect24 around /shared2/wc24; HBC's play log is sdk/mboard; the library's docs everywhere; tests/dnscheck: what a Wii's DNS answers, from a fresh start; tests/eulacheck: why User Agreements shows a black screen; mboard_send_msg's text in base64, as the Wii Menu sends it; docs: a WiiLink letter's stationery and board icon, as received; Message Board stationery, five themes, and the address book; stationery themes: a better forest, a spacy night, arcade inside its border; stationery themes: a dark banner for the sender's name, quieter music; sdk/mboard docs audit: one structure, current facts, clearer API; the overlay switches a MotionPlus on for Test and Calibrate
- **1.10.8** (2026-10-18): release; Z+START opens HOME, Reconnect in player order; the bench queue's week of logs, read and acted on; the bench queue drives several Wiis; one firewall range for every bench Wii's network log; README: the older firewall rule's name, when widening it; the three Wiis on the bench queue, two of them pinned-only; devnet.md and netblock_run.py: a queue job's own Wii and log port
- **1.10.7** (2026-10-14): release; the agent leaves the app's MEM2 alone; CI green again
- **1.10.6** (2026-10-13): release; file times and flags, a sync that need not read
- **1.10.5** (2026-10-13): release; sync with big files, the agent's stack figure
- **1.10.4** (2026-10-13): release; Restart network, file errors that say what happened, long names on screen
- **1.10.3** (2026-10-11): release; transfers on screen, volatile interrupt flags; the bench's manage page, named jobs, and data after a freeze
- **1.10.2** (2026-10-09): release; a fault inside the agent's crash hook froze the Wii; bench jobs keep their data, and run in the order received
- **1.10.1** (2026-10-08): release; hbc_agent_stop() and hbc_agent_listen()
- **1.10.0** (2026-10-04): release; a Custom app order, no page cycling, Load by default; the bench queue's first five days of logs, read and acted on; every workstation's queue on the lease server; a queue that looked stuck, waiting for a Wii in the old HBC

## 1.9 ([details](docs/history/1.9.md))

- **1.9.9** (2026-10-04): release; hbc.py answered while Options is open
- **1.9.8** (2026-10-04): release; two USB drives, GPT disks, cached frame reads
- **1.9.7** (2026-10-04): release; the HOME overlay at 60 fps
- **1.9.6** (2026-10-04): release; agent safety tools, DEV > Info's hardware pages, hbc.py hw
- **1.9.5** (2026-10-04): release; popups from the network close themselves
- **1.9.4** (2026-10-01): release; B backs out of every menu; a live monitor for the bench queue; the bench monitor, 4 s a frame down to 0.1 s; the bench monitor checked end to end, a dispatcher crash fixed
- **1.9.3** (2026-10-01): release; the play log test in CI's container
- **1.9.2** (2026-10-01): release; bench jobs in a minimized window
- **1.9.1** (2026-10-01): release; Wiiload uploads named for the play log by their sender; the bench queue's fair turns, no contact during runs, a history
- **1.9.0** (2026-10-01): release; fatal reports, a hang watchdog and a kept log for every agent app

## 1.8 ([details](docs/history/1.8.md))

- **1.8.9** (2026-10-01): release; the Message Board play log, startup timings, the play record off the critical path
- **1.8.8** (2026-09-30): release; the bench queue's dead time between jobs
- **1.8.7** (2026-09-30): release; the bench queue no longer takes an agent app for HBC
- **1.8.6** (2026-09-30): release; one bench Wii for several workstations, on any OS
- **1.8.5** (2026-09-30): release; the libogc2 crash hook on the bench Wii, agent stack scan
- **1.8.4** (2026-09-30): release; the line-ending test in CI's container
- **1.8.3** (2026-09-30): release; crash reports on libogc2 and libogc 1.x, LF line endings
- **1.8.2** (2026-09-30): release; CI off Node.js 20
- **1.8.1** (2026-09-30): release; DEV > Sync clock, Save and Log that say something
- **1.8.0** (2026-09-29): release; wiispk, a WAV player, the pointer after a reset, a LULZ build

## 1.7 ([details](docs/history/1.7.md))

- **1.7.6** (2026-09-29): release; a Wii Remote speaker driver after Nintendo's SDK
- **1.7.5** (2026-09-29): release; pace the speaker at its real rate, a PCM/ADPCM test
- **1.7.4** (2026-09-29): release; the remote's speaker, Find's light chase, a real On glow
- **1.7.3** (2026-09-29): release; keep the Wii Remotes' command queues moving
- **1.7.2** (2026-09-29): release; working Find, a blue bloom, HBC's pointer on 16:9
- **1.7.1** (2026-09-29): release; the Wii Remote pointer and a visible highlight
- **1.7.0** (2026-09-29): release; the agent's overlay as HBC's HOME menu

## 1.6 ([details](docs/history/1.6.md))

- **1.6.2** (2026-09-29): release; fix the crash on a session's first small download
- **1.6.1** (2026-09-29): release; the overlay preview building under GCC
- **1.6.0** (2026-09-29): release; the agent's HOME overlay

## 1.5 ([details](docs/history/1.5.md))

- **1.5.0** (2026-09-29): release; the in-app agent and crash reports

## 1.4 ([details](docs/history/1.4.md))

- **1.4.1** (2026-09-29): release; MEM1 zlib state and the bench queue in git
- **1.4.0** (2026-09-29): release; the review's fixes and optimizations

## 1.3 ([details](docs/history/1.3.md))

- **1.3.6** (2026-09-29): release; the repository cleaned up
- **1.3.5** (2026-09-29): release; retried CI package installs
- **1.3.4** (2026-09-29): release; a rewritten README
- **1.3.3** (2026-09-29): release; the README's hardware status corrected
- **1.3.2** (2026-09-29): release; after the installed WAD passes on the dev Wii
- **1.3.1** (2026-09-29): release; checked banner tool I/O and a title launcher
- **1.3.0** (2026-09-29): release; fast, checksummed developer transfers

## 1.2 ([details](docs/history/1.2.md))

- **1.2.2** (2026-09-29): release; hardware-verified developer networking
- **1.2.0** (2026-09-28): release; developer network requests

## 1.1 ([details](docs/history/1.1.md))

- **1.1.9** (2026-09-28): release; a warning-free build, Python 3 tools and CI
- **1.1.8** (2026-09-28): release; bounds fixes and a portable build
- **1.1.6** (2026-09-27): release; Wii version readback
- **1.1.4** (2026-09-26): retail WAD with current devkitPro and Python 3
