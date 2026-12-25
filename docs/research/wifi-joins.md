# Why a Wii does not join its Wi-Fi, and how to watch it

Research note (2026-12-24). The hardware run of the test app is still to come;
what is proved so far, and by what, is marked.

**Short answer.** At least two different faults look the same from the PC:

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
  - HBC tries again for 30 s in all, then waits 2, 4, ... 32 s between tries.
    All of these are in the same IOS.
  - Whether IOS would still get an address after libogc's 10 s is not known:
    netprobe keeps waiting to find out.
- Every app launch and every return reloads IOS, so each is a new join. A bench
  day makes hundreds of them, which gives either fault many chances. The
  reporter's last idea (2026-12-10), apps with `<no_ios_reload/>` and
  `<ahb_access/>`, avoids joins instead of fixing them.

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

1. The 10 `watch` rounds on a dev Wii, then more until one fails.
2. A failing round next to an access point recording.
3. For A: the same Wii on another access point or channel, or on a LAN adapter.
4. Only then change HBC: a longer wait, or one IOS reload when link 5 has no
   address and a restart did not help. PR 22's limits still apply
   ([history 1.14](../history/1.14.md)): a network that never works must not
   reload HBC again and again.
