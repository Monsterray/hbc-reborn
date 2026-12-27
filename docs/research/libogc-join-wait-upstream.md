# libogc: the issue and pull request for the 10 s address wait (not posted)

Not posted: on 2026-12-26 GitHub answered "Blocked" (HTTP 403) to both the
issue and the fork of devkitPro/libogc from the Monsterray account. The
organisation has blocked the account, so this cannot go to devkitPro from it.

The patch is one commit on a local branch `wifi-join-wait` (libogc master + 1):
`MAX_IP_RETRIES` 300 (30 s) and `MAX_IFCONFIG_TIMEOUTS` 10. The Wii runs used
a 60 s build; no working join took longer than 24 s, so the patch waits 30 s.
Background: [wifi-joins.md](wifi-joins.md). HBC's own answer:
[sdk/netjoin](../../sdk/netjoin/README.md).

The issue text, in devkitPro's bug report form, with all three Wii runs:
[libogc-join-wait-issue.md](libogc-join-wait-issue.md).

## Pull request

**Title:** network_wii: wait up to 30 s for an address in net_init

Fixes #NNN.

- `MAX_IP_RETRIES` 100 -> 300: `net_init` waits up to 30 s for the address
  after the socket start-up, was 10 s. A join that gets its address earlier
  returns as early as before. `net_deinit()` still cancels the wait.
- `if_configex` called `net_init()` again after every `-ETIMEDOUT`, up to 32
  times. With the longer wait that would be 16 minutes, so it now stops after
  10 timeouts: by calculation about the same five minutes as before (10 x 30 s
against 32 x 10 s). `-EAGAIN` is retried as
  before.

The cost: on a Wii that has a connection set up but cannot get an address,
a single `net_init()` now waits 30 s for the address instead of 10 s. And where a restart would
have rescued a stuck join, `if_config()` now makes it after 30 s, not 10 s; I
have not measured whether a restart ever helps.

Tested: compiles without warnings on master and on v3.1.0 (devkitPPC, Wii
preset); the built object has 300 where the old one has 100. The Wii runs in the
issue used a 60 s build.
