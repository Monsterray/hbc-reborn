# Using the channel

Features of the channel itself, for the person holding the Wii Remote.

## App picker navigation

Hold a D-pad direction to repeat movement in the app picker. In Options
(1), **Grid edges: Turn page** makes Left and Right at an edge switch
pages, keeping the same row where possible. **Wrap rows** keeps the original
movement between rows. Clickable page arrows remain available for pointer
users. The choice is saved with the channel's settings.

## App badges

Options (1) > **App badges: On** marks apps in the list and the grid with a
pill in the tile's top-right corner: a blue **New** on an app you have never
run from HBC, and an amber **Updated** (with a bar along the tile's top edge)
on one whose `boot.dol`, `boot.elf`, `meta.xml` or `icon.png` changed, in
size or date, since you last ran it.

A launch from HBC's own app list or app page records a run and clears the
badge, and so does `hbc.py send` or `run` of an installed app's own
`apps/NAME/boot.dol` (or `boot.elf`) on the SD card when the bytes sent are
exactly the file in that folder. Any other upload, or an app started some
other way, does not. A change of `meta.xml` that only sets or removes its
`<sort_id>` (the Custom order, `hbc.py order`) is not an update.

HBC keeps the record on the device the apps are on, one text file each:
`sd:/hbc/apps_seen.txt` for apps on the SD card, `usb:/hbc/apps_seen.txt` for
a USB drive (and likewise for the other devices). It has a line for each app:
the app's folder name, a tab, then the size and modified time of the four
files (for `meta.xml`, a hash of its text without `<sort_id>` and without the white
space around tags, `h:` and 8 hex digits):

    Wii64	boot.dol=1318128@1762104532 boot.elf=- meta.xml=h:3b38b081 icon.png=9211@1762104532

A line from before 1.16.1 has `meta.xml=412@1762104532` (size and time): that
file is judged by size and time until the app's next run rewrites the line.

The file is read once when the list is scanned, and written only when
something changed: a launch, or apps that were removed. It is never written
to the Wii's NAND. Delete it to mark every app on that device as new again.
If the device is read-only or fails, the badges simply do not persist. With
badges off (the default) HBC neither reads nor writes the file, so turning
them on for the first time shows every app as new.

The theme decides how the badges look. HBC's own theme draws a blue "New"
pill and an amber "Updated" one, with an amber light along an updated app's
top edge. Another theme can change their colours, corner and size, or draw
its own pictures instead, such as a dot ([making a theme](themes.md#app-badges)).

## Your own app order

Options > Sort applications by: **Custom** lists apps by the `<sort_id>`
number in their `meta.xml`, lowest first. Apps without one follow, by name,
and apps with the same number go by name. Any whole number works, negative
too:

```xml
<app version="1">
  <name>WiiXplorer</name>
  <sort_id>10</sort_id>
  ...
</app>
```

Edit the files on the card, or let `hbc.py order` do it from the PC:

```sh
python3 tools/hbc.py order sd:/apps                                # the order now
python3 tools/hbc.py order sd:/apps wiixplorer usbloader_gx nintendont
```

The second gives those three 10, 20 and 30 and leaves the rest as they are;
steps of 10 leave room to put an app between two others by hand. An app's
update that brings its own `meta.xml` drops its number, so run `order`
again afterwards.

## The HOME menu

HOME opens HBC's overlay, the same one apps built with
[sdk/hbc_agent](../sdk/hbc_agent/README.md) get. Its **HBC** page shows the
version, the IOS and the network, and has these buttons:

| Button | What it does |
| --- | --- |
| About | HBC's about screen |
| Launch BootMii | BootMii, when it is installed as an IOS |
| Exit to System Menu, Shutdown | Leave HBC, saving its settings first |
| Priiloader menu | Priiloader's menu (the System Menu on a Wii without Priiloader) |
| Restart network | Stop and start the network, for a Wii that lost it |
| Save Wii Menu art | Copy the Wii Menu's Mii faces and bodies, pointer, software keyboard, system font, keyboard dictionaries and globe to `sd:/wiimenu`, for apps (and HBC's own avatar and keyboard) to use; the files are Nintendo's: keep them on your own card. `hbc.py mii-faces` does the same from the PC ([details](hbc-py.md)) |
| Mii playground | Your Mii on the whole screen: moves, poses and faces; pick it up with the pointer |
| Keyboard playground | The Wii Menu's software keyboard ([sdk/kbdui](../sdk/kbdui/README.md)), drawn from the art Save Wii Menu art copied |
