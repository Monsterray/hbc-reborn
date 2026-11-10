# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Monty Perrotti (wii-bench)
"""Image checks: a PNG reader and writer, YUYV conversion, region luma, exact or tolerant
comparison with masks and a crop, a diff image, and the steps that put pictures in a run record
(docs/instruments-image.md).

Moved into the kit from WiiStation's scripts/frame_compare.py (pixel diff, overlay mask, crop),
hbc-reborn's tests/host/overlay_preview/preview.py (YUYV to RGB), bootmii-reborn's
tests/host/png.c (golden images, rewritten with --update) and the strip_darker and strip_same
steps of the hbc agent pilot (tests/scenarios/plugins/hbc_agent.py); all by the same author.
The mean-luma region check is a rewrite from the described behaviour of hbc-reborn's
tests/dolphin/dolphin_smoke.py (bottom_luma, check_home: "the picture changed"), which has a
second author: none of its code is used.

Standard library only: no Pillow, no numpy. The PNG reader takes zlib-compressed, non-interlaced
files with filters 0-4, colour types gray, RGB, palette, gray+alpha and RGBA, at bit depths 1,
2, 4, 8 and 16 (16-bit samples are cut to their high byte). Not supported: interlaced (Adam7)
files, which raise ValueError. A palette's transparency (tRNS) is ignored. Pictures are
8-bit; the modes are "L" (gray), "RGB" and "RGBA".

Rectangles (a mask, a crop, a region) are (x0, y0, x1, y1) with the end exclusive, like a
slice: x from x0 to x1 - 1. Comparison ignores alpha. Luma is BT.601, (299 R + 587 G + 114 B) / 1000.

The library part has no dependency on the rest of wiikit; the steps at the bottom register with it.
"""
import os
import pathlib
import shutil
import struct
import zlib

from .registry import Abort, StepFailed, comparison, step

PNG_SIGNATURE = b"\x89PNG\r\n\x1a\n"
MAX_RAW = 1 << 30           # most bytes of inflated image data decode_png accepts
CHANNELS = {"L": 1, "RGB": 3, "RGBA": 4}


# ---- the picture ------------------------------------------------------------------------------
class Image:
    """A picture: width, height, mode ("L", "RGB" or "RGBA") and packed 8-bit rows in `data`."""

    def __init__(self, width, height, mode, data):
        if mode not in CHANNELS:
            raise ValueError(f"unknown mode {mode!r}")
        if len(data) != width * height * CHANNELS[mode]:
            raise ValueError(f"{len(data)} bytes is not a {width}x{height} {mode} picture")
        self.width, self.height, self.mode, self.data = width, height, mode, bytes(data)

    @property
    def size(self):
        return (self.width, self.height)

    def rgb(self):
        """The pixels as packed RGB bytes (alpha dropped, gray repeated)."""
        d = self.data
        if self.mode == "RGB":
            return d
        out = bytearray(self.width * self.height * 3)
        if self.mode == "L":
            out[0::3] = out[1::3] = out[2::3] = d
        else:
            out[0::3], out[1::3], out[2::3] = d[0::4], d[1::4], d[2::4]
        return bytes(out)

    def info(self):
        return f"{self.width}x{self.height} {self.mode}"


# ---- PNG --------------------------------------------------------------------------------------
def _paeth(a, b, c):
    p = a + b - c
    pa, pb, pc = abs(p - a), abs(p - b), abs(p - c)
    return a if pa <= pb and pa <= pc else (b if pb <= pc else c)


def _unfilter(raw, height, stride, bpp):
    """The scanlines of RAW (a filter byte, then STRIDE bytes, per row) with the filters undone."""
    if len(raw) < height * (stride + 1):
        raise ValueError("the PNG's image data is shorter than its header says")
    out = bytearray(height * stride)
    zero = bytes(stride)
    prev = zero
    pos = 0
    for y in range(height):
        ft = raw[pos]
        row = bytearray(raw[pos + 1:pos + 1 + stride])
        pos += stride + 1
        if ft == 0:
            pass
        elif ft == 1:
            for i in range(bpp, stride):
                row[i] = (row[i] + row[i - bpp]) & 255
        elif ft == 2:
            for i in range(stride):
                row[i] = (row[i] + prev[i]) & 255
        elif ft == 3:
            for i in range(min(bpp, stride)):
                row[i] = (row[i] + (prev[i] >> 1)) & 255
            for i in range(bpp, stride):
                row[i] = (row[i] + ((row[i - bpp] + prev[i]) >> 1)) & 255
        elif ft == 4:
            for i in range(min(bpp, stride)):
                row[i] = (row[i] + prev[i]) & 255
            for i in range(bpp, stride):
                row[i] = (row[i] + _paeth(row[i - bpp], prev[i], prev[i - bpp])) & 255
        else:
            raise ValueError(f"unknown PNG filter {ft} on row {y}")
        out[y * stride:(y + 1) * stride] = row
        prev = row
    return out


def _samples(rows, width, height, depth, per_pixel):
    """Unpack one sample per list entry (0 .. 2^depth - 1; 16-bit cut to its high byte) from
    packed scanlines ROWS (no filter bytes)."""
    n = width * per_pixel
    if depth == 8:
        return rows
    if depth == 16:
        return bytes(rows[0::2])
    stride = (n * depth + 7) // 8
    out = bytearray(height * n)
    mask = (1 << depth) - 1
    per_byte = 8 // depth
    for y in range(height):
        row = rows[y * stride:(y + 1) * stride]
        o = y * n
        for i in range(n):
            byte = row[i // per_byte]
            shift = 8 - depth * (i % per_byte + 1)
            out[o + i] = (byte >> shift) & mask
    return out


def decode_png(blob):
    """A PNG file's bytes as an Image. ValueError for anything unreadable or unsupported."""
    if blob[:8] != PNG_SIGNATURE:
        raise ValueError("not a PNG file")
    pos, header, palette, idat = 8, None, None, []
    while pos + 8 <= len(blob):
        n, kind = struct.unpack(">I4s", blob[pos:pos + 8])
        body = blob[pos + 8:pos + 8 + n]
        crc = blob[pos + 8 + n:pos + 12 + n]
        if len(body) < n or len(crc) < 4:
            raise ValueError("the PNG is cut short")
        if zlib.crc32(kind + body) & 0xFFFFFFFF != struct.unpack(">I", crc)[0]:
            raise ValueError(f"bad checksum in the PNG's {kind.decode('latin-1')} chunk")
        pos += 12 + n
        if kind == b"IHDR":
            header = struct.unpack(">IIBBBBB", body)
        elif kind == b"PLTE":
            palette = body
        elif kind == b"IDAT":
            idat.append(body)
        elif kind == b"IEND":
            break
    if header is None or not idat:
        raise ValueError("the PNG has no header or no image data")
    width, height, depth, ctype, _comp, _filt, interlace = header
    if interlace:
        raise ValueError("interlaced PNGs are not supported")
    per_pixel = {0: 1, 2: 3, 3: 1, 4: 2, 6: 4}.get(ctype)
    if per_pixel is None or depth not in (1, 2, 4, 8, 16) or (ctype in (2, 4, 6) and depth < 8) \
            or (ctype == 3 and depth == 16):
        raise ValueError(f"unsupported PNG format: colour type {ctype}, {depth} bits")
    if not width or not height:
        raise ValueError("the PNG has no pixels")
    stride = (width * per_pixel * depth + 7) // 8
    try:
        # never inflate past what the header's size needs (a small file can claim a huge result)
        need = height * (stride + 1)
        if need > MAX_RAW:
            raise ValueError(f"the PNG claims {width}x{height}, too large to read "
                             f"({need} bytes of image data; the limit is {MAX_RAW})")
        raw = zlib.decompressobj().decompress(b"".join(idat), need)
    except zlib.error as e:
        raise ValueError(f"the PNG's image data is damaged: {e}")
    rows = _unfilter(raw, height, stride, max(1, per_pixel * depth // 8))
    s = _samples(rows, width, height, depth, per_pixel)
    scale = 255 // ((1 << depth) - 1) if depth < 8 else 1
    if ctype == 0:
        return Image(width, height, "L", bytes(v * scale for v in s) if scale > 1 else s)
    if ctype == 2:
        return Image(width, height, "RGB", s)
    if ctype == 6:
        return Image(width, height, "RGBA", s)
    if ctype == 4:                                     # gray + alpha: expand to RGBA
        out = bytearray(width * height * 4)
        out[0::4] = out[1::4] = out[2::4] = s[0::2]
        out[3::4] = s[1::2]
        return Image(width, height, "RGBA", out)
    if not palette:                                    # palette
        raise ValueError("the PNG is palette-based but has no palette")
    pal = [palette[i:i + 3] for i in range(0, len(palette) - 2, 3)]
    try:
        return Image(width, height, "RGB", b"".join(pal[i] for i in s))
    except IndexError:
        raise ValueError("the PNG uses a colour the palette does not have")


def read_png(path):
    """The PNG file at PATH as an Image."""
    try:
        return decode_png(pathlib.Path(path).read_bytes())
    except ValueError as e:
        raise ValueError(f"{path}: {e}")


def encode_png(img):
    """IMG as PNG bytes: 8-bit, no filtering, zlib level 6. The same picture always gives the
    same bytes."""
    def chunk(kind, body):
        c = kind + body
        return struct.pack(">I", len(body)) + c + struct.pack(">I", zlib.crc32(c) & 0xFFFFFFFF)
    ctype = {"L": 0, "RGB": 2, "RGBA": 6}[img.mode]
    stride = img.width * CHANNELS[img.mode]
    rows = b"".join(b"\0" + img.data[y * stride:(y + 1) * stride] for y in range(img.height))
    return (PNG_SIGNATURE + chunk(b"IHDR", struct.pack(">IIBBBBB", img.width, img.height, 8, ctype, 0, 0, 0))
            + chunk(b"IDAT", zlib.compress(rows, 6)) + chunk(b"IEND", b""))


def write_png(path, img):
    """Write IMG to PATH as a PNG (the folder must exist)."""
    pathlib.Path(path).write_bytes(encode_png(img))


# ---- YUYV -------------------------------------------------------------------------------------
def yuyv_to_image(data, width, height):
    """A Wii XFB (or a capture card's YUYV frame): Y0 U Y1 V per two pixels, limited-range
    BT.601, as an RGB Image. WIDTH must be even."""
    if width % 2:
        raise ValueError("a YUYV frame has an even width")
    if len(data) < width * height * 2:
        raise ValueError(f"{len(data)} bytes is less than a {width}x{height} YUYV frame")
    clamp = [max(0, min(255, i - 384)) for i in range(1024)]    # index = value + 384
    rgb = bytearray(width * height * 3)
    o = 0
    for i in range(0, width * height * 2, 4):
        y0, u, y1, v = data[i] - 16, data[i + 1] - 128, data[i + 2] - 16, data[i + 3] - 128
        rv, g, bu = 1.596 * v, 0.392 * u + 0.813 * v, 2.017 * u
        for y in (y0, y1):
            c = 1.164 * y
            rgb[o] = clamp[int(c + rv + 0.5) + 384]
            rgb[o + 1] = clamp[int(c - g + 0.5) + 384]
            rgb[o + 2] = clamp[int(c + bu + 0.5) + 384]
            o += 3
    return Image(width, height, "RGB", rgb)


# ---- rectangles, luma -------------------------------------------------------------------------
def parse_rect(text):
    """"X0,Y0,X1,Y1" as a tuple of four ints (the end exclusive)."""
    try:
        r = tuple(int(v) for v in str(text).split(","))
    except ValueError:
        r = ()
    if len(r) != 4:
        raise ValueError(f"need X0,Y0,X1,Y1, got {text!r}")
    return r


def _clip(rect, w, h):
    x0, y0, x1, y1 = (int(v) for v in rect)
    return max(0, x0), max(0, y0), min(w, x1), min(h, y1)


def mean_luma(img, region=None):
    """The mean luma (0-255, a float) of REGION of IMG (default: all of it)."""
    x0, y0, x1, y1 = _clip(region or (0, 0, img.width, img.height), img.width, img.height)
    if x1 <= x0 or y1 <= y0:
        raise ValueError(f"the region {tuple(region)} is empty in a {img.width}x{img.height} picture")
    d = img.rgb()
    total = 0
    for y in range(y0, y1):
        row = d[(y * img.width + x0) * 3:(y * img.width + x1) * 3]
        total += 299 * sum(row[0::3]) + 587 * sum(row[1::3]) + 114 * sum(row[2::3])
    return total / 1000.0 / ((x1 - x0) * (y1 - y0))


# ---- comparing --------------------------------------------------------------------------------
def _scan(a, b, tolerance, mask, crop, want_diff):
    if a.size != b.size:
        return ({"size_mismatch": True, "size_a": list(a.size), "size_b": list(b.size), "differing": None,
                 "max_delta": None, "bbox": None, "compared_pixels": 0, "tolerance": tolerance}, None)
    w, h = a.size
    cx0, cy0, cx1, cy1 = _clip(crop or (0, 0, w, h), w, h)
    if cx1 <= cx0 or cy1 <= cy0:
        raise ValueError(f"the crop {tuple(crop)} is empty in a {w}x{h} picture")
    masks = [m for m in (_clip(r, w, h) for r in _rects(mask)) if m[2] > m[0] and m[3] > m[1]]
    ra_all, rb_all = a.rgb(), b.rgb()
    diff = bytearray(w * h * 3) if want_diff else None
    differing = max_delta = compared = 0
    bx0, by0, bx1, by1 = w, h, -1, -1
    n = cx1 - cx0
    for y in range(cy0, cy1):
        s, e = (y * w + cx0) * 3, (y * w + cx1) * 3
        ra, rb = ra_all[s:e], bytearray(rb_all[s:e])
        masked = bytearray(n)
        for m in masks:
            if m[1] <= y < m[3]:
                lo, hi = max(m[0], cx0) - cx0, min(m[2], cx1) - cx0
                if hi > lo:
                    rb[lo * 3:hi * 3] = ra[lo * 3:hi * 3]
                    masked[lo:hi] = b"\1" * (hi - lo)
        compared += n - sum(masked)
        if ra == rb and not want_diff:
            continue
        for px in range(n):
            i = px * 3
            d = max(abs(ra[i] - rb[i]), abs(ra[i + 1] - rb[i + 1]), abs(ra[i + 2] - rb[i + 2]))
            hit = d > tolerance
            if d > max_delta:
                max_delta = d
            if hit:
                differing += 1
                x = cx0 + px
                bx0, bx1, by0, by1 = min(bx0, x), max(bx1, x + 1), min(by0, y), max(by1, y + 1)
            if want_diff:
                o = (y * w + cx0 + px) * 3
                g = (299 * ra[i] + 587 * ra[i + 1] + 114 * ra[i + 2]) // 4000   # dimmed luma
                diff[o:o + 3] = b"\xff\x00\x00" if hit else (bytes((0, 0, 64 + g)) if masked[px] else bytes((g, g, g)))
    res = {"size_mismatch": False, "width": w, "height": h, "compared_pixels": compared,
           "differing": differing, "max_delta": max_delta, "tolerance": tolerance,
           "bbox": [bx0, by0, bx1, by1] if differing else None}
    return res, (Image(w, h, "RGB", diff) if want_diff else None)


def compare(a, b, tolerance=0, mask=(), crop=None):
    """B against A, pixel by pixel. TOLERANCE: the largest per-channel step still counted as the
    same (0: exact). MASK: rectangles to ignore. CROP: compare only this rectangle.

    Returns {size_mismatch, width, height, compared_pixels, differing, max_delta, bbox, tolerance}:
    `differing` counts the pixels with a channel step above TOLERANCE; `max_delta` is the largest
    step of any compared pixel (including those within the tolerance); `bbox` is the rectangle
    (end exclusive, in the whole picture's coordinates) holding every differing pixel, or None.
    Pictures of different sizes are not compared: size_mismatch is True and differing is None."""
    return _scan(a, b, tolerance, mask, crop, False)[0]


def diff_image(a, b, tolerance=0, mask=(), crop=None):
    """An RGB picture of what `compare` found: differing pixels red, masked pixels dark blue, the
    rest a dimmed gray of A, and black outside the crop. None for pictures of different sizes."""
    return _scan(a, b, tolerance, mask, crop, True)[1]


def matches(result, max_diff_pixels=0):
    """Does a `compare` result pass: the same size and at most MAX_DIFF_PIXELS differing."""
    return not result["size_mismatch"] and result["differing"] <= max_diff_pixels


def describe(result):
    """One line for a `compare` result."""
    if result["size_mismatch"]:
        return f"different sizes: {result['size_a'][0]}x{result['size_a'][1]} against {result['size_b'][0]}x{result['size_b'][1]}"
    if not result["differing"]:
        return (f"same ({result['compared_pixels']} pixels compared, largest step {result['max_delta']}"
                f", tolerance {result['tolerance']})")
    return (f"{result['differing']} of {result['compared_pixels']} pixels differ, largest step "
            f"{result['max_delta']}, within {tuple(result['bbox'])}, tolerance {result['tolerance']}")


def _rects(mask):
    if mask and isinstance(mask[0], int):          # one rectangle, not a list of them
        mask = [mask]
    return [tuple(m) for m in (mask or ())]


# ---- steps ------------------------------------------------------------------------------------
def _artifact(run, name):
    """The file the record holds as artifact NAME (also tried with .png), else NAME as a path
    in the project."""
    arts = run.record.data["artifacts"]
    rel = arts.get(name) or arts.get(name + ".png")
    path = run.record.dir / rel if rel else pathlib.Path(run.project, name)
    if not path.is_file():
        have = ", ".join(sorted(arts)) or "none"
        raise Abort(f"no image artifact {name!r} in this record (artifacts: {have}); "
                         f"run.screenshot(...), run.xfb(...) and run.collect/run.artifact save PNGs")
    return path


def _note(run, key, value):
    run.record.data.setdefault("images", {})[key] = value
    run.record.save()


def _load(path):
    try:
        return read_png(path)
    except (OSError, ValueError) as e:
        raise StepFailed(f"cannot read {path}: {e}")


def _region(region):
    return tuple(parse_rect(region) if isinstance(region, str) else region) if region else None


@step()
def image_matches(run, name, reference, tolerance=0, mask=(), crop=None, max_diff_pixels=0):
    """Check the run's image artifact NAME against REFERENCE, a PNG in the project. TOLERANCE:
    the largest per-channel step still counted the same (0: exact). MASK: rectangles (x0, y0, x1,
    y1) to ignore, such as an FPS overlay; CROP: compare only that rectangle; MAX_DIFF_PIXELS:
    how many differing pixels are allowed. The numbers go into run.json under `images`; on a
    FAIL the diff picture is saved as artifact NAME-diff.png. With WIIKIT_UPDATE_IMAGES=1 in the
    environment the artifact becomes the new reference and the step passes."""
    path = _artifact(run, name)
    ref = pathlib.Path(run.project, reference)
    if os.environ.get("WIIKIT_UPDATE_IMAGES"):
        ref.parent.mkdir(parents=True, exist_ok=True)
        shutil.copyfile(path, ref)
        _note(run, name, {"reference": str(reference), "updated": True})
        return None
    if not ref.is_file():
        raise Abort(f"no reference {ref}: run once with WIIKIT_UPDATE_IMAGES=1 (or copy the "
                         f"artifact {name!r} from a record you trust) and commit it")
    ia, ib = _load(ref), _load(path)
    masks, crop = _rects(mask), _region(crop)
    try:
        res = compare(ia, ib, tolerance, masks, crop)
        ok = matches(res, max_diff_pixels)
        diff = None if ok or res["size_mismatch"] else diff_image(ia, ib, tolerance, masks, crop)
    except ValueError as e:
        raise StepFailed(str(e))
    res.update(reference=str(reference), ok=ok, max_diff_pixels=max_diff_pixels)
    if diff is not None:
        stem = name[:-4] if name.lower().endswith(".png") else name
        dest = run.record.dir / f"{stem}-diff.png"
        write_png(dest, diff)
        run.record.artifact(dest.name, dest)
        res["diff"] = dest.name
    _note(run, name, res)
    if not ok:
        raise StepFailed(f"{name} differs from {reference}: {describe(res)}"
                         + (f"; allowed {max_diff_pixels}" if max_diff_pixels else "")
                         + (f"; diff in {res['diff']}" if "diff" in res else ""))
    return None


@step()
def image_changed(run, before, after, region=None, min_delta=2.0, min_pixels=None, tolerance=0):
    """Check that the picture changed between image artifacts BEFORE and AFTER, inside REGION
    (x0, y0, x1, y1; default all). By mean luma: the region's mean luma moved by at least
    MIN_DELTA (0-255). With MIN_PIXELS: instead, at least that many pixels differ by more than
    TOLERANCE per channel (this sees a change that keeps the mean, such as a swap of colours).
    The numbers go into run.json under `images`."""
    ia, ib = _load(_artifact(run, before)), _load(_artifact(run, after))
    region = _region(region)
    try:
        if min_pixels is None:
            la, lb = mean_luma(ia, region), mean_luma(ib, region)
            delta = abs(lb - la)
            ok = delta >= min_delta
            res = {"luma_before": round(la, 2), "luma_after": round(lb, 2), "delta": round(delta, 2),
                   "min_delta": min_delta, "region": region, "ok": ok}
            text = f"mean luma {la:.1f} -> {lb:.1f} (moved {delta:.1f}, wanted {min_delta:g})"
        else:
            res = compare(ia, ib, tolerance, crop=region)
            ok = not res["size_mismatch"] and res["differing"] >= min_pixels
            res.update(min_pixels=min_pixels, region=region, ok=ok)
            text = describe(res) + f" (wanted at least {min_pixels})"
    except ValueError as e:
        raise StepFailed(str(e))
    _note(run, f"changed:{before}:{after}", res)
    if not ok:
        raise StepFailed(f"the picture did not change between {before} and {after}: {text}")
    return None


@step()
def image_unchanged(run, before, after, region=None, within=2.0, max_pixels=None, tolerance=0):
    """The reverse of image_changed: the region's mean luma moved by less than WITHIN, or with
    MAX_PIXELS, at most that many pixels differ by more than TOLERANCE per channel."""
    ia, ib = _load(_artifact(run, before)), _load(_artifact(run, after))
    region = _region(region)
    try:
        if max_pixels is None:
            la, lb = mean_luma(ia, region), mean_luma(ib, region)
            ok = abs(lb - la) < within
            res = {"luma_before": round(la, 2), "luma_after": round(lb, 2), "delta": round(abs(lb - la), 2),
                   "within": within, "region": region, "ok": ok}
            text = f"mean luma {la:.1f} -> {lb:.1f} (moved {abs(lb - la):.1f}, allowed under {within:g})"
        else:
            res = compare(ia, ib, tolerance, crop=region)
            ok = not res["size_mismatch"] and res["differing"] <= max_pixels
            res.update(max_pixels=max_pixels, region=region, ok=ok)
            text = describe(res) + f" (allowed {max_pixels})"
    except ValueError as e:
        raise StepFailed(str(e))
    _note(run, f"unchanged:{before}:{after}", res)
    if not ok:
        raise StepFailed(f"the picture changed between {before} and {after}: {text}")
    return None


@step()
def region_luma(run, name, region=None):
    """The mean luma (0-255) of REGION (x0, y0, x1, y1; default all) of image artifact NAME.
    Returns it and records it in run.json under `images`."""
    try:
        value = mean_luma(_load(_artifact(run, name)), _region(region))
    except ValueError as e:
        raise StepFailed(str(e))
    _note(run, f"luma:{name}", {"region": _region(region), "luma": round(value, 2)})
    return value


@comparison("images")
def compare_records(old, new, opts=None):
    """For each PNG artifact both records hold under one name: the pixel comparison
    (opts["image_tolerance"]: the largest per-channel step still counted the same)."""
    tolerance = (opts or {}).get("image_tolerance", 0)
    pngs = lambda r: {n: pathlib.Path(r["_dir"]) / p for n, p in (r.get("artifacts") or {}).items()  # noqa: E731
                      if p.lower().endswith(".png")}
    px, py = pngs(old), pngs(new)
    lines = []
    for name in sorted(set(px) & set(py)):
        try:
            ix, iy = read_png(px[name]), read_png(py[name])
            res = compare(ix, iy, tolerance)
            lines += [f"image {name}: {ix.info()} | {iy.info()}", f"  {describe(res)}"]
        except (OSError, ValueError) as e:
            lines.append(f"image {name}: cannot compare: {e}")
    return lines or None
