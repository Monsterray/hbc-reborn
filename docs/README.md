# Documents

Every document in hbc-reborn, by who it is for. Start with the
[README](../README.md); the SDKs each have their own README in
[sdk/](../sdk/README.md).

## Using the channel

| Document | What it covers |
| --- | --- |
| [using-hbc.md](using-hbc.md) | The app picker, app badges, your own app order |
| [themes.md](themes.md) | Making a theme: every picture and `theme.xml` setting, app badge styles, the default theme as a pack |
| [README: installing](../README.md#installing-the-channel-on-a-wii) | Installing the WAD, and replacing the original Homebrew Channel |

## Writing apps

| Document | What it covers |
| --- | --- |
| [hbc-py.md](hbc-py.md) | Every `hbc.py` command, seeing your app's output, a typical loop |
| [devnet.md](devnet.md) | The developer network's wire format, for other tools |
| [sdk/README.md](../sdk/README.md) | The SDKs: network log, in-app agent, speaker, slot light, Message Board, Miis, USB guard, the Wii's file formats and layouts, the software keyboard |
| [mboard/](mboard/README.md) | The Message Board library in depth: every call, the files, the proof on a Wii |
| [mii/](mii/README.md) | Miis: the data, the database, a Mii in a message |
| [wii-system-font.md](wii-system-font.md) | The Wii's system font: what is in it and how an app gets and draws it |
| [usbguard in USB Loader GX](../sdk/usbguard/USBLOADERGX.md) | The plan for USB Loader GX to adopt sdk/usbguard |

## Contributing

| Document | What it covers |
| --- | --- |
| [CONTRIBUTING.md](../CONTRIBUTING.md) | Building, every test and what it needs, the rules for changes |
| [AGENTS.md](../AGENTS.md) | The rules for agents, and the project skill |
| [review.md](review.md) | The review plan and the open items |
| [history/](history/) | Each release's findings and hardware results |
| [CHANGELOG.md](../CHANGELOG.md) | One line per version |
| [tools/README.md](../tools/README.md) | Every tool and what it does; one-off research scripts in [tools/research/](../tools/research/README.md) |
| [tests/README.md](../tests/README.md) | Every test, by where it runs, with what it covers |
| [tools/wiki.py](../tools/wiki.py) | Builds the GitHub wiki from the README, these guides and the SDK READMEs; edit the files here, never the wiki |
| [plans/](plans/) | Plans in progress: [the November 2026 reorganization](plans/2026-11-reorg.md), [sdk/mii's standard drawing (old, partly done; not the 2.0.0 release)](plans/mii-sdk-2.md), [sdk/wc24](plans/wc24.md), [an optional Wii look for the HOME menu (not started)](plans/home-wii-look.md) |

## Research

Notes on how the Wii works, with their sources. They explain the code; they
are not instructions.

| Document | What it covers |
| --- | --- |
| [mboard/play-log.md](mboard/play-log.md) | How the Wii Menu records play time |
| [mboard/storage.md](mboard/storage.md) | How a Message Board message is stored, and what sets its sender, icon and contents |
| [mii/bodies.md](mii/bodies.md) | The Mii Channel's bodies |
| [mii/rendering.md](mii/rendering.md) | How the Wii draws Miis |
| [research/return-path.md](research/return-path.md) | HBC's reload stub and the return path to an installed channel |
| [research/channel-forwarder.md](research/channel-forwarder.md) | Every Wii channel forwarder found, what the System Menu offers a channel, and a phased plan for one universal forwarder |
| [slotled/RESEARCH.md](../sdk/slotled/RESEARCH.md) | What is still to find out about the disc-slot light (help wanted) |
| [research/ios-tcp.md](research/ios-tcp.md) | IOS's TCP stack on real Wiis: the 2.5-minute outage, send/close/poll quirks, ideas for a networking cIOS |
| [research/wifi-joins.md](research/wifi-joins.md) | Why a Wii does not join its Wi-Fi: the two faults seen, what gives up when, the netprobe test app, and wired ways to watch it |
| [research/libogc-join-wait-upstream.md](research/libogc-join-wait-upstream.md) | Drafts of the libogc issue and pull request for its 10 s address wait; not posted |
| [research/network-settings.md](research/network-settings.md) | The Wii's three network connections: the format, IOS's commands, how to add, edit, remove, try and apply one |
| [design/wii-remote-icons.svg](design/wii-remote-icons.svg) | Wii Remote icon designs |
