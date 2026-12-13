# usbguard: survive a stuck USB drive

A USB drive that a reset left mid-transfer can stay powered and NAK every
packet for ever. The Wii's EHCI controller cannot switch port power
(HCSPARAMS `0x2204`), so IOS's USB driver waits on that transfer for good,
and **every other IOS request waits behind it**: SD and NAND files, ES, the
network, Bluetooth (so no Wii Remotes) and `IOS_ReloadIOS`. The app sits on a
black screen until someone pulls the drive.

usbguard runs the calls that can meet such a drive (a mount, a USB init, an
IOS reload) on a worker thread it owns and keeps your thread free to tell
the user what to do. It warns after `warn_ms`; when the drive is pulled it
waits for the replug and retries once; with AHBPROT it offers the software
unplug (`usbguard_free`), and never uses it on its own. A healthy drive
behaves as before.

Public domain (the Unlicense; the notice is at the end of `usbguard.c`).
Version 2.0.2 (`USBGUARD_VERSION`; [Versions](#versions) has the history).
Changes nothing on the Wii except `usbguard_free`, which
disables the drive's USB port until it is replugged ([below](#the-software-unplug)).

## Quick start

Build the library (`make -C sdk/usbguard`), then:

```make
CFLAGS  += -I<hbc-reborn>/sdk/usbguard -I$(DEVKITPRO)/libogc/include
LDFLAGS += -L<hbc-reborn>/sdk/usbguard -L$(DEVKITPRO)/libogc/lib/wii
LIBS     = -lusbguard -lfat -logc
```

Or copy `usbguard.h` and `usbguard.c` into your project (the header has
`extern "C"`); they need libogc, and libfat for `usbguard_mount`.

```c
#include <stdbool.h>
#include <stdio.h>
#include <gccore.h>       // __io_usbstorage
#include "usbguard.h"

// Mounts the USB drive as "usb:". Call it with a text console up
// (console_init): usbguard_default_ui prints its warning there.
bool mount_usb(void)
{
    usbguard_opts o = USBGUARD_OPTS_INIT;
    o.on_wait = usbguard_default_ui;      // or your own: see "Rules for on_wait"

    int32_t rc = usbguard_mount("usb", &__io_usbstorage, &o);
    if (rc == 0)
        return true;                      // usb:/ is there
    if (rc == USBGUARD_NO_DRIVE)
        printf("No USB drive.\n");
    else if (rc == USBGUARD_FREED)
        printf("The USB drive was stuck and is now cut off or out: going on without it.\n");
    else if (rc == USBGUARD_STUCK)
        printf("The USB drive is stuck: no IOS call until usbguard_blocked() is false.\n");
    else
        printf("USB mount failed (%d).\n", (int) rc);
    return false;
}
```

Any call can be guarded:

```c
// libogc's USB init, run on a worker: a stuck drive cannot hang the caller.
static int32_t usb_init(void *arg)
{
    (void) arg;
    return USBStorage_Initialize();
}

int32_t init_usb(void)
{
    return usbguard_call(usb_init, NULL, NULL);   // NULL: the default options, silent
}
```

[`examples/minimal`](examples/minimal/main.c) mounts the SD card and a USB
drive that way on a text console and lists them
(`make -C sdk/usbguard/examples/minimal`, then send `usbguard_minimal.dol`
with Wiiload). A stuck drive holds SD access too, so it guards both.

### What needs AHBPROT

The EHCI port registers can be read only with AHBPROT open: put
`<ahb_access/>` in the app's `meta.xml` (and reload only to an IOS that keeps
it). `usbguard_ahbprot_open()` says whether it is; without it usbguard
touches no register but `HW_AHBPROT`.

| Feature | With AHBPROT | Without |
| --- | --- | --- |
| Guarded calls, mounts, IOS reloads, the STUCK warning | Work | Work |
| A pull and a replug | Seen on the ports; the retry waits 1.5 s after the replug | Not seen: REPLUG lasts `replug_ms`, then the retry |
| d2x's slower -101 with the drive in | Waits for the pull, then REPLUG | `USBGUARD_STUCK` |
| `usbguard_free`, "continue without USB" | Cuts the drive off | `false`; `usbguard_default_ui` does not offer it |
| `usbguard_check`, `usbguard_drive_present` | The ports' state | `USBGUARD_NO_ACCESS`, -1 |

## Reference

In `usbguard.h`'s order.

### Options

`usbguard_opts`, from `USBGUARD_OPTS_INIT` (every field 0, its default):

| Field | Default | What |
|---|---|---|
| `warn_ms` | 5000 | when the phase turns STUCK |
| `poll_ms` | 50 | how often `on_wait` is called |
| `replug_ms` | 10000 | without AHBPROT: how long REPLUG lasts before the retry. With no `on_wait`, also how long the waits for a pull and a replug last |
| `on_wait` | NULL | `bool on_wait(ms, phase, ctx)` on your thread while the call runs; true keeps waiting, false gives up. NULL: silent |
| `ctx` | NULL | passed to `on_wait` |
| `no_retry` | false | no replug wait and no retry after a pull |
| `priority` | 64 | the worker's LWP priority |

The phases: `USBGUARD_PHASE_WAITING` (running, nothing wrong yet),
`USBGUARD_PHASE_STUCK` (from `warn_ms`, or the drive gave up: ask for a
replug), `USBGUARD_PHASE_REPLUG` (the drive came out: waiting for it).
`USBGUARD_WORKERS` (4) calls can be blocked at once, each on a
`USBGUARD_STACK_SIZE` (32 KiB) stack.

### Before: the ports as they are

| Call | Returns |
|---|---|
| `usbguard_check()` | `USBGUARD_CUT_OFF`: a drive is connected (CCS=1) but its port is disabled (PE=0), as `usbguard_free` leaves it; it can read so for a moment while IOS enumerates a new drive. `USBGUARD_OK` otherwise; `USBGUARD_NO_ACCESS` without AHBPROT |
| `usbguard_drive_present()` | 1: a USB 2.0 device is on an EHCI port (any device, not only a drive). 0: none. -1: no AHBPROT |

### The guarded calls

| Call | Runs on the worker | Returns |
|---|---|---|
| `usbguard_mount(name, iface, opts)` | `iface->startup()`, `iface->isInserted()`, `fatMountSimple` | 0 when mounted, `USBGUARD_NO_DRIVE`, `USBGUARD_NOT_MOUNTED`, or a code below |
| `usbguard_call(fn, arg, opts)` | `fn(arg)` | `fn`'s result, or a code below |
| `usbguard_reload_ios(ios, opts)` | `IOS_ReloadIOS(ios)` | its result (a reload that finished passes even when `usbguard_free` cut the wait short), or a code below. No retry |

`opts` may be NULL (the defaults: silent).

**`arg` must outlive the worker, not only the call.** After
`USBGUARD_STUCK` the worker is still in `fn(arg)` and reads `arg` again when
its request comes back, so keep `arg` valid until `usbguard_blocked()` is
false: a static, not a local of a function that returns before then.
`usbguard_mount` copies `name` (at most 8 characters, as `fatMount` takes)
into the worker's slot; a NULL `name` or a longer one returns
`USBGUARD_NOT_MOUNTED` at once, with no worker. Its `iface` must live as
long as the worker (`__io_usbstorage` does).

### Results

Every value that is not a `USBGUARD_*` code is the call's own result.

| Code | Means |
|---|---|
| `USBGUARD_STUCK` | gave up while stuck (see below) |
| `USBGUARD_FREED` | the stuck request ended (a free, a pull, a second failure after the retry, or `on_wait` gave up in REPLUG), but the call did not succeed |
| `USBGUARD_NO_WORKER` | no stack or thread for a worker (out of memory); the call did not run |
| `USBGUARD_NO_DRIVE`, `USBGUARD_NOT_MOUNTED` | `usbguard_mount`: no drive; no FAT partition |
| `USBGUARD_D2X_GAVE_UP` (-101) | d2x cIOS rc3 gave up on the drive (see [d2x's -101](#d2x-rc3s--101)) |

**`USBGUARD_STUCK` does not always mean a request is still in IOS.** It
comes back when `on_wait` gave up (the worker is still blocked), when no
worker was free (the call did not run), and after the worker returned: a
slow -101 without AHBPROT, or with AHBPROT when `on_wait` gave up or
`replug_ms` ran out while waiting for the pull. Then the drive is still in
and probably not answering.

`usbguard_blocked()` is true while a worker has been in its request past
`warn_ms`, or was given up on, and has not come back. **Make no IOS call
while it is true.**

### While a call waits

`usbguard_default_ui` is a ready-made `on_wait` for a text console. It
prints nothing while WAITING. In STUCK it prints `USBGUARD_MSG_STUCK` ("The
USB drive is not responding. Unplug it and plug it back in."), says that
Wii Remotes do not work, and names the GameCube controller buttons that do:
A to continue without USB (`usbguard_free`, only with AHBPROT). In REPLUG:
B to go on without the drive. It reads the controller over SI (it calls
`PAD_Init` once) and starts afresh for each attempt of each call.

#### Rules for `on_wait`

The waiting path makes no IOS call, and `on_wait` must not either: every IOS
call waits behind the stuck request, and the app would hang in the UI that
was meant to save it.

- **No IOS call of any kind:** no files on SD or NAND (stdout redirected to a
  file counts), no network, no `WPAD_*`, no `IOS_ReloadIOS`, no sound that
  streams from a file.
- **Only assets already loaded:** fonts, textures and sounds in memory.
  Drawing with GX, writing the XFB, printing to a text console and reading
  the GameCube controller (`PAD_*`, over SI) are fine.
- **Wii Remotes do not work** while USB is stuck: Bluetooth is a USB device
  in IOS. Read the GameCube controller, or say that the drive has to be
  unplugged (Wii models without GameCube ports have only the pull).
- **Offer "continue without USB" only when `usbguard_ahbprot_open()`.** It calls
  `usbguard_free()`, and the call then returns `USBGUARD_FREED`.

### The software unplug

| Call | What it does |
|---|---|
| `usbguard_ahbprot_open()` | true when AHBPROT is open (`HW_AHBPROT` reads `ffffffff`), so `usbguard_free` and the port reads work |
| `usbguard_free()` | disables (clears PE on) every EHCI port with a connected drive; the stuck transfer then fails as if the drive had been pulled. **Only when you call it.** true: at least one port is now disabled |
| `usbguard_pulled()` | true once a port `usbguard_free` disabled shows the device taken out (a connect change, or no device). False if `usbguard_free` never ran |
| `usbguard_freed_ports(out, max)` | for logs: what the latest `usbguard_free` wrote, each port with PORTSC before and after. Each free starts the list again |

`usbguard_free` writes the write-1-to-clear bits as 0 except the connect
change, which it clears so that a later one means the drive came out. The
port stays disabled until the drive is replugged or IOS resets the
controller (an IOS reload). Any transfer in progress on that drive fails, as
with a pull, so a drive that was writing can be left with a half-written
file: call it only when the user chooses to go on without USB. It cuts off
every port with a USB 2.0 device: a hub goes with everything on it, and any
other device (a LAN adapter, a second drive, a keyboard) with it.

## Design notes

### What a guarded call does

1. `fn` runs on a worker. Your thread calls `on_wait(ms, phase, ctx)` about
   every `poll_ms` until it comes back; a call that answers at once never
   calls it.
2. The phase is WAITING, then STUCK from `warn_ms`. A call made while
   another is blocked starts in STUCK: it will almost certainly wait behind
   the same request.
3. `on_wait` returning false gives up: `USBGUARD_STUCK`, and the request
   stays in IOS.
4. When `fn` comes back with an error after STUCK:
   - cut off by `usbguard_free`: `USBGUARD_FREED`, whatever the request
     answered (a stuck `IOS_Open` can still return a handle after the free;
     that handle stays open);
   - with AHBPROT and every port it met still holding its device: it was
     only slow (a disk spinning up), and the error is returned;
   - pulled (without AHBPROT a pull cannot be seen, so any such error):
     phase REPLUG while the library waits for the drive to come back. With
     AHBPROT it watches the ports, then allows 1.5 s for IOS to see the
     drive; without, it waits `replug_ms`. Then it runs `fn` **once** more.
     If that fails or gets stuck too, `USBGUARD_FREED`. `on_wait` returning
     false in REPLUG skips the retry (`USBGUARD_FREED`).
5. A late success is `fn`'s result. A stuck request can also answer
   *successfully* as the drive is pulled (`IOS_Open` of `/dev/usb/ven`).
   With AHBPROT, when a drive was in at the start and is gone at the end,
   the library waits in REPLUG for it to come back before it returns (no
   retry: the call succeeded), so that the next call finds the drive.

### Which device is the drive

The EHCI registers do not say. A call notes every port with a USB 2.0
device when it starts. A pull is one of those ports losing its device, so a
second device that stays on another port does not hide it. The replug is
all of them back, or a device on a port that was empty at the start for each
one still missing: a drive put into the other port counts. A hub, or a
drive behind one, is one device.

### d2x rc3's -101

d2x cIOS rc3 does not block: it gives up on the drive after about 7 s and
returns -101 (`USBGUARD_D2X_GAVE_UP`). One that came in under 6.5 s is a
plain answer and is returned as it is.

- **With AHBPROT:** if a drive is still connected, the slower -101 is taken
  as stuck. The phase stays STUCK until the drive is pulled (or freed), then
  REPLUG and one retry. With no drive connected, the -101 is returned.
- **Without AHBPROT:** the slower -101 returns `USBGUARD_STUCK`.
- A -101 from a call that went STUCK and then lost its drive is a pull, as
  in step 4 (with AHBPROT): REPLUG and one retry. A mount stuck on IOS58
  whose startup fails as the drive comes out is the common case.

`usbguard_mount` sees no -101: a `DISC_INTERFACE` startup returns only true
or false. It takes every failed startup as one, so the 6.5 s rule above
decides; a -101 it returns is `USBGUARD_NO_DRIVE`.

### The worker threads

- A call you gave up on keeps its worker thread and stack until the request
  comes back (a pull or `usbguard_free`). **They are never reused or freed
  while blocked**: IOS still holds the request and will write its answer. A
  finished call's slot is free again only after its thread is joined.
- A call with no free worker returns `USBGUARD_STUCK` without running.
- Each stack is allocated with `memalign` at first use and kept.
- **One calling thread at a time.** A call from a second thread can take a
  worker's slot between the worker finishing and its own caller reading the
  result, and the free and pull records and `usbguard_default_ui` keep plain
  globals.

### Limits

- **A reload you gave up on** leaves IOS half shut down: leave by a pull or
  `usbguard_free` only.
- **Without AHBPROT** the replug cannot be seen: the library waits
  `replug_ms` and retries, so a slow error with the drive still in shows
  REPLUG ("If you unplugged the USB drive, plug it back in") and runs the
  call again. `usbguard_free` does nothing.
- **One retry** after a pull. A second failure is `USBGUARD_FREED`. Do not
  retry in a loop: each stuck attempt holds one of the 4 workers.

### Evidence

Checked on the dev Wii (2026-11-08, HBC 1.15.20, IOS58) with d2x's `usb-spin`
and its watchdog reset leaving the drive stuck:

- the stuck state hung IOS58, d2x rc1 and upstream d2x 11.0; USB Loader GX and
  the d2x installer both stopped;
- HBC's start-up probe stuck on the worker, `usbguard_free` ran, the probe
  answered 3 ms after the disable, and Wii Remotes worked;
- the app's warning came at 5.0 s every time;
- a pull at 7.7 s gave phase REPLUG, the guard waited for the replug, and the
  mount then worked;
- A on a GameCube controller ran `usbguard_free`, and the call returned FREED;
- a stuck `IOS_Open` of `/dev/usb/ven` answered with a handle 1 ms after the
  free, and one answered with a handle at 16 s as the drive came out (hence
  step 5 above);
- a reload waited 217 s behind the stuck request, until the drive was pulled.

### Tests

`-DUSBGUARD_NO_OGC` builds the decision logic on a PC with host threads, as
the other SDKs' `*_NO_OGC` switches do. The test program supplies the
registers (`usbguard_host_read32/write32`), `fatMountSimple` and stand-in
`ogc/disc_io.h` and `fat.h` headers in
[tests/host/usbguard_host/include](../../tests/host/usbguard_host/include);
the settle time and d2x's give-up time can be overridden with `-D`.
[tests/host/test_usbguard.py](../../tests/host/test_usbguard.py) uses
[tests/host/usbguard_host](../../tests/host/usbguard_host/main.c) to cover
the phases and their timing, a slow error with the drive still in, a retry
after a replug (into another port too), the free path with the PORTSC value
written, the no-AHBPROT path, d2x's -101, the mount's startup failures, a
mount given up on that comes back after `usbguard_mount` returned (built
with ASan, which reports a read of the returned stack frame), giving up in
each wait, running out of workers, and a reload.

[tests/apps/usbguard_app](../../tests/apps/usbguard_app/main.c) runs each
wrapper on a Wii or in Dolphin, on a text console. `check` is for a healthy
USB; [tests/dolphin/dolphin_usbguard.py](../../tests/dolphin/dolphin_usbguard.py)
runs it in Dolphin. `stuck` is the attended run with a stuck drive;
[tests/wii/wii_usbguard.py](../../tests/wii/wii_usbguard.py) queues it on a Wii
(d2x's usb-spin and a watchdog reset).

## Users

- **HBC**: the start-up USB probe, the software unplug and the replug check
  (`channel/channelapp/source/usbstart.c`), the TV line while a drive is
  stuck (`bootscreen.c`), and the IOS80 fallback reload (`main.c`).
- **USB Loader GX**: next; see [USBLOADERGX.md](USBLOADERGX.md).

## Versions

| Version | HBC | Changes |
| --- | --- | --- |
| 2.0.2 | 1.16.13 | Documentation: the header says what `usbguard_fn` and `usbguard_port_change`'s fields are, and that `usbguard_mount` refuses a NULL name or one over 8 characters with `USBGUARD_NOT_MOUNTED` (now tested); the quick start is whole functions that compile |
| 2.0.1 | 1.16.12 | `usbguard_mount`'s arguments are kept in the worker's slot, so a mount given up on no longer reads the caller's old stack when it comes back; says how long `usbguard_call`'s `arg` must live |
| 2.0.0 | 1.16.5 | `usbguard_can_free()` renamed `usbguard_ahbprot_open()` |
| 1.0.1 | 1.16.5 | A slow error with the drive still in is returned, not taken for a pull; d2x's give-up time decides a mount; a startup that fails on a pull is retried; this README and `examples/minimal` |
| 1.0.0 | 1.15.20 | The first version |
