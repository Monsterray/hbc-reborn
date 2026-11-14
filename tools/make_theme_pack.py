#!/usr/bin/env python3
"""Build HBC reborn's default theme ("Dark Water") as a theme pack.

The default theme is built into the channel (channel/channelapp/data/*.png and
the defaults in theme.c's theme_init). This puts the same pictures in a
theme.zip, with a theme.xml that sets every value to its default and says what
each one does, so a theme maker can start from it. docs/themes.md explains the
format.

The list of pictures and their sizes comes from theme.c's theme_data table,
and each PNG is checked against it.

Outputs, in --out (default channel/channelapp/dist):
  theme.zip                          the pack alone: send it with hbc.py, or
                                     unzip it to start a theme of your own
  hbc-reborn-VERSION-default-theme.zip
                                     the SD card layout, apps/<folder>/ with
                                     theme.zip and meta.xml, for a release

usage: make_theme_pack.py [--out DIR] [--check]
  --check   build in memory and check the pictures; write nothing
exit status: 0 done, 1 a picture is missing or the wrong size
"""

import argparse
import io
import pathlib
import re
import struct
import sys
import zipfile

ROOT = pathlib.Path(__file__).resolve().parents[1]
APP = ROOT / "channel" / "channelapp"
DATA = APP / "data"
FOLDER = "hbc-reborn-default-theme"

# A fixed time for every zip entry, so the same inputs give the same bytes.
STAMP = (2026, 1, 1, 0, 0, 0)


def theme_entries():
    """(name, width, height, wide width or None) for every picture a theme can
    replace, from theme.c's theme_data table (the _RO entries cannot be)."""
    text = (APP / "source" / "theme.c").read_text(encoding="utf-8")
    table = text[text.index("theme_data[THEME_LAST] = {"):]
    table = table[:table.index("};")]
    out = []
    for m in re.finditer(r"\bENTRY(_WS)?(_RO)?\((\w+),\s*(\d+),\s*(\d+)(?:,\s*(\d+))?\)", table):
        wide, ro, name, w, h, ww = m.groups()
        if not ro:
            out.append((name, int(w), int(h), int(ww) if wide else None))
    return out


def badge_size():
    """THEME_BADGE_W and THEME_BADGE_H from theme.h."""
    text = (APP / "source" / "theme.h").read_text(encoding="utf-8")
    w = re.search(r"#define THEME_BADGE_W (\d+)", text)
    h = re.search(r"#define THEME_BADGE_H (\d+)", text)
    return int(w.group(1)), int(h.group(1))


def version():
    text = (APP / "config.h").read_text(encoding="utf-8")
    return re.search(r'#define CHANNEL_VERSION_STR "([^"]+)"', text).group(1)


def png_size(data):
    if data[:8] != b"\x89PNG\r\n\x1a\n" or data[12:16] != b"IHDR":
        return None
    return struct.unpack(">II", data[16:24])


def color(name, rgba, indent):
    r, g, b, a = rgba
    pad = " " * indent
    return (f"{pad}<{name}><red>{r}</red><green>{g}</green>"
            f"<blue>{b}</blue><alpha>{a}</alpha></{name}>")


def rgba(value):
    return tuple(value.to_bytes(4, "big"))


def theme_xml():
    """theme.xml with every default, matching theme.c's theme_init and
    font.c's default_fonts. docs/themes.md has the full reference."""
    bw, bh = badge_size()
    fonts = [  # target, size, bold: font.c's default_fonts
        ("label", 16, True), ("dlgtitle", 20, True), ("memo", 16, False),
        ("appname", 20, True), ("appdesc", 16, True), ("button", 20, True),
        ("button_desel", 20, False), ("hint", 13, False), ("badge", 12, True),
    ]
    lines = [
        '<?xml version="1.0" encoding="UTF-8"?>',
        "<!-- HBC reborn's default theme, Dark Water by drmr, as a theme pack.",
        "     Every value here is the default: delete any you do not change.",
        "     The reference is docs/themes.md in the hbc-reborn repository. -->",
        '<theme langs="">',
        "  <!-- Shown in HBC's About dialog; at most 64 characters. -->",
        "  <description>Dark Water by drmr</description>",
        "",
        "  <!-- Colours are 0-255 for red, green, blue and alpha (255 is solid). -->",
        "  <!-- The text colour of every font that does not set its own. -->",
        color("font_color", (255, 255, 255, 255), 2),
        "",
        "  <!-- The transfer progress bar: one colour per corner. -->",
        "  <progress_gradient>",
        color("upper_left", rgba(0xc8e1edff), 4),
        color("upper_right", rgba(0xc8e1edff), 4),
        color("lower_right", rgba(0x183848ff), 4),
        color("lower_left", rgba(0x183848ff), 4),
        "  </progress_gradient>",
        "",
        "  <!-- App badges (Options > App badges), in HBC reborn 1.16.2 and later.",
        "       style  pill:  HBC draws a \"New\" or \"Updated\" pill in the colours",
        "                     below, in the font with target \"badge\".",
        f"              image: the theme's badge_new.png and badge_updated.png, {bw} x {bh}",
        "                     pixels each, drawn as they are (a theme without one",
        "                     gets the pill for it).",
        "       glow   yes or no: a light along an Updated app's top edge, in",
        "              badge_updated's fill colour.",
        "       corner top_right, top_left, bottom_right or bottom_left.",
        "       inset  pixels in from that corner, 0 to 32. -->",
        "  <badges>",
        "    <style>pill</style>",
        "    <glow>yes</glow>",
        "    <corner>top_right</corner>",
        "    <inset>8</inset>",
        "  </badges>",
        "  <badge_new>",
        color("fill", rgba(0x4fa3e0ff), 4),
        color("text", rgba(0x062a44ff), 4),
        "  </badge_new>",
        "  <badge_updated>",
        color("fill", rgba(0xe8b04aff), 4),
        color("text", rgba(0x3a2604ff), 4),
        "  </badge_updated>",
        "",
        "  <!-- Fonts. A <font> without a target sets every font (but not the",
        "       badge's size); one with target=\"a,b\" sets those. <file> names a",
        "       TrueType font in this zip; without one HBC uses its built-in",
        "       Droid Sans (bold where noted). -->",
    ]
    for target, size, bold in fonts:
        note = " <!-- bold -->" if bold else ""
        lines.append(f'  <font target="{target}"><size>{size}</size></font>{note}')
    lines += ["</theme>", ""]
    return "\n".join(lines)


def readme_txt():
    bw, bh = badge_size()
    return (
        "HBC reborn's default theme, Dark Water by drmr, as a theme pack.\n"
        "\n"
        "Replace any PNG here with your own of the same size, change theme.xml,\n"
        "zip the files (no folders) as theme.zip, and put it in\n"
        "sd:/apps/<your theme>/theme.zip. Choose it in HBC's app list to install it.\n"
        "Leave out any file you do not change: HBC uses its own for it.\n"
        "A picture of the wrong size is skipped, so check sizes against these.\n"
        "\n"
        f"New in HBC reborn 1.16.2: badge_new.png and badge_updated.png ({bw} x {bh}),\n"
        "with <badges><style>image</style> in theme.xml. HBC before 1.16.2 refuses a\n"
        "theme.zip with these files in it.\n"
        "\n"
        "The full reference is docs/themes.md in the hbc-reborn repository.\n"
    ).replace("\n", "\r\n")  # for Notepad on the PC that edits it


def meta_xml(ver):
    return (
        '<?xml version="1.0" encoding="UTF-8" standalone="yes"?>\n'
        '<app version="1">\n'
        "  <name>Dark Water (default theme)</name>\n"
        "  <coder>drmr; packed by HBC reborn</coder>\n"
        f"  <version>{ver}</version>\n"
        "  <short_description>HBC reborn's default theme</short_description>\n"
        "  <long_description>The theme HBC reborn starts with. Choose it to go back to it "
        "after another theme, or unzip theme.zip on a PC to start a theme of your own.</long_description>\n"
        "</app>\n"
    )


def add(z, name, data):
    info = zipfile.ZipInfo(name, STAMP)
    info.compress_type = zipfile.ZIP_DEFLATED
    info.external_attr = 0o644 << 16
    z.writestr(info, data)


def build_theme_zip():
    """theme.zip's bytes, and a list of problems (empty when good)."""
    problems = []
    buf = io.BytesIO()
    with zipfile.ZipFile(buf, "w") as z:
        add(z, "theme.xml", theme_xml().encode("utf-8"))
        add(z, "README.txt", readme_txt().encode("utf-8"))
        for name, w, h, ww in theme_entries():
            files = [(name + ".png", w, h)]
            if ww:
                files.append((name + "_wide.png", ww, h))
            for fn, fw, fh in files:
                path = DATA / fn
                if not path.is_file():
                    problems.append(f"{fn}: missing from channel/channelapp/data")
                    continue
                data = path.read_bytes()
                if png_size(data) != (fw, fh):
                    problems.append(f"{fn}: {png_size(data)}, theme.c wants {(fw, fh)}")
                add(z, fn, data)
    return buf.getvalue(), problems


def main():
    ap = argparse.ArgumentParser(
        description="Build HBC reborn's default theme as a theme pack (docs/themes.md).",
        epilog="example: python tools/make_theme_pack.py --out channel/channelapp/dist")
    ap.add_argument("--out", type=pathlib.Path, default=APP / "dist")
    ap.add_argument("--check", action="store_true", help="check only; write nothing")
    args = ap.parse_args()

    pack, problems = build_theme_zip()
    for p in problems:
        print("error:", p, file=sys.stderr)
    if problems:
        return 1
    if args.check:
        print(f"ok: theme.zip would be {len(pack)} bytes")
        return 0

    ver = version()
    args.out.mkdir(parents=True, exist_ok=True)
    (args.out / "theme.zip").write_bytes(pack)
    sd = args.out / f"hbc-reborn-{ver}-default-theme.zip"
    buf = io.BytesIO()
    with zipfile.ZipFile(buf, "w") as z:
        add(z, f"apps/{FOLDER}/theme.zip", pack)
        add(z, f"apps/{FOLDER}/meta.xml", meta_xml(ver).encode("utf-8"))
    sd.write_bytes(buf.getvalue())
    print(args.out / "theme.zip")
    print(sd)
    return 0


if __name__ == "__main__":
    sys.exit(main())
