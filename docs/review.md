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
shutdown. Either turn that into a full keyboard SDK in `sdk/` (like
`sdk/mboard`: key events with modifiers, repeat and layouts, a host-tested
core), or send libogc a fix PR that makes libwiikeyboard as robust. Then HBC
and other apps can use it.

### A card pulled while an app's dialog is open

`app_entry_scan` takes `AE_ACT_REMOVE` and `AE_ACT_ADD` only while the app list
is the view. If the SD card is pulled with an app's details open, the removal
waits. When the card comes back, `app_entry_load_all` frees the entries on the
scan thread, while the dialog may still hold one. Found while reading the code
for the replug tests (1.15.21); not seen on a Wii. Test: pull the SD card with
an app's details open, plug it back in, then close the details.
`tests/wii/wii_replug.py` starts on the app list, so it does not cover this.

### More keyboard keys

The keyboard works but needs a lot more bindings to feel right (Monty,
2026-11-02). The HOME menu inside apps does not read it yet.

### Signed updates: what is still open

From 1.15.22 ([docs/history/1.15.md](history/1.15.md), "1.15.22").
The `signed-updates` branch is not merged into develop yet: the first two items
block the merge.

- **Ok in Options during the update check restarts HBC (blocks the merge).**
  While the start-up update check runs (about the first 30 s in Dolphin),
  confirming Options makes HBC take a normal exit; the Dolphin log shows
  `/dev/es` opened, an IOS reload and "Re-launching title 000100014f484243",
  and the agent reports no crash. The new settings are lost because
  settings.xml is never written. `dolphin_options_edges`, `dolphin_meta` and
  `dolphin_transfer_progress` fail on the branch and pass on develop's 1.15.21.
  They pass with the update check off, or with Options used only after
  45 s. Not found yet: which exit path runs (main.c's reset and power
  callbacks, the net-hang reload, HOME choices, `update_execute`, launches).
  Next: log the exit reason to a status field; compare update.c's worker with
  `app_entry_set_device()`'s rescan (both take MEM2 blobs). **Trigger:** before
  the merge; then rerun the three Dolphin tests.
- **The attended Wii job has not run (blocks the merge).**
  `tests/wii/wii_signed_updates.py` installs the branch's HBC as OHBC on the
  dev Wii, checks the update check, Mii faces, the play log and MEM2_PROT,
  runs `tests/wii/wii_wiiupdate.py --install`, and always reinstalls the HBC
  that was there (its WAD must be at `sd:/wad/hbc-reborn-X.Y.Z-OHBC.wad`).
  It writes NAND, so Monty must be at the dev Wii. **Trigger:** after the fix
  above; queue it with `--wii dev`.
- **The merge needs develop again.** The branch is based on 1.15.21; develop
  has moved to 1.16.x. Merge develop in, rerun the host tests and
  `tools/check_secrets.py --range develop..HEAD`, and set the next version in
  the last commit before the push.
- **SDGecko A/B labels lose their letter** at the 0.7 scale of the one-row
  device buttons in Options (dialogs.c, `DLG_DEV_SCALE`).

- **More IOS builds for the signature-check patch.** sigscan.c's table has IOS
  58 v6175 only (the dev Wii). On any other IOS build the update install
  refuses ("IOS can not be patched: ... not a checked IOS build").
  **Trigger:** before the first signed release, run
  `tests/wii/wii_sigscan_probe.py` (read-only) on lrwii and prod, with Monty's
  OK for those consoles, and add each new build's line after its install test.
- **The first real signed release** is the end-to-end test that no bench job
  can do: the channel finds it on GitHub, downloads, verifies, installs and
  restarts. **Trigger:** the first release made with `tools/release_sign.py`.
  Install the previous release on the dev Wii first, then let it update
  (docs/releasing.md, after step 8).
- **The release key has no passphrase yet** if it was made before 1.15.22:
  `tools/wadsign.py encrypt "$KEY"` once; release_sign.py refuses it otherwise.
- **check_secrets.py and text key files.** A PEM or a C header in `keys/` is
  searched for by 16-byte windows that include its boilerplate (the PEM
  header line, the header's first `#define`), so it flags mbedTLS's sources
  and every file that names the public key's macro. A PEM's base64 body is what to
  search for. **Trigger:** the next time someone keeps a test key in `keys/`.

### At the next minor release (1.16.0)

- Delete the forwarding headers `sdk/hbc_agent.h` and `sdk/hbc_netlog.h`
  (the real ones are in `sdk/hbc_agent/` and `sdk/hbc_netlog/` since November
  2026). First check that no project on the bench still includes them: build
  each one and look for the forwarders' `#pragma message` note.

### Data to collect

Measurements a doc quotes that are out of date. Each needs a run, not a guess.

- **The agent's cost.** "What it costs" in
  [sdk/hbc_agent/README.md](../sdk/hbc_agent/README.md#what-it-costs) was
  measured on HBC 1.7.1. The HOME overlay has gained pages and features since.
  Re-run `tests/wii/agent_cost.py` on the bench Wii (queued) and in the build, and
  update the README's figures and the 1.8 MB overlay figure for
  `hbc_agent_home()` against `hbc_agent_home_fb()`.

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
   Current validation is on Intel macOS and Windows 11 with devkitPPC r50-1 and libogc 3.1.0.

## Findings by release

| Version | Sections | Range |
| --- | --- | --- |
| [1.15](history/1.15.md) | 13 | 1.15.0 to 1.15.12 |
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
