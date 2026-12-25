# hbc_netlog: your app's `printf` on your PC

hbc_netlog sends everything an app writes to `stdout` and `stderr` to
`tools/hbc.py` on the PC, as it happens, and leaves an on-screen console the
app set up first working as before. It finds the PC by itself: `hbc.py`
tells the Homebrew Channel its address, and HBC hands it to the next app it
starts.

A header, public domain, needs only libogc (libogc2 r1 builds it too). It
includes [`netjoin.h`](../netjoin/README.md): from `../netjoin`, or, if you
copy the headers into your project, from beside it.
Version 2.2.0 (`HBC_NETLOG_LIB_VERSION`), with HBC since 1.2.0.

## Quick start

Add the header's folder to your compiler flags; there is nothing to link
beyond libogc:

```make
CFLAGS += -I<hbc-reborn>/sdk/hbc_netlog
LIBS    = -logc
```

```c
#include "hbc_netlog.h"

int main(int argc, char **argv) {
    // ... VIDEO_Init, console setup, etc. ...
    hbc_netlog_init();                   // 0 when connected; see below for waits
    printf("hello from the Wii, argc=%d\n", argc);
    return 0;                            // exit() closes the log
}
```

On the PC:

```sh
python3 tools/hbc.py run myapp.dol level1          # send, run, and print the output
python3 tools/hbc.py run myapp.dol -- --verbose    # "--" before arguments that start with "-"
python3 tools/hbc.py log                           # or: wait for apps started from the Wii's menu
```

[`examples/minimal`](examples/minimal/main.c) is that as a whole app with a
text console (`make -C sdk/hbc_netlog/examples/minimal`, then `hbc.py run
sdk/hbc_netlog/examples/minimal/netlog_minimal.dol`). It also prints
`hbc_netlog_stats` and goes back to HBC after 10 s.
[`tests/apps/netlog_app`](../../tests/apps/netlog_app) is the test suite's.

### What it needs

- **Started by this HBC** (1.2.0 or later): from the PC with `hbc.py run`,
  or from the Wii's menu while `hbc.py log` runs. Started any other way, the
  app finds no PC and `hbc_netlog_init()` returns `-ENOENT`.
- **Inbound TCP on the PC's log port**: 4405 (`HBC_NETLOG_DEFAULT_PORT`), or
  the port given with `hbc.py --log-port`. On Windows, allow it once in
  Windows Defender Firewall.
- **Print from threads only**, never from an interrupt handler or an alarm
  callback: each write takes a mutex.

## Reference

In `hbc_netlog.h`'s order.

| Name | What it does |
| --- | --- |
| `s32 hbc_netlog_init(void)` | Connects to the PC HBC named and sends `stdout` and `stderr` there as well. 0 when connected (also when already connected). `-ENOENT`: HBC named no PC. `-ETIMEDOUT`: the network was not up within 60 s, or the PC did not answer three attempts of 2 s. `-ENOMEM`: no mutex left. Otherwise the error the last network start-up, `net_socket` or the connection gave (`-ECONNREFUSED`, `-EHOSTUNREACH`, ...). After the stream broke, calling it again reconnects and clears the old error. |
| `void hbc_netlog_stats(u32 *sent, u32 *dropped, s32 *last_error)` | Bytes the network accepted, bytes lost after the stream broke, and the error that ended the stream (0: none). Any pointer may be NULL. Print `dropped` before your last line so a short log is explained. Accepted bytes can still be lost if the PC resets the connection; a clean close rules that out. |
| `void hbc_netlog_close(void)` | Flushes, sends the end of the stream, waits (at most 1.5 s in all) for the PC to read it and close its side, closes, and puts `stdout` and `stderr` back. `exit()` calls it; call it before leaving any other way (a loader that jumps to a game). Safe to call twice. |
| `HBC_NETLOG_LIB_VERSION` | This header's version, `"2.2.0"`. |
| `HBC_NETLOG_DEFAULT_PORT` | 4405, the PC's log port when `hbc.py` sets none. |
| `HBC_NETLOG_*_MS` | The limits below: `INIT` 60000, `CONNECT` 2000 (each of `HBC_NETLOG_CONNECT_TRIES`, 3), `STALL` 2000, `LINGER` 1500. |
| `HBC_NETLOG_POLLIN`, `HBC_NETLOG_POLLOUT`, `HBC_NETLOG_IOS_NONBLOCK` | IOS's poll events for readable and writable (1, 8) and its non-blocking flag for `net_fcntl` (4), which libogc does not export; the header's own use. |

For HBC and the agent, `HBC_NETLOG_LAYOUT_ONLY` before the include gives
only the block, with nothing beyond `gctypes.h`:

| Name | What it does |
| --- | --- |
| `hbc_netlog_block` | The 32-byte block: magic `'HBCN'` (`HBC_NETLOG_MAGIC`), version 1 (`HBC_NETLOG_VERSION`), the PC's IP and port (network byte order), flags (0), check, 12 reserved bytes. Its format is in [docs/devnet.md](../../docs/devnet.md). |
| `HBC_NETLOG_ADDR`, `HBC_NETLOG_KEEP_ADDR` | Where HBC leaves it (`0x80002f20`) and its copy in MEM2 (`0x91800000`). |
| `u32 hbc_netlog_check(const hbc_netlog_block *b)` | `magic ^ version ^ ip ^ port`. |
| `bool hbc_netlog_valid(const hbc_netlog_block *b)` | True when the magic, version and check match and the port is not 0. |
| `void hbc_netlog_fill(hbc_netlog_block *b, u32 ip, u16 port)` | Writes a valid block for that PC, or clears it when `port` is 0. The caller flushes it from the data cache. |

### What it changes on the Wii

| Part | What changes | How long it lasts |
| --- | --- | --- |
| The network | One TCP connection from the Wii to the PC. | While the app runs. |
| `stdout`, `stderr` | Their devoptab entries point at the log (which calls the previous ones first), and both become unbuffered. | Until `hbc_netlog_close()` or exit. |
| Low memory | Reads the block HBC left at `0x80002f20`. | Nothing is written. |

It installs nothing, writes no files and does not touch MEM2. (HBC keeps the
block's MEM2 copy; the agent, [`sdk/hbc_agent`](../hbc_agent/README.md),
writes that copy and the app's last output as an app stops.)

## Design notes

- **Output first goes to the previous output.** Each write calls the console
  (or whatever `stdout` was) first, then sends. Output written before
  `hbc_netlog_init()` stays on the Wii.
- **Connecting is bounded; the network start-up is waited for.** Each
  connect is non-blocking with a 2 s limit, on a new socket each time, three
  times, so a firewall that drops the attempts costs 6 s. Init waits up to
  60 s in all for the network: a start-up in progress (the agent's, for
  example), its own, and a new one after a failed one. It starts the network
  with [netjoin](../netjoin/README.md), which waits longer for an address than
  libogc's 10 s. With the network
  already up, no PC costs at most about 6 s, so a release build can keep the
  call.
- **Why it tries again (#63).** After the IOS reload of an app launch, the
  bench Wii took 4-14 s to get its address. Some start-ups failed where the
  next one worked: `net_init()` gave -24 after 1.9 s, or -ETIMEDOUT after
  14 s (libogc gives up on the address after 10 s). Some connects right after
  a good start-up had no answer within 2 s. Before 2.1.0, init gave up after
  either, and the app's whole log was lost.
- **Sends are blocking**, because IOS can misreport a non-blocking send into
  a full buffer. Each `printf` is one send (unbuffered), in pieces of at most
  1024 bytes, with partial sends looped. A send that returns no progress (0,
  `EAGAIN`, or `IPC_ENOMEM`/`-ENOMEM`, IOS out of memory for its copy) is
  retried; 2 s of that ends the log. A hard error ends it at once. After the
  end, later output is only counted as dropped, and nothing waits again.
- **Not measured yet: a send IOS itself holds.** With a blocking socket, a
  PC that vanishes without a reset (cable pulled, PC asleep) may hold a send
  inside IOS until its TCP gives up, and the 2 s limit does not cut that
  short. A slow network can hold up the printing thread the same way. How
  long that lasts on a Wii has not been measured: don't count on the 2 s
  there.
- **`IPC_ENOMEM` is -22, which is also newlib's `-EINVAL`**: a real `EINVAL`
  is retried for the 2 s too. Bounded, so left as it is.
- **The close drains.** IOS closes a socket that still has data queued or
  unread with a reset, and a PC that gets a reset drops what it has not read:
  that cut the end off logs. So close sends the end of the stream (shutdown
  of the write side), waits for the PC to close its end, then closes. The
  reload stub drops the socket without any of this, hence the `atexit`
  handler (registered once).
- **The agent's "Log to PC" switch** (`hbc_agent_log_muted`, a weak symbol:
  absent without the agent) stops the sends without counting anything as
  dropped; the console still gets the output.
- **Init again is safe.** After the stream broke, `stdout` still points at
  the log; init then reconnects without hooking again (hooking again made the
  log its own "previous" output, which called itself until the stack ran out,
  before 1.0.1).
- **Tests**: [`tests/host/test_netlog.py`](../../tests/host/test_netlog.py)
  runs the header on a PC against a scripted network and a fake clock (the network
  start-up and its retries, sends, retries, the 2 s stall, connect, the drain,
  init again). Real sockets are
  `tests/dolphin/dolphin_smoke.py --devnet` and `tests/wii/wii_devnet.py`.

## Versions

| Version | HBC | Changes |
| --- | --- | --- |
| 2.2.0 | 1.16.14 | The network start is netjoin's, so a Wi-Fi join of over 10 s no longer costs a second start; `HBC_NETLOG_INIT_MS` is 60 s, was 30. Copying the header now means copying `netjoin.h` too. |
| 2.1.0 | 1.16.13 | Init starts the network again after a failed start-up, for up to 30 s in all (`HBC_NETLOG_INIT_MS`; `HBC_NETLOG_BUSY_MS` is gone), with `net_init_async()` only, and tries an unanswered connect twice more on a new socket (`HBC_NETLOG_CONNECT_TRIES`): one failed start-up or connect after an app launch's IOS reload lost the app's whole log (#63). |
| 2.0.2 | 1.16.5 | Builds as C++ too (with and without `HBC_NETLOG_LAYOUT_ONLY`): no `_Static_assert`, no partial initializers; `tests/host/test_sdk_cxx.py` checks it. |
| 2.0.1 | 1.16.5 | The API at the top of the header; this README; `examples/minimal`; includes `ogc/ipc.h`, so it builds with libogc2 r1. |
| 2.0.0 | 1.16.5 | `hbc_netlog_stats` lost `errors` (always 0 or 1); `hbc_netlog_valid` and `hbc_netlog_fill` for the block. |
| 1.0.1 | 1.16.5 | Init after a broken stream no longer recurses; one `atexit` handler; a refused connect returns its own error. |
| (none) | 1.2.0 to 1.16.4 | The header before it had a version. |

## Licence

Public domain: copy, change and ship it in anything, open or closed, with no
credit needed.
