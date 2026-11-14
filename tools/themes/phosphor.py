#!/usr/bin/env python3
"""Phosphor: an old terminal theme for HBC, in any phosphor colour.

Every picture is drawn here from one colour, so each colour is a whole theme:
a dark screen with scanlines, framed boxes, a lit frame for the focus, block
glyphs, and "[NEW]" / "[UPD]" badges (<badges><style>image</style>). The
picture list and sizes come from theme.c, through tools/make_theme_pack.py,
so a picture HBC adds later fails the build here instead of being missed.
docs/themes.md explains the format.

Outputs, in --out (default channel/channelapp/dist/phosphor), per colour:
  <colour>/theme.zip                         the theme: send it with hbc.py
  hbc-reborn-VERSION-phosphor-<colour>.zip   SD card layout, for a release:
                                             apps/phosphor-<colour>/ with
                                             theme.zip, meta.xml, icon.png

usage: phosphor.py [--out DIR] [--color NAME|all] [--rgb RRGGBB --name NAME]
  --color green|amber|white|cyan|plasma|all   (default: all)
  --rgb, --name                               any other colour, under NAME
  --check                                     build in memory; write nothing
needs Pillow (pip install pillow). exit status: 0 done, 1 a picture failed
its size check, 2 bad arguments
"""

import argparse
import io
import pathlib
import re
import sys
import zipfile

from PIL import Image, ImageDraw, ImageFilter

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parents[1]))
import make_theme_pack as mtp  # noqa: E402

# Classic CRT phosphors, and a plasma panel's orange.
COLORS = {
    "green": ((51, 255, 102), "P1 green"),
    "amber": ((255, 176, 0), "P3 amber"),
    "white": ((228, 238, 255), "P4 white"),
    "cyan": ((64, 224, 255), "cyan"),
    "plasma": ((255, 106, 32), "plasma orange"),
}

# 5 x 7 block glyphs, enough for the badges, the dialog icons and the arrows.
GLYPHS = {
    "N": "10001 11001 10101 10011 10001 10001 10001",
    "E": "11111 10000 10000 11110 10000 10000 11111",
    "W": "10001 10001 10001 10101 10101 11011 10001",
    "U": "10001 10001 10001 10001 10001 10001 01110",
    "P": "11110 10001 10001 11110 10000 10000 10000",
    "D": "11110 10001 10001 10001 10001 10001 11110",
    "[": "01110 01000 01000 01000 01000 01000 01110",
    "]": "01110 00010 00010 00010 00010 00010 01110",
    "i": "00100 00000 01100 00100 00100 00100 01110",
    "?": "01110 10001 00001 00010 00100 00000 00100",
    "!": "00100 00100 00100 00100 00100 00000 00100",
    "x": "00000 00000 10001 01010 00100 01010 10001",
    "<": "00010 00100 01000 10000 01000 00100 00010",
    ">": "01000 00100 00010 00001 00010 00100 01000",
    "_": "00000 00000 00000 00000 00000 00000 11111",
    " ": "00000 00000 00000 00000 00000 00000 00000",
}


class Palette:
    def __init__(self, rgb):
        self.c = tuple(rgb)

    def ink(self, alpha=255, level=1.0):
        """The phosphor at `level` of its brightness."""
        return tuple(min(255, int(v * level)) for v in self.c) + (alpha,)

    @property
    def screen(self):
        """The screen's dark glass, tinted by the phosphor."""
        return tuple(4 + v * 5 // 100 for v in self.c)

    def dark(self, alpha=255):
        return self.screen + (alpha,)


def canvas(w, h):
    return Image.new("RGBA", (w, h), (0, 0, 0, 0))


def text_width(text, scale):
    return (len(text) * 6 - 1) * scale


def draw_text(draw, x, y, text, scale, fill):
    for ch in text:
        rows = GLYPHS[ch].split()
        for gy, row in enumerate(rows):
            for gx, bit in enumerate(row):
                if bit == "1":
                    draw.rectangle((x + gx * scale, y + gy * scale,
                                    x + (gx + 1) * scale - 1, y + (gy + 1) * scale - 1), fill=fill)
        x += 6 * scale


def bloom(img, radius=1.6, strength=0.55):
    """The phosphor's glow: a blurred copy under the picture, inside its own
    size (HBC clips nothing; a glow past the edge would be cut square)."""
    glow = img.filter(ImageFilter.GaussianBlur(radius))
    a = glow.getchannel("A").point(lambda v: int(v * strength))
    glow.putalpha(a)
    return Image.alpha_composite(glow, img)


def frame(draw, box, color, width=1):
    x0, y0, x1, y1 = box
    for i in range(width):
        draw.rectangle((x0 + i, y0 + i, x1 - i, y1 - i), outline=color)


def background(p, w, h):
    img = Image.new("RGBA", (w, h), p.dark())
    d = ImageDraw.Draw(img)
    # Scanlines: every other row a little lighter.
    for y in range(0, h, 2):
        d.line((0, y, w, y), fill=p.ink(14))
    # A faint vignette: the glass is darker at the edges.
    shade = canvas(w, h)
    sd = ImageDraw.Draw(shade)
    for i in range(24):
        sd.rectangle((i, i, w - 1 - i, h - 1 - i), outline=(0, 0, 0, 120 - i * 5))
    img = Image.alpha_composite(img, shade)
    # The tube's bezel line.
    d = ImageDraw.Draw(img)
    frame(d, (6, 6, w - 7, h - 7), p.ink(70, 0.6))
    return img


def bubble(p, kind):
    img = canvas(64, 64)
    d = ImageDraw.Draw(img)
    if kind == 1:     # a block cursor
        d.rectangle((26, 22, 37, 41), fill=p.ink(150))
    elif kind == 2:   # a plus
        d.rectangle((30, 20, 33, 43), fill=p.ink(120))
        d.rectangle((20, 30, 43, 33), fill=p.ink(120))
    else:             # a hollow square
        frame(d, (18, 18, 45, 45), p.ink(110), 3)
    return bloom(img)


def arrow(p, glyph, hover):
    img = canvas(64, 64)
    d = ImageDraw.Draw(img)
    if hover:
        d.rectangle((8, 8, 55, 55), fill=p.ink())
        draw_text(d, 32 - text_width(glyph, 5) // 2, 32 - 17, glyph, 5, p.dark())
    else:
        frame(d, (8, 8, 55, 55), p.ink(160, 0.8), 2)
        draw_text(d, 32 - text_width(glyph, 5) // 2, 32 - 17, glyph, 5, p.ink())
    return bloom(img)


def icon_gecko(p, active):
    img = canvas(32, 32)
    d = ImageDraw.Draw(img)
    c = p.ink() if active else p.ink(110, 0.6)
    d.rectangle((11, 4, 20, 17), outline=c, width=2)    # the plug
    d.rectangle((13, 7, 14, 9), fill=c)
    d.rectangle((17, 7, 18, 9), fill=c)
    d.rectangle((14, 18, 17, 27), fill=c)                # the cable
    return bloom(img) if active else img


def icon_network(p, active):
    img = canvas(32, 32)
    d = ImageDraw.Draw(img)
    c = p.ink() if active else p.ink(110, 0.6)
    for i, top in enumerate((20, 14, 8)):                # three bars
        x = 7 + i * 7
        if active:
            d.rectangle((x, top, x + 4, 25), fill=c)
        else:
            d.rectangle((x, top, x + 4, 25), outline=c)
    return bloom(img) if active else img


def throbber(p):
    img = canvas(64, 64)
    d = ImageDraw.Draw(img)
    spots = ((28, 6), (44, 12), (50, 28), (44, 44), (28, 50), (12, 44), (6, 28), (12, 12))
    for i, (x, y) in enumerate(spots):
        d.rectangle((x, y, x + 7, y + 7), fill=p.ink(60 + i * 27))
    return bloom(img)


def dialog(p):
    img = canvas(520, 360)
    d = ImageDraw.Draw(img)
    d.rectangle((0, 0, 519, 359), fill=p.dark(242))
    frame(d, (4, 4, 515, 355), p.ink(), 2)
    frame(d, (10, 10, 509, 349), p.ink(120, 0.7))
    return img


def dialog_icon(p, glyph, inverse):
    img = canvas(32, 32)
    d = ImageDraw.Draw(img)
    if inverse:
        d.rectangle((1, 1, 30, 30), fill=p.ink())
        draw_text(d, 16 - text_width(glyph, 3) // 2 + 1, 16 - 10, glyph, 3, p.dark())
    else:
        frame(d, (1, 1, 30, 30), p.ink(), 2)
        draw_text(d, 16 - text_width(glyph, 3) // 2 + 1, 16 - 10, glyph, 3, p.ink())
    return img


def button(p, w, h, focus):
    # Not inverse video: HBC writes a chosen Options button (Name, Wrap, On)
    # in the same "button" font as the focused one, on the plain picture, so
    # that font must read on both. Focus is a bright frame over a lit fill.
    img = canvas(w, h)
    d = ImageDraw.Draw(img)
    if focus:
        d.rectangle((2, 4, w - 3, h - 5), fill=p.ink(80))
        frame(d, (2, 4, w - 3, h - 5), p.ink(), 3)
        return bloom(img, 1.4, 0.55)
    d.rectangle((2, 4, w - 3, h - 5), fill=p.dark(220))
    frame(d, (2, 4, w - 3, h - 5), p.ink(150, 0.6), 1)
    return img


def app_tile(p, w, h, hover):
    img = canvas(w, h)
    d = ImageDraw.Draw(img)
    if hover:
        d.rectangle((2, 2, w - 3, h - 3), fill=p.ink(48))
        frame(d, (2, 2, w - 3, h - 3), p.ink(), 2)
        img = bloom(img, 1.4, 0.5)
    else:
        d.rectangle((2, 2, w - 3, h - 3), fill=p.dark(200))
        frame(d, (2, 2, w - 3, h - 3), p.ink(120, 0.55))
    return img


def progress(p):
    # widgets.c draws the bar's gradient at (35, 35), 330 x 42 at most.
    img = canvas(400, 112)
    d = ImageDraw.Draw(img)
    frame(d, (29, 29, 370, 82), p.ink(), 2)
    frame(d, (25, 25, 374, 86), p.ink(90, 0.6))
    return img


def content_arrow(p, up):
    img = canvas(32, 8)
    d = ImageDraw.Draw(img)
    for row in range(4):
        y = (3 - row if up else row) * 2
        half = 2 + row * 3
        d.rectangle((16 - half, y, 15 + half, y + 1), fill=p.ink())
    return img


def remote(p, sideways):
    img = canvas(56, 56)
    d = ImageDraw.Draw(img)
    frame(d, (20, 4, 35, 51), p.ink(), 2)        # the body
    d.rectangle((26, 10, 29, 19), fill=p.ink())  # the D-pad
    d.rectangle((23, 13, 32, 16), fill=p.ink())
    d.rectangle((25, 24, 30, 29), fill=p.ink())  # A
    d.rectangle((26, 40, 29, 43), fill=p.ink(170))
    if sideways:
        img = img.rotate(90)
    return bloom(img, 1.2, 0.5)


def badge(p, text, inverse, w, h):
    """In the picture's bottom-right corner, which <corner> puts in the tile's."""
    img = canvas(w, h)
    d = ImageDraw.Draw(img)
    tw, th = text_width(text, 2), 14
    x0, y0 = w - tw - 6, h - th - 6
    if inverse:
        d.rectangle((x0 - 3, y0 - 3, w - 1, h - 1), fill=p.ink())
        draw_text(d, x0, y0, text, 2, p.dark())
    else:
        d.rectangle((x0 - 3, y0 - 3, w - 1, h - 1), fill=p.dark(235))
        frame(d, (x0 - 3, y0 - 3, w - 1, h - 1), p.ink())
        draw_text(d, x0, y0, text, 2, p.ink())
    return img


def app_icon(p):
    """The theme's own icon.png in the app list, 128 x 48."""
    img = Image.new("RGBA", (128, 48), p.dark())
    d = ImageDraw.Draw(img)
    for y in range(0, 48, 2):
        d.line((0, y, 128, y), fill=p.ink(18))
    frame(d, (0, 0, 127, 47), p.ink(), 2)
    draw_text(d, 10, 10, "> _", 2, p.ink())
    for i, length in enumerate((84, 60, 72)):
        d.rectangle((10, 28 + i * 5, 10 + length, 30 + i * 5), fill=p.ink(110, 0.7))
    return bloom(img, 1.2, 0.4)


def pictures(p):
    """{file name: PIL image} for every picture this theme replaces."""
    bw, bh = mtp.badge_size()
    makers = {
        "background": lambda w, h: background(p, w, h),
        "bubble1": lambda w, h: bubble(p, 1),
        "bubble2": lambda w, h: bubble(p, 2),
        "bubble3": lambda w, h: bubble(p, 3),
        "apps_previous": lambda w, h: arrow(p, "<", False),
        "apps_previous_hover": lambda w, h: arrow(p, "<", True),
        "apps_next": lambda w, h: arrow(p, ">", False),
        "apps_next_hover": lambda w, h: arrow(p, ">", True),
        "icon_usbgecko": lambda w, h: icon_gecko(p, False),
        "icon_usbgecko_active": lambda w, h: icon_gecko(p, True),
        "icon_network": lambda w, h: icon_network(p, False),
        "icon_network_active": lambda w, h: icon_network(p, True),
        "throbber": lambda w, h: throbber(p),
        "dialog_background": lambda w, h: dialog(p),
        "dlg_info": lambda w, h: dialog_icon(p, "i", False),
        "dlg_confirm": lambda w, h: dialog_icon(p, "?", False),
        "dlg_warning": lambda w, h: dialog_icon(p, "!", True),
        "dlg_error": lambda w, h: dialog_icon(p, "x", True),
        "button": lambda w, h: button(p, w, h, False),
        "button_focus": lambda w, h: button(p, w, h, True),
        "button_small": lambda w, h: button(p, w, h, False),
        "button_small_focus": lambda w, h: button(p, w, h, True),
        "button_tiny": lambda w, h: button(p, w, h, False),
        "button_tiny_focus": lambda w, h: button(p, w, h, True),
        "apps_list": lambda w, h: app_tile(p, w, h, False),
        "apps_list_hover": lambda w, h: app_tile(p, w, h, True),
        "apps_grid": lambda w, h: app_tile(p, w, h, False),
        "apps_grid_hover": lambda w, h: app_tile(p, w, h, True),
        "progress": lambda w, h: progress(p),
        "content_arrow_up": lambda w, h: content_arrow(p, True),
        "content_arrow_down": lambda w, h: content_arrow(p, False),
        "remote_upright": lambda w, h: remote(p, False),
        "remote_sideways": lambda w, h: remote(p, True),
    }
    out = {}
    for name, w, h, wide in mtp.theme_entries():
        if name not in makers:
            raise SystemExit(f"theme.c has a picture Phosphor does not draw: {name}.png; "
                             "add it to tools/themes/phosphor.py")
        out[name + ".png"] = makers[name](w, h)
        if wide:
            out[name + "_wide.png"] = makers[name](wide, h)
    out["badge_new.png"] = badge(p, "[NEW]", False, bw, bh)
    out["badge_updated.png"] = badge(p, "[UPD]", True, bw, bh)
    return out


def png_bytes(img):
    buf = io.BytesIO()
    img.save(buf, "PNG", optimize=True)
    return buf.getvalue()


def color_xml(name, rgba, indent=2):
    r, g, b, a = rgba
    return (" " * indent + f"<{name}><red>{r}</red><green>{g}</green>"
            f"<blue>{b}</blue><alpha>{a}</alpha></{name}>")


def theme_xml(p, label):
    hi = tuple(min(255, v + (255 - v) * 3 // 10) for v in p.c) + (255,)
    lines = [
        '<?xml version="1.0" encoding="UTF-8"?>',
        "<!-- Phosphor, made by tools/themes/phosphor.py in hbc-reborn. -->",
        '<theme langs="">',
        f"  <description>Phosphor ({label})</description>",
        color_xml("font_color", p.ink()),
        "  <progress_gradient>",
        color_xml("upper_left", hi, 4),
        color_xml("upper_right", hi, 4),
        color_xml("lower_right", p.ink(255, 0.55), 4),
        color_xml("lower_left", p.ink(255, 0.55), 4),
        "  </progress_gradient>",
        "  <badges>",
        "    <style>image</style>",
        "    <glow>no</glow>",
        "    <corner>bottom_right</corner>",
        "    <inset>4</inset>",
        "  </badges>",
        # The pills, for an HBC that draws them instead.
        "  <badge_new>",
        color_xml("fill", p.ink(), 4),
        color_xml("text", p.dark(), 4),
        "  </badge_new>",
        "  <badge_updated>",
        color_xml("fill", p.ink(), 4),
        color_xml("text", p.dark(), 4),
        "  </badge_updated>",
        # The focused and chosen buttons' text is bright, the others' dim.
        '  <font target="button">',
        color_xml("color", hi, 4),
        "  </font>",
        '  <font target="button_desel">',
        color_xml("color", p.ink(255, 0.6), 4),
        "  </font>",
        '  <font target="hint,appdesc">',
        color_xml("color", p.ink(255, 0.75), 4),
        "  </font>",
        "</theme>",
        "",
    ]
    return "\n".join(lines)


def meta_xml(slug, label, ver):
    return (
        '<?xml version="1.0" encoding="UTF-8" standalone="yes"?>\n'
        '<app version="1">\n'
        f"  <name>Phosphor ({label})</name>\n"
        "  <coder>HBC reborn</coder>\n"
        f"  <version>{ver}</version>\n"
        "  <short_description>An old terminal, in one phosphor colour</short_description>\n"
        "  <long_description>Scanlines, framed boxes, a lit focus and [NEW] / [UPD] "
        "app badges. Choose it to install it. Needs HBC reborn 1.16.2 or later for the "
        "badges.</long_description>\n"
        "</app>\n"
    )


def build(rgb, label):
    """theme.zip's bytes and a list of problems for one colour."""
    p = Palette(rgb)
    problems = []
    sizes = {n + ".png": (w, h) for n, w, h, _ in mtp.theme_entries()}
    sizes.update({n + "_wide.png": (ww, h) for n, _, h, ww in mtp.theme_entries() if ww})
    sizes["badge_new.png"] = sizes["badge_updated.png"] = mtp.badge_size()
    buf = io.BytesIO()
    with zipfile.ZipFile(buf, "w") as z:
        mtp.add(z, "theme.xml", theme_xml(p, label).encode("utf-8"))
        for name, img in sorted(pictures(p).items()):
            if img.size != sizes[name]:
                problems.append(f"{name}: {img.size}, theme.c wants {sizes[name]}")
            mtp.add(z, name, png_bytes(img))
    return buf.getvalue(), problems


def main():
    ap = argparse.ArgumentParser(
        description="Build the Phosphor theme for HBC in one or every phosphor colour.",
        epilog="examples: python tools/themes/phosphor.py\n"
               "          python tools/themes/phosphor.py --rgb ff40c0 --name pink",
        formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--out", type=pathlib.Path, default=mtp.APP / "dist" / "phosphor")
    ap.add_argument("--color", default="all", choices=sorted(COLORS) + ["all"])
    ap.add_argument("--rgb", help="another colour, as RRGGBB")
    ap.add_argument("--name", help="its name, for --rgb (letters, digits, '-')")
    ap.add_argument("--check", action="store_true", help="build in memory; write nothing")
    args = ap.parse_args()

    if args.rgb:
        if not (re.fullmatch(r"[0-9a-fA-F]{6}", args.rgb) and args.name
                and re.fullmatch(r"[a-z0-9-]+", args.name)):
            ap.error("--rgb needs RRGGBB and --name in lower-case letters, digits or '-'")
        todo = {args.name: (tuple(bytes.fromhex(args.rgb)), args.name)}
    elif args.color == "all":
        todo = COLORS
    else:
        todo = {args.color: COLORS[args.color]}

    ver = mtp.version()
    failed = False
    for slug, (rgb, label) in todo.items():
        pack, problems = build(rgb, label)
        for prob in problems:
            print(f"error: {slug}: {prob}", file=sys.stderr)
        failed |= bool(problems)
        if problems or args.check:
            print(f"{slug}: {'failed' if problems else 'ok'}, {len(pack)} bytes")
            continue
        folder = args.out / slug
        folder.mkdir(parents=True, exist_ok=True)
        (folder / "theme.zip").write_bytes(pack)
        sd = args.out / f"hbc-reborn-{ver}-phosphor-{slug}.zip"
        buf = io.BytesIO()
        with zipfile.ZipFile(buf, "w") as z:
            mtp.add(z, f"apps/phosphor-{slug}/theme.zip", pack)
            mtp.add(z, f"apps/phosphor-{slug}/meta.xml", meta_xml(slug, label, ver).encode("utf-8"))
            mtp.add(z, f"apps/phosphor-{slug}/icon.png", png_bytes(app_icon(Palette(rgb))))
        sd.write_bytes(buf.getvalue())
        print(folder / "theme.zip")
        print(sd)
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
