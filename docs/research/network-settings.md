# The Wii's network connections: reading, editing, adding, removing

Research note (2026-12-24) for a network settings screen in HBC and a small
library behind it. Nothing here has been written to a Wii yet: what is still to
prove on hardware is in [Open questions](#open-questions).

**Short answer.** The Wii has exactly three connection slots, in one 7,004-byte
block that IOS's network manager (`/dev/net/ncd/manage`) reads and writes for
us. "Add" fills an empty slot, "remove" zeroes one, "edit" changes one. A new
connection can be tried before it is saved, and changing it should need no
restart of the Wii.

Evidence classes used below:
- **Menu**: read in the 4.3U Wii Menu's own code, in Ghidra (through ReVa) and
  in the [wii-ipl](https://github.com/koopthekoopa/wii-ipl) decompilation.
- **Source**: read in Dolphin's or libogc's source.
- **Inferred**: follows from the above, not seen happen.

## The commands

`/dev/net/ncd/manage`, `IOS_Ioctlv`. The block is always 0x1B5C bytes; the
result buffer is 0x20 bytes, and its first word is NCD's own error code, to be
checked as well as the ioctlv's return value. (Menu: `ExecConfigCommand`
0x81493170 and its callers.)

| No. | Vectors in, out | What it does | Nintendo's callers |
| --- | --- | --- | --- |
| 1 | 0, 1: result | Lock the Wi-Fi driver. The lock id is the **second** word | `NCDLockWirelessDriver` |
| 2 | 1, 1: id (4 bytes), result | Unlock it | `NCDUnlockWirelessDriver` |
| 3 | 0, 2: block, result | Get the **running** config | `NCDSetIfConfig`, `NCDGetCurrentIpConfig` |
| 4 | 1, 1: block, result | Set the **running** config; not saved | `NCDSetIfConfig`, `NCDSetIpConfig`, `NCDRestoreConfig` |
| 5 | 0, 2: block, result | Read the **saved** config (NAND) | `NCDReadConfig` |
| 6 | 1, 1: block, result | Write the **saved** config (NAND) | `NCDWriteConfig` |
| 7 | 0, 1: result | Link status, in the second word | `NCDGetLinkStatus` |
| 8 | 0, 2: result, MAC | The Wi-Fi MAC address | `NCDGetWirelessMacAddress` |

The saved config is `/shared2/sys/net/02/config.dat`. Any app may open that
file, but use commands 5 and 6: IOS owns the file and has its own copy in
memory. Put every buffer in MEM2, 32-byte aligned: a MEM1 buffer gave a wrong
MAC with command 8 on the bench Wii.

`IOS_Open` answers -6 for a few seconds after an IOS reload. Try again.

## The block

Offsets computed from Nintendo's types; the total comes to 0x1B5C.

| Offset | Size | Field |
| --- | --- | --- |
| 0x00 | 4 | Version, 0 |
| 0x04 | 1 | Medium in use: 0 none, 1 Wi-Fi, 2 wired |
| 0x05 | 1 | What WiiConnect24 may do: 1 send mail, 2 receive mail, 4 download |
| 0x06 | 1 | Link timeout (the Menu writes 0 when it makes a connection) |
| 0x07 | 1 | Unused |
| 0x08 | 3 x 0x91C | The three connections |

One connection:

| Offset | Size | Field |
| --- | --- | --- |
| 0x000 | 1 | Flags, below. 0 with no Wi-Fi settings = empty slot |
| 0x004 | 5 x 4 | IP address, netmask, gateway, DNS 1, DNS 2 |
| 0x018 | 4 | MTU, 0 = default |
| 0x01C | 8 | TCP and DHCP retry values, 0 |
| 0x024 | 0x148 | HTTP proxy: mode, login needed, server[256], port, user[33], password[33] |
| 0x16C | 0x148 | HTTPS proxy: the Menu writes a copy of the HTTP one |
| 0x2B4 | 0x50C | Proxy exceptions and browser proxy; the Menu's screens leave them 0 |
| 0x7C0 | 2 | Wi-Fi rate set, 0 |
| 0x7C2 | 1 | How it was set up: 0 by hand, 1 Nintendo USB Connector, 2 AOSS, 3 Rakuraku |
| 0x7C3 | 1 | Retry limit, 0 |
| 0x7C4 | 32 | SSID |
| 0x7E4 | 2 | SSID length |
| 0x7E8 | 2 | Security: 0 open, 1 WEP-64, 2 WEP-128, 4 WPA TKIP, 5 WPA2 AES, 6 WPA AES |
| 0x7EC | 2 | WPA: key length. WEP: key number, 0 |
| 0x7EE | 1 | WEP: 1 if the key was typed in hex |
| 0x7F0 | 64 | Key. WEP: the same key four times, 5 or 13 bytes each |

| Flag | Meaning |
| --- | --- |
| 0x01 | Wired (USB LAN adapter); clear = Wi-Fi |
| 0x02 | Automatic IP address (DHCP) |
| 0x04 | Automatic DNS |
| 0x10 | Use the proxy |
| 0x20 | Passed the connection test |
| 0x80 | The connection in use; one slot at most |

**Two places where Nintendo's code disagrees with other sources:**
- WiiBrew, Dolphin's `WiiNetConfig.h` and WiiXplorer have 0x02 and 0x04 the other way
  round. In the Menu, `setDHCPFlag` (0x813FA9CC) sets 0x02, and `checkDHCP_`
  (0x813FA1BC) sets 0x04 when both DNS addresses are empty. It only shows with
  automatic IP and manual DNS, a common setup for WiiLink's DNS.
- Dolphin has bytes 5 and 6 the other way round. The Menu keeps the
  WiiConnect24 permission at 5 (`adjustNWC24FlagEx_`, `stb r0,0x5(r31)`).

Setup methods 1 and 2 store other data at 0x7C4, so the Menu does not let you
edit those slots (`checkChangeEnable`). Do the same: offer only use, remove and
replace. Method 3 uses the same layout as by hand.

## What each action does

As the Menu does it (`iplNCDSetting.cpp`). Always read the whole block with 5,
change one slot, and write the whole block back with 6, so the other slots and
the WiiConnect24 byte are kept.

- **Add, by hand, Wi-Fi:** zero the slot, flags 0x06, then SSID, security, key.
- **Add, wired:** zero the slot, flags 0x07.
- **Edit:** change the fields, clear 0x20 and 0x80 (it has to be tested again).
  With automatic IP or DNS, zero the matching addresses.
- **Remove:** zero all 0x91C bytes.
- **Use:** set 0x80 on the slot, clear it on the others, and set byte 4 to 1 or
  2. The Menu only counts a slot as usable with 0x20 set too.
- **After any of these:** if no slot has 0x80, the Menu picks the first one with
  0x20; if there is none, byte 4 becomes 0.

## Making a change take effect

Commands 5 and 6 only touch the saved copy; 3 and 4 the running one. The Menu
never relies on a restart (`iplNetSetup.cpp`, `NCDRestoreConfig` 0x81492F38):

1. Close the network (`net_deinit`, `net_wc24cleanup`).
2. Lock WiiConnect24's sockets: `/dev/net/kd/request` ioctl 8 (32-byte result).
3. Command 4 with the new running config.
4. Unlock: ioctl 9. Unlock on every error path too.
5. Start the network again. Nintendo's start waits while the link status is 1
   (busy) and fails on 2 (none).

Ioctl 8 answering -22 means another user has the sockets, and -29 that KD is
still busy: try again. The Menu also pauses the WiiConnect24 scheduler while its
settings are open; `sdk/mboard` already does this (ioctls 2 and 3).

This gives a safer order than Nintendo's own screens:

1. Read the saved block (5) and keep it.
2. Put the new connection in the running config only (4) and start the network.
3. It works: set 0x20 and 0x80, write the block (6), read it back and compare.
4. It fails, or the user cancels: read the saved block and set it running
   (5, then 4). The NAND was never touched.

HBC already has the restart half: `tcp_restart` in `loader.c` closes and starts
the network under a watchdog. The running config would be set between
`tcp_net_deinit` and `net_init_async`.

## Finding networks

`/dev/net/wd/command`, opened in mode 3, ioctlv 0x100A. The Menu asks the driver
for its allowed channels, then scans once with 300 ms a channel into a 2,048-byte
buffer (`iplAPScanThread.cpp`). Each result has the SSID, signal, channel, and
the security information. Hidden networks need the SSID typed.

**Do not use libogc 3.1.0's `WD_ScanOnce` as it is.** `NCD_LockWirelessDriver`
returns the result's first word, which is the error code (0), not the lock id in
the second word. The unlock then sends id 0, so the driver should stay locked
until IOS is reloaded (Inferred; the wrong word is confirmed in the compiled
library HBC links). It also ignores errors from the lock and the scan.

The Menu names a network's security from its **group** cipher. A WPA/WPA2 mixed
router with a TKIP group cipher is then saved as WPA TKIP. We can read the
pairwise ciphers instead and choose WPA2 AES when it is offered; whether IOS
joins such a router in mode 5 is a hardware test.

## What the screen must check

- **SSID:** 1 to 32 bytes, not characters.
- **WPA key:** 8 to 63 characters, or exactly 64 hex digits, stored as typed.
- **WEP key:** 5 or 13 characters, or 10 or 26 hex digits, stored as bytes.
- **Proxy:** server up to 255 of letters, digits, `-`, `.`, `_`, no leading or
  double dot; user and password up to 32 printable characters.

- **MTU:** 0, or 576 to 1500 (WiiBrew's range; not found in Nintendo's code).
- **The router:** 2.4 GHz b/g, open, WEP, WPA or WPA2 with a password. WPA3-only
  and 5 GHz networks cannot work, so say so instead of failing
  ([Nintendo's support page](https://en-americas-support.nintendo.com/app/answers/detail/a_id/498/p/604/c/871)).

Keys are stored as plain text. Never print them in a log, a screenshot or a
backup on the SD card without asking.

## What other homebrew does

- [Wii Network Config Editor](https://github.com/Bazmoc/Wii-Network-Config-Editor)
  writes the file itself, only slot 1, marks it tested without testing, and
  needs a restart. One user
  [reported](https://github.com/Bazmoc/Wii-Network-Config-Editor/issues/3)
  broken Wi-Fi until a factory reset; its author disputes the cause.
- [Offline Network Enabler](https://www.wiibrew.org/wiki/Offline_Network_Enabler)
  also writes the NAND, and offers an IOS reload to apply it.
- No tool was found that uses commands 4 and 6, or that tries a connection
  before saving it. WiiBrew documents
  [the commands](https://wiibrew.org/wiki//dev/net/ncd/manage) and
  [the file](https://wiibrew.org/wiki//shared2/sys/net/02/config.dat).

## The plan

1. **`sdk/netcfg`**, plain C with no drawing: load, save, add, edit, remove, use,
   check, scan, try, restore. The block editing is pure code, so host tests can
   cover it, with a made-up block and no real keys.
2. **Dolphin** for the screens: it implements 3 to 8, but 4 changes nothing and
   the link is always "wired", so it proves saving, not joining. It writes no
   answer for KD ioctls 8 and 9: zero the result buffer first.
3. **A test app on the bench Wii**, in the order below.
4. **The HBC screen:** three slots with their state, Find networks, `sdk/kbdui`
   for the key, Try, Save, Use, Remove. Last, an `hbc.py` command.

## Open questions

`tests/apps/netprobe` answers 2 (`apply`) and 3 (`scan`); see
[wifi-joins.md](wifi-joins.md).

Each needs the bench Wii. The test app must log to the SD card: it cuts its own
network link, and it must put the saved config back by itself.

1. Does command 5 then 6 with an unchanged block leave the same bytes?
2. Does command 4 switch networks without an IOS reload? The Menu's code relies
   on it, but nobody here has watched it from a homebrew app.
3. Does a scan drop a live connection, and does the fixed unlock work?
4. Automatic IP with manual DNS (0x02 without 0x04): does IOS use our DNS?
5. A WPA2 router with a TKIP group cipher: does mode 5 join?
6. vWii: does it use this file, or the Wii U's own settings?
