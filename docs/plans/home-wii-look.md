# HOME menu: an optional Wii look (plan, not started)

Status: approved idea (Q10), build deferred (Q12, 2026-12-06). For a later session.

## Goal

Pressing HOME in HBC shows HBC's own overlay (sdk/hbc_agent). Optionally, it
can look like the Wii's own HOME Menu instead, drawn from Nintendo's art that
the user's own Wii provides. HBC never ships that art.

Rules already decided (Q10):

- Off by default. On only by a deliberate setting: `sd:/wiimenu/home.cfg`
  containing `look = wii`.
- Only with the art on the SD card, under `sd:/wiimenu/home/`.
- Any failure (no file, missing or broken art, out of memory) falls back to
  today's look, silently except for a log line. HOME must never break.

## Steps

1. **Get the art onto the card.** Extend HOME > HBC > Save Wii Menu art
   (`miires_save`, channel/channelapp/source/miires.c) to also copy the HOME
   Menu library's data from the NAND's shared contents (the HomeButton
   archive: layout, animations, textures, per-language text pictures) into
   `sd:/wiimenu/home/`, as it already does for the Mii and keyboard art.
   Copy the files as they are; decode on the Wii, never on a PC.
2. **Read the setting.** A tiny parser for `sd:/wiimenu/home.cfg`
   (`key = value` lines, unknown keys ignored), read once at start.
3. **Decode once.** At start (or on the first HOME press), decompress and
   load the layout with sdk/lytgx, which already draws the Menu's keyboard
   layouts, and its textures with sdk/wiifmt. Keep the result in MEM2. On
   any error, free everything and keep today's look.
4. **A second look in the overlay.** `ov_theme` (sdk/hbc_agent/ov_draw.h)
   only holds fonts and the pointer today. Add a "look" choice to the
   overlay: today's drawing, or a lytgx-drawn one with the Wii's bars,
   buttons and animations. The overlay's items and actions stay the same.
   Only the drawing changes, so every HOME item keeps working in both looks.
5. **Tests.**
   - Host: the config parser; the fallback path with missing or truncated
     art (synthetic files, no Nintendo data in git).
   - Dolphin: HOME opens and closes in both looks.
   - devwii: the same, plus a pull of the SD card mid-run showing the
     fallback.

## Where the research is

The HOME Menu's data was surveyed from the dev Wii's NAND (2026-11-22). The
notes and render tools are kept off-repo with the other Wii Menu research,
under the shared Wii research folder's `wii-menu/home/` (see its README).
They cover:

- the two HomeButton versions;
- their 40 animations;
- the per-language text pictures;
- the sounds;
- a renderer that already draws the opened HOME Menu.

## Open questions for that session

- Which HomeButton version to use (2 or 3), and whether the language follows
  the Wii's setting.
- Sounds and the remote speaker: in scope, or the look only?
- Memory: the art's decoded size against HBC's MEM2 budget.
