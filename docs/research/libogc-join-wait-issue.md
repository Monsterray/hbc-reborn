## Bug Report

### What's the issue you encountered?

`net_init_chain` in `libogc/network_wii.c` asks IOS for the address (`IOCTL_SO_GETHOSTID`) 100 times, 100 ms apart, after `IOCTL_SO_STARTUP` (`MAX_IP_RETRIES`). When no address is there after those 10 s it closes `/dev/net/ip/top` and returns `-ETIMEDOUT`.

On a real Wii a Wi-Fi join that works can take longer than that. I measured ten joins, each after an IOS reload, with a test app that makes the same IOS calls as `net_init` (it also reads the network settings first and polls the link status) and then keeps asking for the address instead of giving up:

| Round | 1 | 2 | 3 | 4 | 5 | 6 | 7 | 8 | 9 | 10 |
|---|---|---|---|---|---|---|---|---|---|---|
| Seconds to an address | 2.2 | 4.5 | 10.3 | 4.2 | 24.0 | 6.6 | 4.2 | 4.4 | 9.4 | 15.7 |

All ten got an address from one start. Three came after libogc's limit (10.3 s is at the edge). In rounds 5 and 10 the NCD link status said "Wi-Fi up" for the whole wait; I have no recording of the DHCP traffic. In four rounds the link status dropped to "Wi-Fi down" during the join and came back by itself within about 4 s.

What a user sees: an app that calls `net_init()` or `net_init_async()` once reports "no network" on a Wii whose network works. `if_config()` hides it by calling `net_init()` up to 32 times in all, but each try closes the handle and starts the sockets again.

### How can the issue be reproduced?

1. On a Wii with a Wi-Fi connection set up, reload IOS and call `net_init()` once.
2. Note the result and the time it took. Repeat.

One `net_init()` per IOS reload, stock libogc 3.1.0 against the same library with a longer wait (60 s in that test build), alternating:

| Run | Stock libogc | Longer wait |
|---|---|---|
| Wii A, day 1 | 5 of 7 joined, 2 x `-ETIMEDOUT` after about 14.6 s | 6 of 7 joined (slowest 13.9 s); 1 got no address in 60 s |
| Wii A, day 2 | 1 of 2 joined, 1 x `-ETIMEDOUT` after 13.9 s | 1 of 1 joined, after 21.7 s |
| Wii B, day 3 | 10 of 10 joined, 4.0 to 6.4 s | 10 of 10 joined, 4.1 to 6.4 s |

So it depends on the day: on days 1 and 2 some joins took longer than 10 s, on day 3 every join took 4 to 6 s and the limit made no difference. A longer wait also does not fix every failure (one start got no address in 60 s).

### Environment?

- What host OS are you using? Windows 11, devkitPro's msys2 shell.
- Official release or unofficial/self-compiled build: official libogc 3.1.0 from pacman with devkitPPC for the stock runs. The "longer wait" runs used the same 3.1.0 with only `network_wii.o` rebuilt.

### Additional context?

- Two Wiis, apps running on IOS58 v6175, Wi-Fi on a UniFi AC Pro access point (channel 11).
- `network_wii.c` is the same in v3.1.0 and on master.
- Not measured: whether the restart after the timeout makes a join slower or lose it, and how common joins over 10 s are on other access points.
- I will open a pull request with a longer wait.
