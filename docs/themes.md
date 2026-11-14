# Making a theme

A theme changes how HBC looks: its pictures, its fonts and their colours, the
progress bar, and the app badges. It is one `theme.zip` with a `theme.xml` and
the pictures it replaces. Anything a theme leaves out comes from HBC's own
theme, Dark Water by drmr.

## Start from the default theme

Each release has `hbc-reborn-X.Y.Z-default-theme.zip`, HBC's own theme as a
pack. Or build it from this repository:

```bash
python tools/make_theme_pack.py
```

That writes, in `channel/channelapp/dist/`:

- `theme.zip`: every picture a theme can replace, a `theme.xml` that sets
  every value to its default with a comment on each, and a `README.txt`.
- `hbc-reborn-X.Y.Z-default-theme.zip`: the SD card layout,
  `apps/hbc-reborn-default-theme/` with that `theme.zip` and a `meta.xml`.
  Choosing it in HBC goes back to the default after another theme.

Unzip `theme.zip`, change what you want, delete what you don't change, and
zip the rest again.

## Phosphor: one theme, any colour

Phosphor is an old terminal: a dark screen with scanlines, framed boxes, a
lit frame for the focus, block icons, and `[NEW]` / `[UPD]` app badges
(`<style>image</style>`). Every picture is drawn by a script from one colour,
so each phosphor is a whole theme:

```bash
python tools/themes/phosphor.py                           # green, amber, white, cyan, plasma
python tools/themes/phosphor.py --rgb ff40c0 --name pink  # any other
```

It writes `channel/channelapp/dist/phosphor/<colour>/theme.zip` and an SD
card zip for each (`apps/phosphor-<colour>/`). It needs Pillow
(`pip install -r requirements.txt`).

![Phosphor in green, amber, white, cyan and plasma: the app list, the grid and Options](design/phosphor-themes.png)

The script is also an example of a theme made in code: it takes the list of
pictures and their sizes from `theme.c`, so it stops with an error when a
later HBC adds a picture it does not draw. One lesson from it: HBC writes a
chosen Options button (Name, Wrap rows, On) in the `button` font on the
plain `button` picture, the same font as the focused button. Inverse-video
focus, with dark text, leaves those chosen buttons blank.

## Install and try a theme

- Put it on the SD card or USB drive as `apps/<your theme>/theme.zip`, with a
  `meta.xml` and `icon.png` beside it like any app. It shows in the app list;
  choosing it applies it at once and keeps it in the Wii's NAND, so it stays
  after the SD card is gone.
- Or send it straight to HBC from the PC: `python tools/hbc.py send theme.zip`
  ([hbc.py](hbc-py.md)). That is the quickest way to try a change.

HBC refuses the whole `theme.zip`, and keeps the theme it has, when:

- a file is in a folder: everything goes at the top of the zip;
- a file is not `theme.xml`, a `.png` picture, a `.ttf` font or a `.txt`
  file;
- there is no `theme.xml`;
- the zip is over 20 MB, or a file in it is encrypted.

HBC skips, rather than refuses, a picture of the wrong size or one it does
not know (it uses its own for it), so a theme made for a later HBC still
installs. HBC before 1.16.2 refuses a theme with any picture not listed
here, such as the badge pictures. Check sizes on the PC: a wrong one is the
usual reason a picture "does not show".

## Pictures

PNG, any colour type; transparency works. Each must be exactly this size.
Wide (16:9) TVs use `background_wide.png` when the theme has it.

| File | Size | What it is |
| --- | --- | --- |
| `background.png` | 640 x 480 | The background. `background_wide.png`: 852 x 480 for 16:9 |
| `bubble1.png`, `bubble2.png`, `bubble3.png` | 64 x 64 | The bubbles that rise behind the menu |
| `apps_previous.png`, `apps_previous_hover.png` | 64 x 64 | The previous page arrow; `_hover` while pointed at |
| `apps_next.png`, `apps_next_hover.png` | 64 x 64 | The next page arrow |
| `icon_usbgecko.png`, `icon_usbgecko_active.png` | 32 x 32 | USB Gecko: present, and in use |
| `icon_network.png`, `icon_network_active.png` | 32 x 32 | Network: off, and HBC listening |
| `throbber.png` | 64 x 64 | The spinner while HBC is busy; it turns |
| `dialog_background.png` | 520 x 360 | Every dialog's panel |
| `dlg_info.png`, `dlg_confirm.png`, `dlg_warning.png`, `dlg_error.png` | 32 x 32 | A dialog's icon, by kind |
| `button.png`, `button_focus.png` | 340 x 48 | A wide button; `_focus` when chosen |
| `button_small.png`, `button_small_focus.png` | 200 x 48 | A dialog button |
| `button_tiny.png`, `button_tiny_focus.png` | 132 x 48 | A small button (Options) |
| `apps_list.png`, `apps_list_hover.png` | 432 x 64 | An app in the list view; `_hover` when chosen |
| `apps_grid.png`, `apps_grid_hover.png` | 144 x 64 | An app in the grid view |
| `progress.png` | 400 x 112 | The transfer progress bar's frame |
| `content_arrow_up.png`, `content_arrow_down.png` | 32 x 8 | Scroll arrows in a long text |
| `remote_upright.png`, `remote_sideways.png` | 56 x 56 | Shown as a Wii Remote turns: how HBC reads it |
| `badge_new.png`, `badge_updated.png` | 64 x 32 | App badges, only with `<badges><style>image</style>` (below) |

The HBC logo and the About picture are not themeable.

## theme.xml

Every element is optional. A colour is four elements from 0 to 255, alpha
last (255 is solid):

```xml
<font_color><red>255</red><green>255</green><blue>255</blue><alpha>255</alpha></font_color>
```

| Element | What it sets | Default |
| --- | --- | --- |
| `<theme langs="ja,ko,zh">` | The root. `langs` lists the languages the theme's fonts can show: `ja` Japanese, `ko` Korean, `zh` Chinese. On a Wii set to one of those, HBC shows its text in that language only when the theme lists it, and in English otherwise (the built-in Droid Sans has none of them) | none |
| `<description>` | The theme's name and author, in the About dialog. At most 64 characters | `Dark Water by drmr` |
| `<font_color>` | The text colour of every font that does not set its own | white |
| `<progress_gradient>` | The progress bar's fill: `<upper_left>`, `<upper_right>`, `<lower_right>`, `<lower_left>`, a colour each. Give all four, or it is ignored | `c8e1ed` above, `183848` below |
| `<font>` | A font: `<file>` (a `.ttf` in the zip), `<size>` (pixels) and `<color>`. Without `target` it sets every font; with `target="appname,appdesc"` it sets those | see below |
| `<badges>` | How app badges look (below) | a pill, top right |
| `<badge_new>`, `<badge_updated>` | The badge colours: `<fill>` and `<text>` | below |

Font targets, and their built-in size (Droid Sans; **bold** in bold):

| Target | What | Size |
| --- | --- | --- |
| `label` | Labels and headings | **16** |
| `dlgtitle` | A dialog's title | **20** |
| `memo` | Long text: descriptions, messages | 16 |
| `appname` | An app's name in the list | **20** |
| `appdesc` | An app's short description | **16** |
| `button` | A chosen button's text | **20** |
| `button_desel` | Other buttons' text | 20 |
| `hint` | Small print | 13 |
| `badge` | The badge pills' text. A `<font>` without a target does not change its size | **12** |

## App badges

With Options > App badges on, HBC marks apps that are new (never run from
HBC) and apps that changed since their last run ([using HBC](using-hbc.md)).
The theme decides how they look. These need HBC reborn 1.16.2 or later; an
older HBC ignores `<badges>`, and refuses a theme with `badge_new.png` or
`badge_updated.png` in it.

```xml
<badges>
  <style>pill</style>          <!-- pill or image -->
  <glow>yes</glow>             <!-- yes or no (true/false, 1/0) -->
  <corner>top_right</corner>   <!-- top_right, top_left, bottom_right, bottom_left -->
  <inset>8</inset>             <!-- pixels from that corner, 0 to 32 -->
</badges>
<badge_new>
  <fill><red>79</red><green>163</green><blue>224</blue><alpha>255</alpha></fill>
  <text><red>6</red><green>42</green><blue>68</blue><alpha>255</alpha></text>
</badge_new>
<badge_updated>
  <fill><red>232</red><green>176</green><blue>74</blue><alpha>255</alpha></fill>
  <text><red>58</red><green>38</green><blue>4</blue><alpha>255</alpha></text>
</badge_updated>
```

- **`pill`** (the default): HBC draws "New" or "Updated", translated, on a
  rounded pill in the `<fill>` colour, with the text in the `<text>` colour
  and the `badge` font. Defaults: New `#4fa3e0` on `#062a44`, Updated
  `#e8b04a` on `#3a2604`.
- **`image`**: HBC draws the theme's `badge_new.png` and `badge_updated.png`,
  64 x 32 each, as they are (not tinted). The picture's own corner goes in
  the tile's chosen corner, so leave the rest of the 64 x 32 transparent for
  a small mark such as a dot. A theme without one of the two gets the pill
  for it. Text drawn into a picture is not translated.
- **`glow`**: a light just inside an Updated app's top edge, in
  `badge_updated`'s fill colour, with either style.
- **`corner`** and **`inset`**: where the badge sits on the app's tile, in
  the list and the grid. A badge too big for a tile is kept inside it.

Values ignore case and spaces around them, and `top-right` works as well as
`top_right`. A value HBC does not know, or an inset outside 0 to 32, leaves
the default for that setting.

## Check a theme

- In Dolphin: send it with `hbc.py send theme.zip` to an HBC running there
  ([CONTRIBUTING.md](../CONTRIBUTING.md) has the Dolphin set-up).
- `python tools/make_theme_pack.py --check` checks that the default theme's
  pictures match the sizes HBC expects.
