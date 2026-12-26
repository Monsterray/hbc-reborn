# libogc: the issue and pull request for the 10 s address wait (drafts)

Drafts for devkitPro/libogc. Not posted. The patch is one commit on a local
branch `wifi-join-wait` (libogc master + 1), also cherry-picked onto v3.1.0 as
`wifi-join-wait-3.1.0`. Background and the measurements:
[wifi-joins.md](wifi-joins.md). HBC's own answer until libogc has it:
[sdk/netjoin](../../sdk/netjoin/README.md).

Before posting: add the comparison of stock, patched and netjoin on a Wii
(`tests/wii/wii_netprobe.py --rounds 60 --patched DOL join`). It has not run
yet. Without it the evidence is the ten joins below, on one Wii and one access
point.

## Issue

**Title:** net_init gives up after 10 s while the Wii is still joining its Wi-Fi

`net_init_chain` in `libogc/network_wii.c` asks IOS for the address
(`IOCTL_SO_GETHOSTID`) 100 times, 100 ms apart, after `IOCTL_SO_STARTUP`
(`MAX_IP_RETRIES`). When no address is there after those 10 s it closes
`/dev/net/ip/top` and returns `-ETIMEDOUT`.

On a real Wii a join that works can take longer than that. I measured ten joins,
each after an IOS reload, with a test app that makes the same IOS calls as
`net_init` (it also reads the network settings first and polls the link
status) and then keeps asking for the address instead of giving up:

| Round | 1 | 2 | 3 | 4 | 5 | 6 | 7 | 8 | 9 | 10 |
|---|---|---|---|---|---|---|---|---|---|---|
| Seconds to an address | 2.2 | 4.5 | 10.3 | 4.2 | 24.0 | 6.6 | 4.2 | 4.4 | 9.4 | 15.7 |

All ten got an address from one start. Three came after libogc's limit (10.3 s
is at the edge). In rounds 5 and 10 the NCD link status said "Wi-Fi up" for the
whole wait; I have no recording of the DHCP traffic. In four rounds (2, 3, 4
and 9) the link status dropped to "Wi-Fi down" during the join and came back
by itself within about 4 s.

A longer wait does not fix every failure: in a later run one start got no
address in 60 s either.

What a user sees: an app that calls `net_init()` or `net_init_async()` once
reports "no network" on a Wii whose network works. `if_config()` hides it by
calling `net_init()` up to 32 times in all, but each try closes the handle and
starts the sockets again.

Setup: libogc 3.1.0; the file is the same on master. (Before posting: add the
Wii model, the IOS the app ran on and the access point.)

Not measured: whether the restart after the timeout makes a join slower or
lose it, and how common joins over 10 s are on other access points.

## Pull request

**Title:** network_wii: wait up to 60 s for an address in net_init

Fixes #NNN.

- `MAX_IP_RETRIES` 100 -> 600: `net_init` waits up to 60 s for the address
  after the socket start-up, was 10 s. A join that gets its address earlier
  returns as early as before. `net_deinit()` still cancels the wait.
- `if_configex` called `net_init()` again after every `-ETIMEDOUT`, up to 32
  times. With the longer wait that would be 32 minutes, so it now stops after
  5 timeouts: by calculation about the same five minutes as before (5 x 60 s
against 32 x 10 s). `-EAGAIN` is retried as
  before.

The cost: on a Wii that has a connection set up but cannot get an address,
a single `net_init()` now waits 60 s for the address instead of 10 s (the
whole call took 65 s against 14 to 15 s on my Wii). And where a restart would
have rescued a stuck join, `if_config()` now makes it after 60 s, not 10 s; I
have not measured whether a restart ever helps.

Tested: compiles without warnings on master and on v3.1.0 (devkitPPC, Wii
preset); the built object has 600 where the old one has 100. (Add: the Wii
comparison.)
