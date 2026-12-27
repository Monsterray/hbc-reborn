# Why a Wii does not join its Wi-Fi, and how to watch it

Research note (2026-12-24). What is proved so far, and by what, is marked.

**Short answer.** On lrwii every one of 10 joins worked, but 3 took longer than
the about 10 s libogc waits: libogc gives up on joins that would have worked.
Two worse cases, where no address ever came, are also reported:

| | Link (NCD) | Address | Seen by |
| --- | --- | --- | --- |
| A. The access point passes nothing on | probably up | none | one recording of the dev Wii over the air |
| B. The Wii's link drops after the join | down (4) | none | [issue 27](https://github.com/Monsterray/hbc-reborn/issues/27), two of the reporter's Wiis |

`tests/apps/netprobe` tells them apart. Interference is not ruled out as a
trigger, but neither piece of evidence points to it.

## The evidence

- **A, one recording** (bench notes, `WIFI-FINDINGS.md`, by another agent,
  2026-12-24; not repeated here). The dev Wii logged in to the access point
  (UniFi AC Pro, channel 11) with the right key and sent 4 valid DHCP requests.
  The access point confirmed each on the air, but the router never got them.
  Then the Wii had no address and stayed silent. Frames that are confirmed on
  the air were not lost to interference.
- **B, the reporter's log of 375 network starts.** After an app's IOS reload
  the link goes down about 60 ms after the start, and a new start in the same
  IOS never helped; a fresh IOS did. A fixed address did not help, so B is not
  DHCP. He first blamed the installed cIOS (HBC runs on IOS58, not on a cIOS)
  and later withdrew that. 40 rounds on our Wiis on 2026-11-13 did not show B.
- **What gives up** (read in the source):
  - libogc's `net_init` asks for the address 100 times, 100 ms apart, then
    closes the network with `-ETIMEDOUT`: about 10 s after the socket start-up.
  - HBC up to 1.16.13 tries again for 30 s in all, then waits 2, 4, ... 32 s
    between tries. All of these are in the same IOS.
  - IOS itself goes on after libogc's 10 s and can still get an address (below).
- Every app launch and every return reloads IOS, so each is a new join. A bench
  day makes hundreds of them, which gives either fault many chances. The
  reporter's last idea (2026-12-10), apps with `<no_ios_reload/>` and
  `<ahb_access/>`, avoids joins instead of fixing them.

## Ten joins on lrwii (2026-12-24, netprobe `watch`)

Bench job 20261224-165347-c0317f, IOS58, WPA2 AES, automatic IP. Each round is
a fresh IOS. Times are from the end of the socket start-up.

| Round | Address after | What the link did |
| --- | --- | --- |
| 1 | 2.2 s | up at 1.9 s |
| 2 | 4.5 s | up, down at 0.05 s, up at 1.9 s |
| 3 | **10.3 s** | as 2, then down again 5.9-7.8 s |
| 4 | 4.2 s | up, down at 0.05 s, up at 3.6 s |
| 5 | **24.0 s** | up the whole time |
| 6 | 6.6 s | up the whole time |
| 7 | 4.2 s | up the whole time |
| 8 | 4.4 s | up at 1.9 s |
| 9 | 9.4 s | up at 1.9 s, down 5.8-7.8 s |
| 10 | **15.7 s** | up the whole time |

- **Nothing was lost by waiting.** All 10 got an address in one start, and none
  dropped in the 15 s after it. Rounds 3, 5 and 10 were past the 10 s mark; 3 only
  just, so libogc might still have caught that one.
- **A link that drops during a join is normal here.** Issue 27's pattern (up for
  50 ms, down, up at about 1.9 s) is in rounds 2-4, and IOS recovered alone.
- **The slow part is the address, not the link.** In rounds 5 and 10 the link was
  up throughout. That fits DHCP requests getting lost, as in fault A, but this
  log cannot show it.
- `agent_ip()`'s second handle gave the same address in all 10.
- Not shown: whether libogc's restart after its limit makes a join slower or
  loses it. One Wii, one access point, one evening.

## netjoin: waiting longer than libogc

[`sdk/netjoin`](../../sdk/netjoin/README.md) makes libogc's IOS calls on its own
handles, waits up to 60 s for the address, then calls libogc's
`net_init_async()`, which finds it at once. HBC, hbc_agent and hbc_netlog start
the network with it. HBC stays on libogc 3.1.0; a fix for libogc itself is
separate work. With libogc's limit out of the way, HBC no longer closes and
reopens the network every 10 s of a slow join.

On a Wii (lrwii, 2026-12-25) the first version hung at the link status in 7 of
7 rounds: its ioctlv vector shared a cache line with its lock (fixed in
278b2d7; [1.16.14](../history/1.16.md)). One round of the fixed one joined
after 22.5 s, where stock libogc gave up. What more rounds must show:

| Question | Where to look |
| --- | --- |
| Is the second start-up (WiiConnect24's and the sockets') harmless after ours? | `join netjoin`: step 11 (libogc's start) short and with no error, "a socket: works", "the address stayed" |
| Does it join where libogc gives up? | the table: `libogc` with "no" rounds, `netjoin` without |
| Does it cost anything on a quick join? | the medians |
| Can the network start again after a stop? | HBC's Restart network, and "stop: 0" |

netjoin 1.1.0 allows WiiConnect24's start-up 60 s, where 30 s called one of 10
joins on devwii hung (2026-12-26), and `netjoin_lost()` tells of an address that
went away. Since a start in the same IOS has not cured a drop-off, HBC 1.16.15
reloads itself once after two failed starts or a hang
([devnet.md](../devnet.md#a-network-that-does-not-start)); not yet seen on a Wii.

## The slow HOME menu while the Wii joins

Found and fixed in hbc_agent 1.1.8. libogc's `net_gethostip()` sleeps 100 ms up
to five times while there is no address. The overlay called it every frame, so
it drew under 2 frames a second from the socket start-up until the address
came, and again after a lost link. `agent_ip()` asks once and never sleeps.
HBC's own HOME menu uses the same overlay. (Read in the source; the speed on a
Wii while it joins has not been measured.)

## The test app

`tests/apps/netprobe` makes libogc's IOS calls itself, each with a time limit
and a time stamp, and logs every change of the link and the address.

| Mode | What it does | Unattended |
| --- | --- | --- |
| `watch` | joins, waits up to 60 s, then once more in the same IOS | yes |
| `join libogc` or `join netjoin` | starts the network once as an app does, then tries a socket | yes |
| `info` | shows the running and saved settings, without names or keys | yes |
| `scan` | lists the 2.4 GHz networks by channel, then joins | no: new IOS calls |
| `apply` | sets a saved slot running and joins with no IOS reload, then restores | no: new IOS calls |

No mode writes the NAND. The log goes to the TV, `sd:/netprobe/result.txt` and a
USB Gecko in either slot. A scan's log holds the neighbours' network names:
keep it out of git.

    make -C tests/apps/netprobe
    python tests/dolphin/dolphin_netprobe.py
    wiibench.py add --wii dev --name netprobe --timeout 2400 --cwd REPO -- \
        python tests/wii/wii_netprobe.py --rounds 10

`wii_netprobe.py --rounds 20 join` takes the two starts by turns and prints a
table. To compare a patched libogc, build with `LIBOGC_INC` and `LIBOGC_LIB`
(the Makefile says how) and run `join libogc`.

Read a failed round so:

| Log | Means |
| --- | --- |
| link 5, no address | A: look at the access point and the router's DHCP log |
| link 4 | B: the join itself; needs a recording over the air |
| address after more than 10 s | libogc gives up too early: wait longer |
| start 2 joins | a restart in the same IOS is enough |
| "IOS did not answer" | IOS is stuck; only a reload helps |

## A wired view of the Wii

A wire shows what the program on the Wii sees, live, while the Wi-Fi is down. It
cannot show what happens inside IOS or on the air.

| Link | Works while Wi-Fi is down | Works if IOS hangs | Notes |
| --- | --- | --- | --- |
| **USB Gecko type, memory card slot B** (Wiis with GameCube ports) | yes | yes | netprobe sends to it, and so does HBC in a debug build (`DEBUG_APP`), not in a release. Checked in Dolphin only. The original is no longer sold; a [USB-C remake](https://store.webhdx.dev/products/usb-gecko-type-c-debugging-tool-for-gamecube-wii) was listed at $59.95, sold out |
| **[pico-gecko](https://github.com/buddyjojo/pico-gecko)**: a Raspberry Pi Pico in the slot | yes | yes, if it works | Cheap, needs wiring; not tried with libogc |
| **Pico or FTDI serial on a USB port** | yes | no | Any Wii; needs a small driver, none found |
| **Test points DEBUG0-7** ([WiiBrew](https://wiibrew.org/wiki/Hollywood/GPIOs)) | yes | probably | Soldering, and IOS must give up the pins |
| **Wii LAN adapter** | it replaces the Wi-Fi | no | Not for watching Wi-Fi, but it takes the access point out of bench runs. Stock IOS [knows only the original AX88772](https://github.com/Hi5Glaceon/vWii-Wii-Ethernet-Patcher), so many cheap ones fail |

The other half is a recording at the access point: one of the air (monitor
mode) and one of its cable side, at the same moment. For fault A that is what
shows where the DHCP request is lost.

## Next

1. netjoin compared round by round with libogc's start on a Wii.
2. A failing round next to an access point recording.
3. For A: the same Wii on another access point or channel, or on a LAN adapter.
4. For a join that still fails: one IOS reload when a restart did not help. PR 22's limits still apply
   ([history 1.14](../history/1.14.md)): a network that never works must not
   reload HBC again and again.
