# netjoin: a network start that waits for a slow Wi-Fi

libogc's `net_init()` gives up when the Wii has no address about 10 s after
the start, and closes the network. Joins that work can take longer: up to 24 s
in ten joins of one Wii ([the measurements](../../docs/research/wifi-joins.md)).
netjoin waits up to 60 s, then hands over to libogc, so the rest of the app
uses `net_socket()` and the others as before.

One header, public domain, needs only libogc 1.8.23 or later, or libogc2. It is for
the time until libogc itself waits longer.
Version 1.1.0 (`NETJOIN_VERSION`); HBC has netjoin since 1.16.14.

## Quick start

Add the folder to your compiler flags; there is nothing to link beyond
libogc:

```make
CFLAGS += -I<hbc-reborn>/sdk/netjoin
LIBS    = -logc
```

```c
#include <stdio.h>
#include "netjoin.h"

s32 network_up(void) {
    s32 res = netjoin_start();           // where net_init() was

    while (!res && (res = netjoin_status()) == -EBUSY) {
        res = 0;
        usleep(50 * 1000);               // or draw a frame
    }
    if (res < 0)
        printf("no network: %d\n", (int) res);
    return res;
}
```

At the end, or to cancel: `netjoin_stop()` where `net_deinit()` was.
[`examples/minimal`](examples/minimal/main.c) is a whole app that shows each
step.

## Reference

In `netjoin.h`'s order. Call these from threads, never from an interrupt
handler or an alarm.

| Name | What it does |
| --- | --- |
| `s32 netjoin_start(void)` | Begins a start. 0, also when one is running or the network is up. `NETJOIN_HUNG`: IOS still owes an answer. `-ENOMEM`. |
| `s32 netjoin_status(void)` | Does the work and says how it is; call it every 50 ms or so. `-EBUSY`: going on. 0: libogc's network is up. `-ETIMEDOUT`: no address in 60 s. `NETJOIN_HUNG`: IOS did not answer a call for 30 s (60 s for WiiConnect24's start-up). Else IOS's own error, not converted to an `errno`, or `net_init_async()`'s. An error stays until the next start. Takes about 5 ms at most. With no start of netjoin's it is `net_get_status()`. |
| `s32 netjoin_stop(void)` | Cancels a start or closes the network, `net_deinit()` included. 0, or `-EBUSY` when IOS has not answered within 1 s: call it again, or go on without. The one wait it cannot limit is libogc's own close inside `net_deinit()`. |
| `void netjoin_info(netjoin_report *r)` | What it is doing, below. Makes no call. |
| `bool netjoin_lost(void)` | True once the network is up but the Wii's address has changed or has been missing for 30 s: call `netjoin_stop()`, then start again. Call it in your loop, at least every few seconds. It never waits; it asks IOS every 5 s at most and gives the last answer. False while starting or stopped, and when no address was ever seen. |
| `NETJOIN_ADDRESS_MS`, `NETJOIN_CALL_MS`, `NETJOIN_KD_MS`, `NETJOIN_STOP_MS`, `NETJOIN_WATCH_MS`, `NETJOIN_GONE_MS` | The limits: 60000, 30000, 60000, 1000, 5000, 30000. |

| `netjoin_report` | |
| --- | --- |
| `step` | `NETJOIN_IDLE`, then in order `_OTHER` (waits for a `net_init()` of someone else), `_NCD_OPEN`, `_LINK`, `_TOP_OPEN`, `_KD_OPEN`, `_KD_START`, `_KD_CLOSE`, `_SOCKETS`, `_ADDRESS` (the slow part), `_NCD_CLOSE`, `_LIBOGC`, `_UP`; `_CLOSING` after a stop or an error, or while a start closes the last one's handle |
| `link` | NCD's link status: 3 wired, 4 Wi-Fi down, 5 Wi-Fi up; negative: not known |
| `ms`, `address_ms` | Time since the start, and the part of it spent waiting for the address |
| `ip` | The address the network came up with, 0 before that |
| `error` | Why the last start failed |

### What it changes on the Wii

| Part | What changes | How long it lasts |
| --- | --- | --- |
| IOS | One handle on `/dev/net/ip/top` besides libogc's | Until `netjoin_stop()` or an IOS reload |
| Memory | 1 KiB of libogc's IPC heap in MEM2 | While the app runs |

Nothing is written. No AHBPROT needed.

## Design notes

- **The same calls as libogc**, in its order: NCD's link status, the open of
  `/dev/net/ip/top`, WiiConnect24's start-up, the socket start-up, then the
  address every 100 ms. When there is one, `net_init_async()` runs all of them
  again on its own handle and finds it at the first try. Not proved on a Wii
  yet: that this second start-up changes nothing in IOS.
- **No thread.** `netjoin_status()` sends one IOS call, or handles its answer,
  at a time. If nobody calls it, the start stands still.
- **A link that drops is not an error.** 4 of 10 good joins had one or two
  drops; IOS joins again by itself.
- **WiiConnect24's start-up may take 60 s**, the other calls 30. IOS starts the
  network inside that call: the link is "busy" during it, it takes about 2 s,
  and once in 10 joins of one Wii (2026-12-26) it had not answered after 30 s.
  Whether it would have is not known. libogc waits for that answer without a
  limit. Going on without it is no way out: libogc's own start makes the same
  call again, and `net_deinit()` waits for that without a limit too.
- **An IOS that never answers** cannot hang the caller, and gets no more calls.
  If the answer comes after all, the start goes on or the stop finishes.
- **The handle stays open while the network is up.** What IOS does with the
  sockets when one of two handles closes is not known; Dolphin stops them all.
- **Before `IOS_ReloadIOS()`, call `netjoin_stop()`.** After a plain
  `net_deinit()` the next start closes the old handle first, and the new IOS can
  have given its number to another device. netjoin forgets its handles when the
  IOS version has changed, but cannot see a reload into the same IOS.
- **`netjoin_lost()` asks on netjoin's own handle**, opened then if the network
  came from someone else's `net_init()`. libogc's `net_gethostip()` sleeps half a
  second when there is no address. Not seen on a Wii yet: an address that
  changes or goes away while the network is up.
- **One start for the whole app.** The state is a weak symbol, so your code,
  `hbc_netlog.h` and `hbc_agent` share it.
- **libogc's `net_init()` elsewhere in the app** still has its 10 s limit.
  netjoin waits for one that is running and goes on by itself when it fails.
  Don't call `net_init()` while netjoin runs.
- **IOS's buffers have a block of their own**, never in the state struct:
  libogc drops the cache lines of an ioctlv's vector and data when the answer
  comes, and a neighbour's write that had not reached memory goes with them.
  The vector once sat beside the lock, whose unlock was lost: every start
  hung on a Wii. Dolphin shows it only with `AccurateCPUCache` on, which the
  test below sets.
- **Tests**: [`tests/host/test_netjoin.py`](../../tests/host/test_netjoin.py)
  on a PC, `tests/dolphin/dolphin_netprobe.py "join netjoin"`, and
  `tests/wii/wii_netprobe.py --rounds N join`, which compares it with libogc's
  start on a Wii.

## Versions

| Version | Changes |
| --- | --- |
| 1.1.0 | `netjoin_lost()`; a start after the app's own `net_deinit()` closes the last start's handle instead of leaking it; WiiConnect24's start-up may take 60 s before `NETJOIN_HUNG`. |
| 1.0.0 | The first. |

## Licence

Public domain: copy, change and ship it in anything, open or closed, with no
credit needed.
