# wii-bench kit feedback: the hbc-reborn pilot (2026-11-10)

Kit checkout: C:/projects/wii-bench at 33cdedb. Project: hbc-reborn worktree `kit-pilot`.
Each entry: what I tried, what the docs said, what happened, time it cost, proposed fix.
Severity: **wrong** (docs or tool give a false answer), **unclear** (needed a guess or the
source), **awkward** (works, costs time).

## 1. `adopt.py --check` calls an old kit copy "changed in the project" (wrong)

- Tried: `adopt.py --check .` on hbc-reborn, which adopted the kit on 2026-11-09.
- Docs (adopting.md, "Keeping in step"): `differs` says "whether the project has an older kit
  version (update it) or its own change (compare it, and bring a generic change back)".
- Happened: `tools/wii_run.py`, `tools/wiikit/steps.py` and `tools/wiikit/wii_steps.py` were
  reported "changed in the project: compare, and bring a generic change back to the kit". The
  diffs show they were plain older kit versions: the project copy lacks the kit's newer code
  (`export_record`, `_attach_job`, `crash_report`, `run.path`); nothing in them is the project's.
  The other 14 wiikit files were correctly reported "the kit's version of 2026-11-09: update it".
  Likely cause: the check knows only some historic hashes per file.
- Cost: 10 min of diffing three files to rule out a real project change.
- Fix: record a hash of every released version of each shared file (a manifest written at each
  kit commit, or `git log` of the template path), and say "older kit version (of DATE)" when the
  project's hash is any of them. When unknown, say "differs from every kit version I know" rather
  than asserting a project change.

## 2. `adopt.py . --dry-run` would add duplicates of files the project keeps elsewhere (wrong)

- Tried: `adopt.py . --dry-run` (step 1 of adopting.md).
- Docs: "`adopt.py` does not copy a kit tool the project already has under another folder"; and
  `--check` "finds a copy kept in another folder by name".
- Happened: the dry run says `would copy tests/test_line_endings.py` and
  `tests/test_workstation_paths.py`, though the project has both in `tests/host/` (and `--check`
  finds them there). It also would copy `REVIEW.md` (the project has `docs/review.md`) and a skill
  named `.agents/skills/hbc-reborn-wt-kit-build-and-test/` - named after the worktree folder,
  not the project (the project already has `.agents/skills/hbc-build-and-review/`).
- Cost: 5 min; I copied nothing from the dry run's list by hand instead of running it.
- Fix: apply the same by-name lookup in copy mode as in `--check`; derive the default `--name`
  from the git remote or the main worktree's folder (`git rev-parse --git-common-dir`), not the
  checkout folder; skip a `.tmpl` whose role the project fills with another file (detect an
  existing skill folder, `docs/review.md`).

## 3. `--check`'s "missing" list mixes tools a project needs with optional ones (unclear)

- Happened: after the refresh, `--check` still lists `tools/dolphin_run.py`, `dolphin_nand.py`,
  `audio_compare.py`, `image_compare.py`, `wii_paths.sh`, `tests/host/hostcheck.h` and `CLAUDE.md`
  as `missing` and exits 1. None is imported by `wii_run.py` or `wiikit/` (checked with grep).
  hbc-reborn has its own Dolphin harness (`tests/lib/`, `tests/dolphin/`) and host checks.
- The task's "done" condition is "`--check` clean except files the project deliberately
  changed", but there is no way to tell the check that a project chose not to take a file.
- Fix: a per-project opt-out list (for example `.wii-kit.json` `{"skip": ["tools/dolphin_run.py"]}`)
  that `--check` reports as `skipped (project choice)` without exit 1; and mark in the output
  which missing files the instruments depend on (the `DEPENDS` table) versus optional tools.

## 4. adopting.md says `--on`, other instructions say `--target` (awkward)

- `wii_run.py run ... --target dolphin` (the wording in my task brief) fails with argparse's
  "the following arguments are required: --on". Docs consistently say `--on`, so the brief was
  wrong, but `--target` is the word every doc uses for the thing (`targets=(...)`, "a target").
- Fix: accept `--target` as an alias of `--on`.

## 5. A project step silently replaces a kit step of the same name (wrong)

- Happened: hbc-reborn's `tests/scenarios/plugins/hbc_agent.py` (written in the 2026-11-09 pilot)
  defines `agent_status` and `agent_exit`. The refreshed kit now has its own in
  `wiikit/agent_steps.py`. `wii_run.py steps tests/scenarios` lists the project's version (no
  `needs agent`), with no warning; `wii_run.py steps` without a path lists the kit's. So the same
  scenario name means different code depending on the import order.
- Docs: instruments.md says an unknown `needs=` name "is refused when the step is registered", but
  says nothing about a name that is already taken.
- Cost: 10 min to notice; it would have cost much more on hardware (the kit's version has the
  `agent` feature, so it would SKIP where the project's would FAIL).
- Fix: refuse (or at least warn on) a second registration of a step name, unless the plugin
  passes `@step(replace=True)`; list replaced kit steps in `wii_run.py steps` output.

## 6. Two different `sys.path` headers for a plugin test (unclear)

- adopting.md step 1b: `sys.path[:0] = [str(HERE / "scenarios"), ...]` and
  `from plugins import my_steps`.
- examples/plugins/test_fps_plugin.py's docstring: `sys.path[:0] = [str(HERE / "scenarios" /
  "plugins"), ...]` (then `import fps_plugin`).
- Both work, but a reader copying "the" header has to choose. Fix: one header in both places;
  adopting.md's form (with `from plugins import ...`) matches what scenario files do.

## 7. Build of test apps: the kit's docs assume `make` works in the shell (awkward, project side)

- Not a kit bug, recorded for the adoption doc: on Windows, Git Bash sets
  `DEVKITPRO=/opt/devkitpro`, which exists only inside devkitPro's MSYS2, so `make` in the agent
  app failed ("Set DEVKITPPC in your environment"). The kit's adopting.md step 1b says "point
  `BUILD` at the project's .dol" but nothing about building on Windows.
- Fix: one line in adopting.md 1b: on Windows build through `C:/devkitPro/msys2/usr/bin/bash.exe -lc`
  or `wii_paths.devkitpro()`.

## 8. "A step name registered twice takes the later one" is written only in instruments-agent.md (unclear)

- Follow-up to 5. The rule is real and documented, but in instruments-agent.md ("A project's own
  copy of these steps ... can go"), which is not among the pages adopting.md or instruments.md
  sends a plugin author to. instruments.md's "Add a step" is where it is needed.
- Fix: move the sentence to instruments.md "Add a step"; better, warn at registration (entry 5).

## 9. `Fake` cannot stand in for the agent, guest memory or HBC's crash report (missing recipe)

- Tried: Fake tests for steps with `needs=("agent",)`, `("peek",)` and `("crash",)`.
- Docs: "A plugin is tested ... on the scripted Fake target" and `run_fake(fn, lines=[...])`. The
  module's help adds a `features` option. Nothing says how a step that calls
  `run.target.agent_link()`, `run.target.peek()` or `run.crash_report()` is tested: Fake has none
  of those methods, so `features=["agent"]` alone gives NotSupported from the base class.
- Did: `mock.patch.multiple(testing.Fake, agent_link=..., peek=..., fetch_crash=...)` plus
  `features=[...]` (tests/host/test_scenario_plugins.py). Works, but I had to read
  `registry.Target` to learn the method names (`agent_link`, `fetch_crash`) and what
  `agent_link()` returns.
- Cost: 25 min.
- Fix: Fake options for each feature: `agent=FakeAgent(status={...}, replies={b"HBCN": b""})`,
  `memory={addr: bytes}`, `crash={...}`, `screens={"name.png": PIL image}`; and a paragraph in
  instruments.md with one example for a feature step.

## 10. `AgentLink` (what `run.target.agent_link()` returns) is not documented (unclear)

- instruments-agent.md documents the steps, not the object a plugin step gets. The class
  (`wiikit/agent_steps.py`) has `host`, `port`, `status`, `request`, `exit_app`, `lastlog`. Two
  things a plugin needs are missing: HBCV (version; "an app's agent or HBC itself") and a wait for
  HBC. hbc-reborn's plugin therefore calls its own `tools/hbc.py` with `link.host`/`link.port`,
  which bypasses the Dolphin listener guard (`guard`) that `AgentLink._do` applies.
- Fix: document AgentLink in instruments-agent.md; add `version()` and a public `call(fn_name,
  *args)` that applies the guard, so a plugin never touches `lib.PORT`.

## 11. No documented way for a step to wait without adding nested `wait` steps (unclear)

- A plugin step that polls (wait for the agent, for HBC) needs to sleep while still noticing
  faults. `run.wait(s)` works but records one nested `wait` step per loop turn in run.json;
  `run.idle` (what the kit's own steps use) is not in the Session table, so it is internal.
- Did: `run.poll(); time.sleep(0.5)`.
- Fix: list `run.idle(seconds)` in the Session table, or a `run.until(fn, within, every)` helper
  that polls and raises StepFailed with the last value.

## 12. `symbols(elf)` has no sizes (awkward)

- hbc-reborn's crash check needs "is pc inside function X". `symbols()` returns `{name: address}`
  only, so the plugin takes the next symbol's address as the end. The ELF has `st_size`.
- Fix: `symbols(elf, sizes=True)` -> `{name: (addr, size)}`, or a `function_at(elf, addr)` helper.

## 13. Does `run.send` count as the scenario's one boot? (unclear)

- instruments-metrics.md: "One boot per scenario: a second `run.boot` is refused". The
  launch-stress port sends the same app 25 times with `run.send`. Nothing says whether `send`
  is limited too, and on Dolphin `send` "maps to boot", so the same scenario would be refused
  there on its second send.
- Fix: say it in the one-boot paragraph (send is not limited on the Wii; on Dolphin the second
  send is refused like a boot).

## 14. `list` and `run` say nothing about scenarios left out (awkward)

- `wii_run.py run tests/scenarios --on dolphin` ran 2 of 6 scenarios and said nothing about the
  4 Wii-only ones; `list` does not show `crashes=True`. A reader of the output cannot tell
  "skipped because Wii-only" from "not found".
- Fix: one line `not for dolphin: a, b, c`; a `crashes` column in `list`.

## 15. The plugin test header assumes the test is directly in `tests/` (awkward)

- adopting.md's header uses `HERE / "scenarios"` and `HERE.parent / "tools"` with HERE =
  `tests/`. hbc-reborn's host tests live in `tests/host/` (one folder per layer), so the paths
  become `HERE.parent / "scenarios"` and `HERE.parents[1] / "tools"`. Also, hbc-reborn's own
  layout check (`tests/host/test_tests_index.py`) failed after the 2026-11-09 adoption because
  `tests/scenarios/` was a new, unlisted layer.
- Fix: write the header relative to the project root (`ROOT = Path(__file__).resolve().parents[N]`
  with a note), and say in adopting.md that `tests/scenarios/` may need registering in a
  project's own test index.

## 16. `llm_review.py` on an adopting branch reviews the kit's own code (awkward)

- Tried: `llm_review.py --repo . develop..kit-pilot` (task step 7).
- Happened: 12 chunks, 17 findings (4 blocking). 10 of the 12 chunks were the copied kit
  (`tools/wiikit/*`, `wii_run.py`, `wii_paths.py`), so most findings are about kit code, which a
  project should not change. Of the 4 blocking: 1 real (hbc-reborn plugin: `reload.split("net",
  1)[1]` raised IndexError on a reload line without statuses - fixed, d423312), 3 false:
  - `wii_run.py:131` "`::` path broken": `abspath` is applied to the file part only; correct.
  - `dolphin.py:708` "rmtree follows the shader junction": `_unlink_dir` removes junctions
    (`_is_junction` or `os.rmdir`) before the rmtree; false.
  - `gdbstub.py:93` "buffer wiped loses a partial packet": the buffer is cleared only when it
    holds no `$`, so no packet start can be lost; false.
  Suggested-level: `symbols.py:51` loop range is right for a 16-byte entry (false).
- Cost: 15 min to verify the four against the code.
- Fix: `llm_review.py --exclude-kit` (or default): skip paths whose content equals a kit
  template file; and `adopt.py` should add `.llm/reviews/` to the project's `.gitignore`, as it
  does `.runs/` (llm.md asks for it; hbc-reborn had not).

## 17. A ported scenario's verdict cannot be compared when the old test crashes on purpose (process)

- `tests/wii/wii_agent.py` crashes an app on purpose (its crash report checks) and its overlay
  check saves a screenshot to `sd:/screenshots`. Under the "no deliberate crash on hardware" rule
  it cannot run on a real Wii, so `agent_overlay_save`'s hardware verdict has no old run to be
  compared with. The kit's docs have no recipe for "the same verdict" across old and new tests.
- Fix (docs): a short "Porting an old test" section: run the old test and the scenario in the same
  queue window; when the old one cannot run under the hardware rules, split out the part that can
  (a mode argument) before porting.

## 18. Crash scenarios need one build per mode, because Dolphin has no argv (awkward)

- hbc-reborn's agent_app picks its mode from argv; in Dolphin each crash mode needs its own
  `make MODE=x` build (`agent_app-assert.dol` ...). instruments.md's convention 6 says "read the
  same switches from a file on the SD card", but `run.sd` puts files on Dolphin's card only,
  and then the app must read them before anything else.
- Fix: none needed in the kit, but a sentence in instruments.md: "for a crash scenario, a build
  per mode is simpler than an SD switch file".

## 19. `run.send` always waits for the upload's outcome: a fast-exiting app FAILs on HBC 1.16.0 (wrong for this use)

- Tried: launch_stress, a port of tests/wii/wii_launch_stress.py, which sends agent_app `exit`
  25 times. Real run 20261110-143006-launch_stress-wii (devwii, HBC 1.16.0): FAIL on the first
  send, "HBC gave no result for the upload within 60 s".
- Docs (instruments-agent.md): `run.send` "uploads and launches through `hbc.py send`". Nothing
  about the outcome wait or `--no-wait`.
- Happened: `hbc.py send` waits up to 60 s for the upload's outcome (`hbc.upload_outcome`). An app
  that quits at once brings HBC back with its upload counter at 0; only HBC 1.16.1's `uptime_ms`
  lets hbc.py see that, so on 1.16.0 the wait runs out. The old test calls the library
  `hbc.send`, which does not wait, so it passes on the same Wii.
- Did: the scenario sends `stay 2` (the agent answers, so the outcome is "launched" at once).
- Cost: 15 min.
- Fix: `run.send(image, args, wait=True)`; `wait=False` passes `--no-wait` and records the outcome
  as unknown; document the 60 s wait and the HBC version caveat.

## 20. A `FILE::NAME` job runs every scenario of FILE (wrong)

- Tried: `wii_run.py run tests/scenarios/agent.py::agent_mem2 ... tests/scenarios/launch.py --on
  wii`. Before that job ran, I added a second scenario (overlay_after_return) to launch.py.
- Happened: the queued job ran launch.py's new scenario too (record 20261110-143107-
  overlay_after_return-wii), though the job's name lists only the three I asked for. The job runs
  `wii_run.py run <paths>` against the checkout as it is when the job starts, not when it was
  queued. Not wrong for a whole-file path, but surprising: the queued job's name and the work done
  differ, and an edit between queueing and running changes what runs on hardware.
- Fix: resolve the scenario list at queue time and pass explicit `FILE::NAME`s to the job; or copy
  the scenario files into the job folder (the DOL is already copied into the record).

## 21. instruments-agent.md's HBCN example sends the port where the agent does not read it (wrong; cost the most time)

- Tried: `run.agent_request(b"HBCN", struct.pack(">H", 4406))`, as instruments-agent.md shows
  ("Example, set the log target to this PC's port 4300 ...").
- Docs: "`code` is the request word ... padded with NULs to hbc.py's 16-byte header, then
  `payload`."
- Happened: the agent answered OK and its log target stayed `None` (record
  20261110-151606-agent_mem2-wii, note "the agent's log target: None"). HBCN's port belongs
  inside the 16-byte header, right after the word (`hbc.request(wii, b"HBCN" + port)` in hbc.py
  and every old test). The kit pads the word to 16 bytes first, so the port sits at offset 16 and
  the agent reads offset 4 as port 0: a clear. agent_mem2 failed on both dev Wiis (devwii HBC
  1.16.0 and lrwii 1.15.15) while tests/wii/wii_agent_mem2.py passed on both; I swapped the
  Wiis between the two before suspecting the kit (2 extra queue rounds).
- Did: `run.agent_request(b"HBCN" + struct.pack(">H", port))` (code may be 1-16 bytes).
- Cost: about 1 h 15 min of wall time (queue waits), 30 min of work.
- Fix: correct the example; better, say per request where its arguments go (HBCN, HBCK... put
  theirs in the header) or give `agent_request` a `header=` argument; and a kit test that checks
  the bytes an HBCN example puts on the wire against hbc.py's own `request`.

## 22. Records of the same scenario from two Wiis cannot be told apart in `runs` (awkward)

- `wii_run.py runs` lists `...-agent_mem2-wii` for runs on devwii and lrwii alike; the Wii's name
  is only inside run.json (`target.wii`, an IP). Comparing "old test on lrwii, scenario on devwii"
  needed `show` on each.
- Fix: the Wii's name in the folder name (`-wii-devwii`) or a column in `runs`.

## 23. The kit changed under the pilot, and `run.report`'s SD delete is not marked (process / unclear)

- wii-bench e97d143 ("writes= marks") landed at 14:35, mid-pilot; `adopt.py --check` showed 8
  files behind again an hour after the refresh. Not a bug, but a pilot (or any adopting project)
  needs to know which kit commit it was checked against. Fix: `adopt.py` writes the kit commit it
  copied from into a small file (`tools/wiikit/KIT_VERSION`), and `--check` prints "kit moved:
  e97d143 (writes= marks)" with the commits' titles.
- instruments.md says "The kit's `run.sd` and `run.restore_originals` are marked `sd`".
  `run.report` deletes the old report on the SD card (instruments-wii.md, "The SD write") but is
  not listed as marked, so a project with `refuse_writes("sd")` would still let it delete. Either
  mark `report` `sd`, or say why it is exempt.

## Summary of cost

About 2 h of the session went to kit friction: 21 (HBCN framing, with the Wii swap) and 19
(send's outcome wait) cost the most because each needed a queued hardware run to see; 1-3 and 9-11
cost reading time. Steps that worked as documented first time: the Dolphin target (all 5 Dolphin
scenarios, gdb peek, `symbols`), `run.report`, `run.collect`, `region_luma`, queue integration
(records copied into the job, job info attached), the Fake target for plain steps.

# Round 2: wii-bench 915e87c ("Kit fixes from the hbc-reborn pilot's feedback"), checked 2026-11-10

Verified, each in hbc-reborn's own use:

| Fix | How it was checked | Result |
| --- | --- | --- |
| HBCN header (21) | plugin sends `agent_request(b"HBCN" + port)`; agent_mem2 and agent_mem2_libogc2 on lrwii (job 03cae5) | PASS |
| duplicate step refused (5, 8) | host test: a second `agent_status` raises ValueError; `replace=True` sets `.replaced` | works |
| `run_fake(methods=)` (9) | all 31 plugin tests moved off `mock.patch`; no kit patching left | works |
| `AgentLink.version()` (10) | wait_agent/hbc_back use it; Fake tests and every hardware run | works |
| `run.idle` documented (11) | the plugin's poll loops | works |
| `symbols(sizes=True)` (12) | crash_block's pc-in-function check; agent_crash_block PASS in Dolphin | works |
| `send(wait=False)` (19) | launch_stress sends `exit` again, as the old test; 12 rounds, then the known 4299 reset | works |
| second send on Dolphin (13) | probe: FAIL "run.send on Dolphin is a boot, and a scenario boots once" | works |
| `list [crashes]`, "not for dolphin: ..." (14) | `list` and `run --on dolphin` | works |
| FILE::NAME fixed at queue time (20) | the queued command lists 11 explicit FILE::NAMEs | works |
| `refuse_writes` | a `writes=("nand",)` probe: ERROR "writes nand, which this project refuses on wii", nothing queued | works |
| `report` marked sd (23) | agent_stop_report record: `writes ['sd']`, no `undeclared_writes` | works |
| `--check` "not taken" (3), unknown version wording (1) | `--check` exits 0 with only the 6 deliberate project files listed | works |
| llm_review skips kit files (16) | 26 kit files skipped, 2 chunks, 2 findings (both false, suggested-level) | works |

Still open, or new:

## R1. No KIT_VERSION for a project adopted before it existed (unclear)

- `adopt.py . --only 'tools/wiikit/*'` on hbc-reborn wrote no `KIT_VERSION`: it is written only when
  the run copies a wiikit file, and every file existed. The docs give no way to create it for an
  existing adoption, and say it is "never overwritten", so after a by-hand refresh it names the
  older first copy and `--check` would list kit commits the project already has.
- Did: wrote `tools/wiikit/KIT_VERSION` by hand (`kit: <sha>` / `date: <date>`, format read from
  `adopt.py`'s `read_kit_version`).
- Fix: `adopt.py --refresh` (or `--update`) that copies the files `--check` says to update and
  rewrites KIT_VERSION; document the format.

## R2. `adopt.py --only` prints `added` for files it did not add (wrong)

- `adopt.py . --only 'tools/wiikit/*'` printed `added tools/wii_paths.py (needed by ...)` and the
  same for wii_targets.py; both existed and were not touched (`git status` clean). Say `needed by
  ..., already there` instead.

## R3. Dry run still offers REVIEW.md and a second skill (part of 2)

- The skill is now named after the project (`hbc-reborn-build-and-test`), but hbc-reborn already
  has `.agents/skills/hbc-build-and-review/` and `docs/review.md`; the dry run would add both
  again. The "Next" lines also say `python -m unittest tests/test_line_endings.py`; this project's
  copy is `tests/host/test_line_endings.py` (adopt finds it there for copying, not for the hint).

## R4. AgentLink has no general call, yet "a plugin never touches PORT" (part of 10)

- instruments-agent.md now says a plugin never sets the hbc library's `PORT`. hbc-reborn's
  `list_dir` and `remote_mtime` steps need `hbc.list_dir` and `hbc.stat_remote`, which AgentLink
  has no member for, so they still set `PORT` themselves (and skip the Dolphin guard). Fix:
  `AgentLink.call(fn_name, *args)` through the same guard.

## R5. `runs` shows the Wii's address, not its name (part of 22)

- `wii_run.py runs` now has a column, but it holds `192.168.8.243`, not `lrwii`. The queue knows the
  name (`$WII_BENCH_NAME` or the job record); show it.

## R6. `refused_writes(media, target)` is undocumented (minor)

- A project test that its policy is in force needs to ask the registry; `refused_writes` exists
  and works but is not in the docs. Fix: one line under "Mark what changes the console".

## R7. A pilot change of the project broke its libogc2 build (process, project side)

- Commit cb651fe (2026-11-09 pilot) added `SYS_STDIO_Report(true)` to agent_app, following
  instruments.md convention 1. libogc2 and libogc 1.8.23 have no such call, so `make OGC=libogc2`
  failed to link until it was guarded with `#if _V_MAJOR_ >= 3` (aafaf99). Fix (docs): say in
  convention 1 that the call is libogc 3 only, with the guard.

# Converting the rest of hbc-reborn (survey of every test and tool, 2026-11-10)

## What to convert, and what each needs

| Group | Files | Verdict | Blocked by |
| --- | --- | --- | --- |
| HBC's own UI on a Wii | wii_app_badges, wii_upload_popups, wii_transfer_progress, wii_receive_caption, wii_app_list, wii_devnet, wii_info, wii_overlay_speed, wii_net_restart, wii_avatar(_anims), wii_mii_picker, wii_mii_playground, wii_mii_faces | convert | K1, K2, K3, K5 (stills/video), P1 |
| HBC's UI in Dolphin | dolphin_smoke, dolphin_meta, dolphin_app_badges, dolphin_options_edges, dolphin_transfer_progress, dolphin_exit_menu, dolphin_way_out, dolphin_mii, dolphin_mii_picker, dolphin_mii_playground | convert | K1, K3, K4, K6 |
| File requests | wii_file_errors, wii_file_meta, wii_put_readback, wii_usb2 | convert | K3 (and K7 for usb2: a drive as a precondition) |
| Report apps | wii_dns, wii_eulacheck, dolphin_slotled, dolphin_usbguard, wii_slotled `check` | convert | the apps must write a RESULT line; K6 for the Dolphin ones |
| Dolphin-only faults | dolphin_network_recovery, dolphin_network_retry, dolphin_wpad_queue, dolphin_ogc_crash (`--bad-guard`, `--hook-fault`, libogc2) | convert, `targets=("dolphin",)` | K8 (Dolphin's own log lines for `expect`); fault builds per scenario (K9) |
| The rest of the agent tests | wii_agent (non-crash parts), wii_agent_safety deadlock/optin/assert/abort/overflow, wii_agent_stop stopcrash, wii_way_out bits 0/17/21 | convert; every crash, hang or reset mode in Dolphin only | K9; the crash-block steps in hbc-reborn's plugin already read them |
| On-demand benches | agent_cost, wii_netbench, netblock_run, wii_port_outage | don't convert (people read and tune them; netblock needs a PC server) | K10 would let netbench record metrics |
| Attended or NAND-writing | wii_replug, wii_usbguard, wii_mplus, wii_mii, wii_mboard, wii_slotled demo/ios/save, wii_way_out `--reset`, dolphin_replug, dolphin_mboard | don't convert: procedures with a person, or NAND writes needing the owner's OK each time | K11 if they ever should |
| Libraries and CLIs | tests/lib/* (agent_checks shrinks as the plugin replaces it), tools/*.py, tools/msgboard, tools/research, dolphin/run_all | keep (run_all goes once the Dolphin tests are scenarios) | none |

## Kit capabilities needed (ranked by files unlocked)

- **K1. Boot HBC itself in Dolphin and talk to it on 4299** (about 15 files). The Dolphin tests boot the
  retail WAD from a throwaway NAND (`dolphin_smoke`'s profile). The kit has `nand=DIR`,
  `dolphin_nand.py` and `agent_port`, but no recipe that installs a WAD, boots the channel and runs
  `run.agent_*` against it, and nothing says it was tried with a real channel.
- **K2. Run this tree's channel DOL on the Wii, and end back in the installed HBC** (about 15 files).
  `run.send` of HBC's DOL "times out but loads"; the scenario then has HBC (not an app agent) on
  4299, and the end of the run must go back to the installed channel through an app's exit. A
  documented `send_hbc(dol)` (send, `wait=False`, wait for that build's version) and a finish that
  accepts "an HBC answers" are the two pieces; the first could be a project plugin.
- **K3. File requests as steps** (about 10): `put`, `get`, `ls`, `stat`, `rm`, `sync` through the same
  AgentLink guard (R4), marked `writes=("sd",)`/`("usb",)` where they write.
- **K4. A Dolphin screenshot** (about 7): the frame dump as `run.screenshot`, so one scenario's
  screenshots work on both targets.
- **K5. Capture-card stills and video as a Wii feature** (about 7): instruments-wii.md says "not done
  yet"; the avatar and Mii tests keep TV videos today.
- **K6. Switches for an app in Dolphin** (dolphin_meta, mii, slotled, usbguard): argv cannot reach a
  DOL; a documented `args.txt`-on-the-SD-card recipe (`run.sd`), or a build per mode.
- **K7. Preconditions that SKIP**: "a USB drive is in", "the SD card has the Mii faces", "this HBC
  build runs": a step that turns a missing precondition into SKIP, not FAIL.
- **K8. Dolphin's own log lines for `expect`** (IOS reloads, title launches), not only the app's.
- **K9. Builds per scenario**: a scenario names the build it needs (`make MODE=x`, `OGC=libogc2`), and
  the run says when the DOL is older than its sources. The pilot rebuilt by hand after every
  rebase; a stale DOL passes or fails for the wrong reason.
- **K10. Metrics over long benches** (`measure` exists; a recipe for a bench that runs minutes and
  compares with the last run).
- **K11. Attended steps**: `run.ask_person("pull the SD card", within=120)`, with the queue marking the
  job attended, if those procedures are ever to become scenarios.
- **P1 (project plugin, not kit): a focus-checked press**: read HBCS `overlay_ui` before every A, as
  the old tests do (a blind A in HBC's HOME bar launched BootMii once).

A survey correction: crash, hang and reset modes are Dolphin-only under the bench rules, not
"devwii or lrwii only".

## Did the pilot convert anything it should not have?

- **launch_stress: keep the script too.** As a scenario it gives a record per run and a status file
  per round, and it found the same port-4299 reset as the old script. But it is a stress tool
  people tune (`--rounds`, `--hbc`), and as a scenario each round costs 22 s against the script's
  14 s (below). Keep `tests/wii/wii_launch_stress.py` for stress hunts and the scenario as the
  routine 25-round check.
- **overlay_after_return: right only after a fix.** The old test printed numbers and had no verdict;
  the first port recorded notes only. It now records the overlay and first-frame times as metrics
  (093564b, PASS on devwii, job da146c), so `compare` lines builds up. Without that it was a script
  dressed as a test.
- **crashes.py partly duplicates dolphin_ogc_crash.py** (the crash-block check). Not wrong: it covers
  assert, abort and overflow, which the old Dolphin test does not. Merge them when K9 lands.
- Nothing else. The two deleted tests (wii_agent_mem2, wii_overlay_return) are covered by scenarios
  with matching verdicts on both libogc builds and both modes.

## How much better or faster

Measured on the bench, 2026-11-10 (HBC 1.16.x; the launch-stress pair on lrwii, same hbc.py):

| Work | Old test | Scenario | |
| --- | --- | --- | --- |
| agent MEM2 | 36-39 s | 36-53 s | similar |
| agent listen | 20 s | 22-29 s | similar |
| stop + restart | 61 s | 32-45 + 36-56 s | about 1.4x slower |
| safety mallocfail, flip, reset | 101 s | 24-34 + 69-97 + 21-30 s | about 1.3x slower |
| overlay after return (+ later) | 34 s (63 s) | 31 s (75 s) | similar |
| launch stress, per round | 14.0 s (job b0f4e7) | 22.4 s (record 192709) | 1.6x slower |

Why it is slower on hardware: `run.send` runs the `hbc.py send` CLI in a subprocess (4.7 s a send;
with `wait=True` it also waits for the upload's outcome, about 14 s), and `hbc_back` polls with
`AgentLink.version()`, which takes no timeout, so each failed connect costs hbc.py's 5 s
POLL_TIMEOUT (launch_stress: 14 s in `hbc_back` per round). Kit fixes: `AgentLink.version(timeout=)`
and a kit `wait_hbc(within)` step with sub-second polling; `send` through the library where the
target allows.

Where it is better:
- **One queue job for many scenarios**: 11 scenarios in one job (794 s, one dispatcher wait), where
  the old tests are one job each; the job's results hold every record.
- **Records**: every run keeps run.json, the DOL that ran (by SHA-256), status files and screenshots;
  runs from two Wiis line up with `compare`. The old tests printed to the job log only.
- **Dolphin crash coverage unattended**: 4 crash scenarios in about 2 minutes, no hardware.
- **Plugin logic tested in 9 s** (31 Fake tests) with no Dolphin or Wii; the old tests' checks had no
  tests at all.
- **Safety by declaration**: `writes=` marks, `refuse_writes`, and the kit's refusal of deliberate
  crashes on hardware stop unsafe runs before anything is sent.
- **Less code per test**: the 5 ported old tests are 550 lines (plus 517 shared in agent_checks); the
  scenario files are 312 lines plus a 256-line plugin shared by all of them.
- **It found bugs the old tests hid**: the libogc2 build break (R7) and the HBCN framing (21). The
  old-vs-new runs also showed that the port-4299 reset reproduces in both (old: rounds 19 and 25;
  new: rounds 7, 12 and 13).

Net: 1.0-1.6x slower per hardware test, faster and safer to develop and review, and much better
at keeping evidence. Fixing the two hardware costs above should bring it close to the old speed.
