---
name: hbc-build-and-review
description: Build, test, debug, or review this Homebrew Channel project across its Wii runtime, WAD packaging, and host tools. Use for project changes and subsystem audits; use README for one-time contributor setup.
---

# HBC build and review

Read `README.md` for dependencies and `docs/review.md` for the review plan and open items; each release's findings are in `docs/history/`. Trace the affected path from input to output before changing code. Fix the smallest shared cause that explains a confirmed failure. Keep future work separate from verified defects.

## Build checks

From the repository root, use the installed devkitPro toolchain:

```sh
make -C wiipax
make -C channel/channelapp channel
make -C channel PYTHON="$(pwd)/.venv/bin/python"
make -C channel/title PYTHON="$(pwd)/.venv/bin/python" check
tests/host/host_bounds.sh
```

On Windows, run these from the devkitPro MSYS2 shell (`C:/devkitPro/msys2/usr/bin/bash.exe -lc '...'`) and use `.venv/Scripts/python`. Git Bash sets `DEVKITPRO=/opt/devkitpro`, which only exists inside that MSYS2. The tree has no symlinks; keep it that way, because Windows checkouts store them as text files.

Tests sit by where they run: `tests/host/` (run all with `.venv/Scripts/python tests/host/run_parallel.py`, about 35 s, or the slower `-m unittest discover -s tests/host -p 'test_*.py'` CI uses; C harnesses build through `tests/lib/hostcc.py`: one compiler lookup, a cache in `tests/host/.build`, AddressSanitizer with clang's runtime put on PATH), `tests/dolphin/`, `tests/wii/` (bench queue), `tests/apps/` (the DOLs) and `tests/lib/` (shared; a test starts with `sys.path.insert(0, str(root / "tests" / "lib")); import testenv`). Find one in `tests/README.md`; after adding or changing a test's docstring run `python tests/lib/make_index.py`.

The toolchain is devkitPPC r51 (gcc 16.2) with libogc 3.1.0, pinned: 3.2.1 crashes HBC on exit and `fpurelease.h` stops the build on any libogc but 3.1 (CONTRIBUTING.md, Building; libogc2 and 3.2.1 ports are parked on branches, not on develop). The full build needs `requirements.txt` in `.venv`, `msgfmt`, `xxd`, a host C compiler with zlib, and a private 16-byte `~/.wii/common-key`; the banner's sound and pictures are converted in Python (`channel/banner/tools/wav2raw.py`, `png2tpl.py`), with no SoX or libpng. Use `make -C channel clean` when testing a clean build. The retail WAD is `channel/title/channel_retail.wad`. The optional DPKI target needs separate private signing keys.

## Runtime checks

`sdk/mboard` (docs/mboard/README.md) is the Message Board library, and HBC's play log is its `mboard_play_vff()` (`channel/channelapp/Makefile` builds `mboard.c` with `-DMBOARD_NO_OGC`). Check it with `python3 tests/host/test_mboard.py` on the PC, `tests/dolphin/dolphin_mboard.py --restore [--full]` with the real Wii Menu, and on the bench Wii only with queued `tests/wii/wii_mboard.py` steps. Our Wiis' Wii numbers stay in `Documents/wii-backups/wii-numbers.txt`, never in the repo. `python3 tests/dolphin/dolphin_smoke.py [image] [seconds]` boots the DOL in a throwaway Dolphin profile and passes when the guest answers `HBCV` with this release's version. Dolphin binds the guest socket to the host's LAN address, not loopback. The script passes every setting with `-C`, kills only its own process, and greps the log for faults. Every script on `dolphin_smoke.Dolphin` deletes its profile when it exits, pass or fail (`HBC_KEEP_PROFILE=1` keeps it), and deletes profiles a killed run left once they are a day old. Build `tests/apps/netlog_app` first and add `--devnet` to also run status, SD file requests, bad-path rejection, and the network-log round trip against an emulated SD card; see `docs/devnet.md`. Use `tools/hbc.py` (status, run, put, get, ls, rm, mkdir, log) rather than ad hoc sockets for real-Wii work. Pass the retail WAD instead of the DOL to install it into the throwaway NAND; the script then enables cheats (disabling Dolphin's `HBReload`) and requires the installed channel to come back after `netlog_app` exits. On the bench Wii, queue `python tests/wii/wii_devnet.py` (in a bench job the log port defaults to `$WII_BENCH_LOG_PORT`, inside the 4300-4315 range the firewall allows inbound), `python tests/wii/wii_netbench.py`, and for `sdk/hbc_agent` `python tests/wii/wii_agent.py` (it sends this tree's DOL whenever an app returns to an older installed channel). `--agent` runs the same agent checks in Dolphin with MMU emulation on, so the test app's store to `0x10` faults. It boots the retail WAD and refuses a DOL: in a DOL boot HBC keeps Dolphin's `HBReload` hook, so an app's exit never comes back. Drive the agent's HOME overlay with `hbc.py key` and check it with `hbc.py screen` (the agent suite does both); `python3 tests/host/overlay_preview/preview.py` renders every overlay page on the PC from the same `ov_ui.c`/`ov_draw.c`. IOS clears low memory on every title launch; anything that must outlive an app's return to the installed channel goes in MEM2 (`0x91800000`, see `docs/devnet.md`). Dolphin's host sockets hide IOS network quirks (reset on close, misreported non-blocking sends, per-call latency), so treat Dolphin network results as functional only and measure speed on hardware.

Test a new DOL in an isolated Dolphin profile: `tests/dolphin/dolphin_smoke.py`'s `Dolphin` class makes one, passes every setting with `-C` and finds Dolphin through `tools/wii_paths.py`; the manual macOS launch below does the same by hand. Read only the latest boot segment in Dolphin's append-only log. Match guest fault addresses to the ELF from the same build. A link result alone does not show that the menu or loader works.

On macOS, by hand:

```sh
profile="$(mktemp -d /tmp/hbc-dolphin.XXXXXX)"
open -n -a /Applications/Dolphin.app --args -b \
  -e "$(pwd)/channel/channelapp/channelapp-channel.dol" -u "$profile" \
  -C Dolphin.Core.CPUThread=True -C Dolphin.Core.MMU=True \
  -C Dolphin.Core.DSPHLE=True \
  -C Dolphin.Analytics.PermissionAsked=True \
  -C Dolphin.Analytics.Enabled=False \
  -C Dolphin.Interface.UsePanicHandlers=False \
  -C Logger.Options.WriteToFile=True -C Logger.Options.Verbosity=4 \
  -C Logger.Logs.MASTER=True -C Logger.Logs.BOOT=True
```

The append-only log is `$profile/Logs/dolphin.log`; inspect only its latest `Starting core = Wii mode` segment. Launch Dolphin through `open`; direct executable launch caused a Qt/Cocoa startup abort on this Mac. Logs can end at `Setup Wii Memory` even when the guest menu is visible, so confirm the display too. App return to the installed title is what `dolphin_smoke.py --devnet channel/title/channel_retail.wad` checks.

For a WAD boot, use a new profile and pass `channel/title/channel_retail.wad` to `-e` in the same `open` command. Dolphin imports the ticket and title into that profile's `Wii/` NAND. Check the menu visually and test app return separately. For an interactive return test, omit `-b`, add `-C Dolphin.Core.EnableCheats=True` with no cheat codes, and add `-C Dolphin.Interface.ConfirmStop=False`. Dolphin otherwise replaces the HBC stub at `0x80001800` with its own stop-emulation hook. Check the actual stub bytes or PC in the debugger before interpreting an exit result. See `docs/research/return-path.md`.

The bench Wii on this workstation is shared. Queue hardware jobs through `python "$(python tools/wii_paths.py wii_bench)" add --name NAME --cwd DIR -- CMD` and `wait ID` (the workstation's bench shim, which runs the wii-bench checkout it was set up with and holds the shared queue state; never write a path of this PC into a script or doc: `tools/wii_paths.py` names every shared tool, and `python tools/wii_paths.py check` shows this workstation's); the job gets `WII_BENCH_IP` (and `HBC_WII`/`HBC_PORT` for `hbc.py`) and must leave the Wii in HBC. The queue has three Wiis: `devwii` (192.168.8.213, takes any job), and the production consoles `lrwii` (192.168.8.243) and `prod` (192.168.8.200), which take only jobs added with `--wii lrwii` or `--wii prod`, and only when Monty asks for that console. The group `dev` is `devwii` and `lrwii`, so `--wii dev` runs two jobs at once, but use `--wii devwii` for anything that writes NAND, boot files or a cIOS, or needs a disc; leave `--log-port` out (hbc.py defaults to `$WII_BENCH_LOG_PORT` in a job), and have a job's own listener read that variable rather than a fixed 4300. Other workstations (Windows, Linux, macOS) share it through the lease server on the homeserver; set one up with `wiibench.py setup --server URL` (see wii-bench's `bench/README.md`). Jobs run in the order received across every workstation, and jobs received one after the other stack up in one turn, so queue as many runs as you like without waiting on each. Every job has its own run folder (`$WII_BENCH_OUT`): write there, or name data the job leaves elsewhere with `add --collect sd:/PATH` or `--collect LOCALDIR`, which copies it after the job and before the next one can overwrite it. Fetch it whenever with `wiibench.py runs --mine` and `results ID --to DIR` (archived runs too). Always give `add` a `--name` you will recognize. `cancel ID`, `cancel --agent A`, `cancel --all` and `stop ID` work on any workstation's jobs (the monitor's page 5 too); a cancelled job's `wait` says so. When a job freezes the Wii, the queue keeps the Wii until someone resets it and then saves the job's data first: stream logs to the PC or flush them to SD, since a power cut loses everything else. Give a job over 30 min its own `--timeout`. The queue never contacts the Wii during a run: don't poll HBC from outside a job either (`status` during a run reports who has the Wii without probing). `wiibench.py report [--hours N]` reads the lease server's history (every workstation's turns, waits and jobs) before re-deriving it from logs. wii-bench's `bash bench/monitor.sh` (or `--once --page=errors`) shows the queue and every problem live, without touching the Wii. Probe HBC only with a request that sends data (`HBCV` or `PING` + 12 bytes); bare connect-and-close probes fill its listen backlog.

For a real Wii check, send the DOL through the existing Homebrew Channel with Wiiload, then launch a known DOL such as Wii64 through the new menu. Keep an installable WAD off the real Wii until installation is an explicit test objective.

To confirm the running DOL version before launching another app (in a bench job `HBC_WII` is set for you; otherwise `export HBC_WII=<the Wii's IP>`):

```sh
python3 tools/hbc.py send channel/channelapp/channelapp-channel.dol
python3 tools/hbc.py wait
```

`wait` polls port 4299 with a read-only `HBCV` query until HBC answers and prints its version; compare it with `CHANNEL_BUILD_STR` in `channel/channelapp/build_tag.h` (the release plus `+N.gHASH` between releases). Sending HBC's own DOL can time out on the send and still load, so trust `wait`, not the send's exit code.

## Packaging and release checks

For WAD changes, parse the ticket and TMD and verify both content sizes and decrypted SHA-1 hashes. Do not print, copy into the repo, or stage keys. Before a commit, inspect staged names; before a push, bump both version fields named in `AGENTS.md` once. State whether validation covers a DOL boot, a WAD build, or an installed channel.

A release attaches the default theme pack beside the WADs: `python tools/make_theme_pack.py` writes `channel/channelapp/dist/hbc-reborn-X.Y.Z-default-theme.zip` (CI builds it too). A theme change (`theme.c`'s `theme_data` or `theme_init`, `xml.c`'s theme parsing) updates `docs/themes.md` and the pack's `theme.xml` in `tools/make_theme_pack.py` in the same commit; `tests/host/test_theme_pack.py` fails until they agree, and `tests/dolphin/dolphin_app_badges.py` checks the badge styles and the pack on HBC itself.
