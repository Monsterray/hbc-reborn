"""sdk/mii's drawing (miidraw.c) on the PC, through tests/host/miidraw_host:

- a synthetic RFL_Res.dat built here (no Nintendo data), with RFL's archive
  sizes: a default Mii builds, every part it should have has triangles,
  each expression's face is composited where RFL puts the eyes and mouth,
  a damaged resource is refused, and mii_view and mii_pixels_tall agree
  with a projection worked out by hand;
- a synthetic body: attached, freed, and fuzzed;
- the Wii drawing against a GX that records what it sends
  (tests/host/miigx_host): the registers libogc thinks set are the GPU's,
  and each primitive's TEV set-up, the GPU's faces and effects included;
- with MII_REAL_RES (your own RFL_Res.dat, from HOME > HBC > Save Wii Menu art)
  and MII_REAL_DB (your RFL_DB.dat): every Mii in the database builds.
"""

import hashlib
import math
import os
import pathlib
import random
import re
import struct
import subprocess
import sys
import tempfile
import unittest

root = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(root / "tests" / "lib"))
import testenv  # noqa: E402,F401  tools/ and every test layer on sys.path
import hbc  # noqa: E402
import mii_cues  # noqa: E402
import hostcc  # noqa: E402
import test_miifx  # noqa: E402
import test_sdk_quickstarts  # noqa: E402

# RFL's archives in order, with the file counts a Wii's copy has.
ARCHIVES = [("beard", 4), ("eye", 50), ("eyebrow", 24), ("faceline", 8), ("facetex", 12),
            ("forehead", 72), ("glass", 1), ("glasstex", 10), ("hair", 72), ("mask", 8),
            ("mole", 2), ("mouth", 25), ("mustache", 4), ("nose", 12), ("nline", 12),
            ("nlinetex", 12), ("cap", 72), ("captex", 72)]
TAGS = {"beard": b"berd", "faceline": b"face", "forehead": b"frhd", "glass": b"glas",
        "hair": b"hair", "mask": b"mask", "nose": b"nose", "nline": b"nsln", "cap": b"cap_"}
NO_TEXCOORDS = {"nose", "forehead", "hair", "beard"}
# miidraw.c's hair_colors (the eyebrows' too), opaque.
HAIR = [(30, 26, 24), (56, 32, 21), (85, 38, 23), (112, 64, 36), (114, 114, 120), (73, 54, 26),
        (122, 89, 40), (193, 159, 100)]


def shape(name, empty=False):
    out = TAGS[name]
    if name == "faceline":
        out += struct.pack(">9f", 0, 24.5, 26, 0, 0, 0, 0, 0, 0)   # nose, beard, hair anchors
    if empty:
        return out + struct.pack(">H", 0)
    out += struct.pack(">H", 3) + struct.pack(">9h", 0, 0, 0, 256 * 10, 0, 0, 0, 256 * 10, 0)
    out += struct.pack(">H", 1) + struct.pack(">3h", 0, 0, 16384)
    tex = name not in NO_TEXCOORDS
    if tex:
        out += struct.pack(">H", 3) + struct.pack(">6h", 0, 0, 8192, 0, 0, 8192)
    per = [0, 0, 0] if tex else [0, 0]
    verts = []
    for v in range(3):
        verts += [v, 0] + ([v] if tex else [])
    return out + bytes([1, 3, 0x90] + verts)


# GX's texture formats RFL uses (I4, I8, IA4, IA8, RGB5A3): a tile's texels
# across and down, and the bits a texel.
TILES = {0: (8, 8, 4), 1: (8, 4, 8), 2: (8, 4, 8), 3: (4, 4, 16), 5: (4, 4, 16)}
# The synthetic resource's shape textures: (format, w, h, wrap), as
# MII_TEX_FACE, CAP, NOSELINE, GLASS.
SHAPE_TEX = {"facetex": (5, 16, 16, 0), "captex": (1, 8, 8, 0), "nlinetex": (3, 8, 8, 0), "glasstex": (2, 8, 8, 2)}


def tex_bytes(fmt, w, h, levels=1):
    bw, bh, bits = TILES[fmt]
    n = 0
    for level in range(levels):
        lw, lh = max(w >> level, 1), max(h >> level, 1)
        n += ((lw + bw - 1) // bw) * ((lh + bh - 1) // bh) * bw * bh * bits // 8
    return n


def texture(fmt, w, h, fill, wrap=0):
    bw, bh, bits = TILES[fmt]
    size = ((w + bw - 1) // bw) * ((h + bh - 1) // bh) * bw * bh * bits // 8
    head = struct.pack(">BBHHBB", fmt, 1, w, h, wrap, 0) + bytes(0x1C - 8) + struct.pack(">I", 0x20)
    return head + (fill * size)[:size]


def resource(cut=None):
    body = []
    for name, n in ARCHIVES:
        files = []
        for i in range(n):
            if name in TAGS:
                files.append(shape(name, empty=(name in ("beard", "cap") and i == 0)))
            elif name in ("eye", "mouth"):
                # RGB5A3 opaque: red 0, green full, blue full (white and colour 1)
                files.append(texture(5, 16, 16, struct.pack(">H", 0x83FF)))
            elif name in SHAPE_TEX:
                fmt, w, h, wrap = SHAPE_TEX[name]
                fill = {5: struct.pack(">H", 0x83FF), 3: b"\xff\x80"}.get(fmt, b"\xff")
                files.append(texture(fmt, w, h, fill, wrap=wrap))
            elif name == "eyebrow":   # half see-through (I4 8: alpha 136)
                files.append(texture(0, 8, 8, b"\x88"))
            else:
                files.append(texture(0, 8, 8, b"\xff"))
        offs, at = [], 0
        for f in files:
            offs.append(at)
            at += len(f)
        offs.append(at)
        body.append(struct.pack(">HH", n, max(len(f) for f in files)) +
                    struct.pack(f">{n + 1}I", *offs) + b"".join(files))
    head, offs = 4 + 4 * len(body), []
    at = head
    for b in body:
        offs.append(at)
        at += len(b)
    data = struct.pack(">HH", len(body), 0x39D) + struct.pack(f">{len(offs)}I", *offs) + b"".join(body)
    return data[:cut] if cut else data


def group(entries, base):
    """A BRRES index group at absolute offset base: (name, absolute data
    offset) pairs; returns its bytes and where its names go (after it)."""
    size = 8 + 16 * (len(entries) + 1)
    names, out = b"", bytearray(struct.pack(">II", size, len(entries)) + bytes(16))
    for name, at in entries:
        out += struct.pack(">HHIII", 0, 0, 0, size + len(names), (at - base) & 0xFFFFFFFF)
        names += name.encode() + b"\0"
    return bytes(out) + names


def body(grid=0):
    """A tiny body in the Mii Channel's layout (no Nintendo data): one bone,
    "head", and two objects, the shirt and the trousers, one triangle each,
    as miibody.c reads them (a v9 MDL0 in a BRRES). grid: the shirt a curved
    sheet of grid x grid squares instead (2 * grid ** 2 triangles), for the
    levels of detail; at most 15 (its corners are u8 indices)."""
    m = 0x100                                      # the MDL0
    parts, at = {}, m + 0x40

    def put(name, data):
        nonlocal at
        parts[name] = at
        blob[at:at + len(data)] = data
        at += (len(data) + 15) & ~15
    blob = bytearray(0x1000 + 40 * (grid + 1) ** 2)
    bone = bytearray(0x60)
    struct.pack_into(">II", bone, 0x0C, 0, 0)      # index 0, matrix id 0
    struct.pack_into(">9f", bone, 0x20, 1, 1, 1, 0, 0, 0, 0, 0, 0)
    put("bone", bone)
    corners = [(0, 0, 0), (10, 0, 0), (0, 10, 0)]
    sheet = [(x, y, (x * x + y * y) / 600) for y in range(0, 10 * grid + 1, 10)
             for x in range(0, 10 * grid + 1, 10)] if grid else []
    for name, points in (("shirt", sheet or corners), ("pants", corners)):
        arr = bytearray(0x20) + b"".join(struct.pack(">3f", *v) for v in points)
        struct.pack_into(">IIBBH", arr, 0x14, 1, 4, 0, 12, len(points))   # positions, F32, stride 12
        struct.pack_into(">I", arr, 8, 0x20)
        put(name, arr)
    nrm = bytearray(0x20) + struct.pack(">9f", 0, 0, 1, 0, 0, 1, 0, 0, 1)
    struct.pack_into(">IIBBH", nrm, 0x14, 0, 4, 0, 12, 3)
    struct.pack_into(">I", nrm, 8, 0x20)
    put("nrm", nrm)
    # A palette load (matrix 0 into slot 0), then one triangle: a matrix
    # index, a u8 position and a u8 normal per vertex.
    def tris(*corners):
        return bytes([0x20, 0, 0, 0xB0, 0, 0x90, len(corners) >> 8, len(corners) & 255]) + bytes(
            b for c in corners for b in (0, c, min(c, 2)))
    n = grid + 1
    squares = [(y * n + x, y * n + x + 1, (y + 1) * n + x) for y in range(grid) for x in range(grid)]
    squares += [(y * n + x + 1, (y + 1) * n + x + 1, (y + 1) * n + x) for y in range(grid) for x in range(grid)]
    for i in range(2):
        dl = tris(*sum(squares, ())) if grid and not i else tris(0, 1, 2)
        obj = bytearray(0x50) + dl
        struct.pack_into(">iII", obj, 8, -1, 1 | 2 << 9 | 2 << 11, 0)   # skinned; VCD: matrix, u8 pos, u8 nrm
        struct.pack_into(">II", obj, 0x28, len(dl), 0x50 - 0x24)
        struct.pack_into(">hh", obj, 0x48, i, 0)
        put(f"obj{i}", obj)
    groups = {"bones": [("head", parts["bone"])], "verts": [("shirt", parts["shirt"]), ("pants", parts["pants"])],
              "norms": [("n", parts["nrm"])], "objects": [("shirt", parts["obj0"]), ("pants", parts["obj1"])]}
    sec = {}
    for name, entries in groups.items():
        sec[name] = at
        put(name, group(entries, at))
    blob[m:m + 4] = b"MDL0"
    struct.pack_into(">I", blob, m + 8, 9)
    for i, name in ((1, "bones"), (2, "verts"), (3, "norms"), (8, "objects")):
        struct.pack_into(">I", blob, m + 0x10 + 4 * i, sec[name] - m)
    folder = at
    put("folder", group([("body", m)], folder))
    blob[0:4] = b"bres"
    struct.pack_into(">HH", blob, 4, 0xFEFF, 0)
    struct.pack_into(">H", blob, 0x0C, 0x10)
    blob[0x10:0x14] = b"root"
    blob[0x18:0x18 + 0xE0] = group([("3DModels(NW4R)", folder)], 0x18).ljust(0xE0, b"\0")
    return bytes(blob[:at])


def f32(x):
    """x rounded to a C float."""
    return struct.unpack("<f", struct.pack("<f", x))[0]


def gu_perspective(fovy, aspect, n, f):
    """libogc's gu.c guPerspective, one float rounding per C operation."""
    angle = f32(f32(fovy * 0.5) * f32(0.01745329252))    # DegToRad
    cot = f32(1 / f32(math.tan(angle)))
    tmp = f32(1 / f32(f - n))
    return [[f32(cot / aspect), 0, 0, 0], [0, cot, 0, 0],
            [0, 0, f32(-n * tmp), f32(-f32(f * n) * tmp)], [0, 0, -1, 0]]


def gu_look_at(eye, up, target):
    """libogc's gu.c guLookAt with its C c_guVecNormalize and c_guVecCross."""
    def normalize(v):
        m = f32(f32(f32(v[0] * v[0]) + f32(v[1] * v[1])) + f32(v[2] * v[2]))
        m = f32(1 / f32(math.sqrt(m)))
        return [f32(c * m) for c in v]

    def cross(a, b):
        return [f32(f32(a[1] * b[2]) - f32(a[2] * b[1])), f32(f32(a[2] * b[0]) - f32(a[0] * b[2])),
                f32(f32(a[0] * b[1]) - f32(a[1] * b[0]))]

    def row(v):
        dot = f32(f32(f32(eye[0] * v[0]) + f32(eye[1] * v[1])) + f32(eye[2] * v[2]))
        return [*v, -dot]
    look = normalize([f32(e - t) for e, t in zip(eye, target)])
    right = normalize(cross(up, look))
    return [row(right), row(cross(look, right)), row(look)]


def read_rgba(path):
    data = path.read_bytes()
    head, body = data.split(b"\n", 1)
    w, h, ws, wt = map(int, head.split())
    return w, h, body


@hostcc.requires_cc
class MiiDrawTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.tmp = tempfile.TemporaryDirectory()
        cls.dir = pathlib.Path(cls.tmp.name)
        cls.exe = hostcc.build("miidraw_host", [
            "-std=c99", "-O2", "-Wall", "-Wextra", "-Werror", "-D_CRT_SECURE_NO_WARNINGS", "-DMII_NO_OGC",
            "-I", root / "sdk/mii", *(root / "sdk/mii" / f for f in ("mii.c", "miidraw.c", "miibody.c", "miifx.c")),
            root / "tests/host/miidraw_host/main.c", *([] if os.name == "nt" else ["-lm"])])

    @classmethod
    def tearDownClass(cls):
        cls.tmp.cleanup()

    def run_host(self, res, *args):
        out = self.dir / "out"
        out.mkdir(exist_ok=True)
        for f in out.iterdir():
            f.unlink()
        r = subprocess.run([str(self.exe), str(res), *map(str, args), str(out)],
                           capture_output=True, text=True, timeout=120)
        return r, out

    def test_synthetic_default_mii(self):
        res = self.dir / "RFL_Res.dat"
        res.write_bytes(resource())
        r, out = self.run_host(res)
        self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
        parts = dict(line.split(": ", 1) for line in r.stdout.splitlines() if line.startswith("part "))
        for name in ("faceline", "mask", "nose", "noseline", "hair", "forehead", "torso", "hips",
                     "leg", "shoe", "arm", "hand", "neck"):
            self.assertFalse(parts[f"part {name}"].startswith("0 vertices"), (name, r.stdout))
        self.assertTrue(parts["part beard"].startswith("0 vertices"))   # the default has none
        self.assertTrue(parts["part glass"].startswith("0 vertices"))
        # Each expression's face: 128 square, the eyes and the mouth drawn
        # where RFL puts them (eyes about 18-30 of 64 down, mouth about 29-35),
        # clear above the eyebrows.
        for e in range(7):
            w, h, px = read_rgba(out / f"mask_{e}.rgba")
            self.assertEqual((w, h, len(px)), (128, 128, 128 * 128 * 4))
            alpha = lambda x, y: px[4 * (y * w + x) + 3]
            covered = [y for y in range(h) if any(alpha(x, y) for x in range(w))]
            self.assertTrue(covered, e)
            self.assertGreater(min(covered), 20, e)
            self.assertLess(max(covered), 100, e)
            # Straight colour, as RFL's capture (issue #58): the half
            # see-through eyebrows keep their hair colour, not times alpha.
            soft = {tuple(px[i:i + 4]) for i in range(0, len(px), 4) if px[i + 3] == 136}
            self.assertTrue(soft, e)
            self.assertTrue(all(any(all(abs(a - b) <= 1 for a, b in zip(p, c)) for c in HAIR) for p in soft),
                            (e, soft))
        self.assertTrue((out / "mii.obj").stat().st_size > 1000)
        # mii_model_opts: the normal face and those asked for, at their size.
        self.assertIn("opts: expressions 0x21, 32 px", r.stdout)
        self.check_pack(r.stdout)
        self.check_head_lods(r.stdout, real=False)
        self.check_konst(r.stdout)
        # The cache: the same Mii twice shares everything (each part, the
        # face); faces rebuilt at 32 px replace the 128 px ones in it; with
        # both models freed, nothing is left.
        m = re.search(r"cache: (\d+) of (\d+) parts and the face shared; entries (\d+) (\d+) (\d+) (\d+), "
                      r"users (\d+) (\d+) (\d+) (\d+); bytes (\d+) then (\d+)", r.stdout)
        self.assertTrue(m, r.stdout)
        self.assertEqual(m[1], m[2])
        entries, users = [int(m[k]) for k in range(3, 7)], [int(m[k]) for k in range(7, 11)]
        self.assertGreaterEqual(users[0], 2 * entries[0])   # synthetic parts repeat within a Mii too
        self.assertEqual(entries[2], entries[0])     # 32 px faces in place of the 128 px ones
        self.assertGreater(entries[1], entries[0])   # one model moved: both sizes held
        self.assertEqual((entries[3], users[3]), (0, 0))
        self.assertLess(int(m[12]), int(m[11]))

    def check_head_lods(self, stdout, real):
        # Coarser heads: valid levels, never more triangles than the level
        # before; with the Wii's own faces, each level fewer and the last
        # under 60% of the whole (each level may change a part by half a
        # pixel where it is drawn, so how far they go depends on the Mii).
        m = re.search(r"headlod: (\d+) (\d+) (\d+) (\d+) (\d+) triangles, (\d+) bad", stdout)
        self.assertTrue(m, stdout)
        tris = [int(m[k]) for k in range(1, 6)]
        self.assertEqual(m[6], "0", stdout)
        self.assertEqual(tris, sorted(tris, reverse=True), stdout)
        if real:
            self.assertEqual(len(set(tris)), 5, stdout)
            self.assertLess(tris[3], tris[0] * 0.6, stdout)
        return tris

    def test_head_lods_real_faces(self):
        if not os.environ.get("MII_REAL_RES"):
            self.skipTest("set MII_REAL_RES to your own RFL_Res.dat")
        for sex in ("0", "1"):
            r, _ = self.run_host(os.environ["MII_REAL_RES"], "-d", sex, "64", "64", "5")
            self.assertEqual(r.returncode, 0, r.stdout)
            print("head levels:", self.check_head_lods(r.stdout, real=True))
            # Strips: every triangle back, the same way round, and far fewer
            # vertices sent than as separate triangles.
            m = re.search(r"strips: (\d+) triangles sent as (\d+) vertices \((\d+) as triangles\), (\d+) wrong",
                          r.stdout)
            self.assertTrue(m, r.stdout)
            self.assertEqual(m[4], "0", r.stdout)
            self.assertLess(int(m[2]), int(m[3]) * 0.6, r.stdout)
            print("strips:", m[0])
            self.check_konst(r.stdout)

    def check_konst(self, stdout):
        # Round 2 (RFLDrawOpaCore): each part's colour is a TEV konstant at
        # RFL's full precision. The forehead, nose and faceline share the
        # skin's (before, the forehead and nose took the skin at RGB5A3's 5
        # bits to match a face texture baked with it); the cap the favourite
        # colour, the glasses theirs, hair and beard theirs.
        skin = [(240, 216, 196), (255, 188, 128), (216, 136, 80), (255, 176, 144), (152, 80, 48), (82, 46, 28)]
        m = re.search(r"skin:((?: [0-9a-f]{8}){6}); (\d) of 6 one konstant", stdout)
        self.assertTrue(m, stdout)
        self.assertEqual(m[1].split(), [f"{r:02x}{g:02x}{b:02x}ff" for r, g, b in skin], stdout)
        self.assertEqual(m[2], "6", stdout)
        fav3, glass2, hair4, hair5 = (128, 200, 40), (152, 24, 16), (114, 114, 120), (73, 54, 26)
        want = " ".join(f"{name} {r:02x}{g:02x}{b:02x}ff" for name, (r, g, b) in
                        (("cap", fav3), ("glass", glass2), ("hair", hair4), ("beard", hair5)))
        self.assertIn(f"konst: {want}", stdout)

    def test_shape_textures_keep_their_format(self):
        """Round 2: the face, cap, nose line and glasses textures stay as
        RFL_Res.dat holds them (RFLiInitTexRes: its format, size and wrap;
        the Wii uploads those bytes, TEV colours them), here I8, IA8 and
        RGB5A3 from the synthetic resource; a face is RGB5A3. mii_tex_size
        counts whole tiles of each format RFL uses, each smaller level half
        the last (at least 1 texel), and 0 for a format RFL does not use."""
        res = self.dir / "RFL_Res.dat"
        res.write_bytes(resource())
        r, _ = self.run_host(res)
        self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
        tex = {int(m[1]): m.groups()[1:] for m in re.finditer(
            r"^tex (\d): fmt (\d+) (\d+)x(\d+) wrap (\d)/(\d) levels (\d+) bytes (\d+)$", r.stdout, re.M)}
        want = {0: SHAPE_TEX["facetex"], 1: SHAPE_TEX["captex"], 2: SHAPE_TEX["nlinetex"]}   # no glasses
        for i, (fmt, w, h, wrap) in want.items():
            self.assertEqual(tex.get(i), tuple(map(str, (fmt, w, h, wrap, 0, 1, tex_bytes(fmt, w, h)))), r.stdout)
        self.assertNotIn(3, tex, r.stdout)
        self.assertEqual(tex.get(4), tuple(map(str, (5, 128, 128, 0, 0, 3, tex_bytes(5, 128, 128, 3)))), r.stdout)
        sizes = re.search(r"^texsize: (.*); rgb5a3 (\d+) (\d+)$", r.stdout, re.M)
        self.assertTrue(sizes, r.stdout)
        for item in sizes[1].split():
            fmt, rest = item.split("/")
            dims, got = rest.split("=")
            w, h, levels = map(int, dims.split("x"))
            fmt = int(fmt)
            self.assertEqual(int(got), tex_bytes(fmt, w, h, levels) if fmt in TILES else 0, item)
        self.assertEqual((int(sizes[2]), int(sizes[3])), (tex_bytes(5, 128, 128), tex_bytes(5, 128, 128, 3)))
        self.assertEqual(int(sizes[3]), 32768 + 8192 + 2048)   # 128, 64 and 32 px: 42 KiB

    def test_mask_levels(self):
        """Round 2: a face has RFL's levels (RFLiMakeTexture, RFL_Model.c's
        max_lod): each half the last down to 32 px, so 256, 128, 64 and 32 px
        faces have 4, 3, 2 and 1, in RGB5A3 one after another. Each level is
        drawn afresh at its own size, not filtered down: level l of the 256 px
        face is the 256 >> l px face, byte for byte."""
        res = self.dir / "RFL_Res.dat"
        res.write_bytes(resource())
        r, _ = self.run_host(res)
        self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
        m = re.search(r"^masklevels: (.*); (\d+) levels differ$", r.stdout, re.M)
        self.assertTrue(m, r.stdout)
        got = [tuple(map(int, re.split("[=/]", item))) for item in m[1].split()]
        self.assertEqual(got, [(s, n, tex_bytes(5, s, s, n)) for s, n in ((256, 4), (128, 3), (64, 2), (32, 1))])
        self.assertEqual(m[2], "0", r.stdout)

    def check_pack(self, stdout):
        # Packed meshes: fewer vertices than corners, each within its fixed
        # point's step; RGB5A3 within its bits, cut as the GPU's copy cuts
        # them (2.5.0: through 6 bits, then truncated: 4-bit colour 17,
        # alpha 3 bits 37; rounded, they were 8 and 18).
        m = re.search(r"pack: (\d+) corners, (\d+) vertices; largest error: position ([\d.]+), "
                      r"normal ([\d.]+), coordinate ([\d.]+); rgb5a3 colour (\d+), alpha (\d+)", stdout)
        self.assertTrue(m, stdout)
        corners, verts = int(m[1]), int(m[2])
        self.assertLess(verts, corners)
        self.assertLess(float(m[3]), 0.01)
        self.assertLess(float(m[4]), 0.01)
        self.assertLess(float(m[5]), 0.001)
        self.assertLessEqual(int(m[6]), 17)
        self.assertLessEqual(int(m[7]), 37)
        return corners, verts

    def test_view_frames_the_mii(self):
        """mii_view and mii_pixels_tall against a projection worked out here
        by hand: fovy 20 degrees, the eye on +Z at the Mii's middle, far
        enough that the Mii's height and width with `margin` on each side
        fit; near and far one bounding radius (top + half width) either side;
        the matrices as libogc's guPerspective and guLookAt make them. Then
        the Mii's top lands at 1 / (1 + 2 margin) of the half-height (when
        the height decides), and mii_pixels_tall is its height through
        proj[1][1] at the Mii's middle's distance. Before 2.0.1 neither call
        built on a PC, and nothing checked them."""
        res = self.dir / "RFL_Res.dat"
        res.write_bytes(resource())
        t = math.tan(math.radians(10))
        full_top = None
        for aspect, margin, head_only in ((4 / 3, 0.05, 0), (16 / 9, 0, 1), (0.25, 0.1, 0)):
            with self.subTest(aspect=aspect, margin=margin, head_only=head_only):
                r = subprocess.run([str(self.exe), str(res), str(self.dir)], capture_output=True, text=True,
                                   timeout=60, env=dict(os.environ, MII_VIEW=f"{aspect} {margin} {head_only}"))
                self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
                rows = [line.split() for line in r.stdout.splitlines()]
                head = next(row for row in rows if row[:1] == ["view"] and row[2:3] == ["bounds"])
                self.assertEqual(head[1], "0")
                top, half = float(head[3]), float(head[4])
                if not head_only:
                    full_top = top
                proj =[list(map(float, row[1:])) for row in rows if row[0] == "proj"]
                view = [list(map(float, row[1:])) for row in rows if row[0] == "view" and row[2] != "bounds"]
                tall, placed = (float(x) for x in next(row for row in rows if row[0] == "tall")[1::2])

                need_h, need_w = top * (1 + 2 * margin) / 2, half * (1 + 2 * margin) / aspect
                ez, ty, radius = max(need_h, need_w) / t, top / 2, top + half
                near, far = max(ez - radius, 1), ez + radius
                want_proj = [[1 / t / aspect, 0, 0, 0], [0, 1 / t, 0, 0],
                             [0, 0, -near / (far - near), -far * near / (far - near)], [0, 0, -1, 0]]
                want_view = [[1, 0, 0, 0], [0, 1, 0, -ty], [0, 0, 1, -ez]]
                for got, want in ((proj, want_proj), (view, want_view)):
                    for g, w in zip(sum(got, []), sum(want, [])):
                        self.assertAlmostEqual(g, w, delta=1e-4 * max(1, abs(w)))

                def clip(x, y, z):   # a model point through view and proj: NDC x, y, depth
                    e = [sum(a * b for a, b in zip(row, (x, y, z, 1))) for row in view]
                    c = [sum(a * b for a, b in zip(row, (*e, 1))) for row in proj]
                    return c[0] / c[3], c[1] / c[3], c[2] / c[3]
                # The Mii's top and side reach the frame less the margin; the
                # one that decides touches it.
                y_top, x_side = clip(0, top, 0)[1], clip(half, ty, 0)[0]
                self.assertLessEqual(y_top, 1 / (1 + 2 * margin) + 1e-5)
                self.assertLessEqual(x_side, 1 / (1 + 2 * margin) + 1e-5)
                self.assertAlmostEqual(max(y_top, x_side), 1 / (1 + 2 * margin), places=4)
                self.assertAlmostEqual(clip(0, 0, 0)[1], -y_top, places=4)
                # Everything within the radius is between near and far (GX's depth, -1 .. 0).
                for z in (-radius, radius):
                    self.assertTrue(-1 - 1e-5 <= clip(0, ty, z)[2] <= 1e-5, z)

                # mii_pixels_tall goes by the whole Mii (full_top), at its
                # middle: ez from the eye, or placed twice the size, 500
                # further and 30 to the side, ez + 500; in a 480-line viewport.
                self.assertAlmostEqual(tall, full_top / t * 240 / ez, delta=1e-4 * tall)
                self.assertAlmostEqual(placed, 2 * full_top / t * 240 / (ez + 500), delta=1e-4 * placed)

    def test_face_size_for_pixels(self):
        """mii_face_pixels and mii_mask_size_for (2.5.0): the face texture's
        height on screen scales with the Mii's, and the size picked for a Mii
        25, 50, ... 3200 px tall is the smallest of 32 to 256 with a texel
        for each of those pixels (256 past that). With MII_REAL_RES, the
        texture spans a third to three fifths of a short, middling and tall
        Mii (its features in the middle of it)."""
        res = self.dir / "RFL_Res.dat"
        res.write_bytes(resource())
        cases = [(str(res), [])]
        if os.environ.get("MII_REAL_RES"):
            cases += [(os.environ["MII_REAL_RES"], ["-d", "0", h, "64", "0"]) for h in ("0", "64", "127")]
        for path, mii in cases:
            with self.subTest(res=path, mii=mii):
                r = subprocess.run([str(self.exe), path, *mii, str(self.dir)], capture_output=True, text=True,
                                   timeout=60, env=dict(os.environ, MII_VIEW="0.6 0.04 0"))
                self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
                row = next(line.split() for line in r.stdout.splitlines() if line.startswith("face "))
                face, sizes = float(row[1]), [int(x) for x in row[3:]]
                self.assertGreater(face, 0)
                for k, size in enumerate(sizes):
                    need = face * 25 * 2 ** k / 100
                    self.assertGreaterEqual(size, min(need, 256), (k, sizes))
                    self.assertTrue(size == 32 or size / 2 < need, (k, sizes))
                if mii:
                    self.assertTrue(33 <= face <= 62, face)

    def test_view_matches_libogc(self):
        """The PC's mii_view against libogc's own guPerspective and guLookAt
        (gu.c, the C versions, transcribed step by step in float below) for
        the same eye, near and far, over aspects, margins and the head only:
        every entry within 4 float steps. Not bit for bit: libogc's DegToRad
        constant, its -n * (1 / (f - n)) and its normalize (on the Wii a
        paired-single frsqrte, 1.0 - 2^-24 for 2 in 5 distances) round
        differently, so the Wii build calls libogc itself (WiiCameraTest)."""
        res = self.dir / "RFL_Res.dat"
        res.write_bytes(resource())
        for aspect, margin, head_only in ((4 / 3, 0.05, 0), (16 / 9, 0, 1), (0.25, 0.1, 0), (1, 0.3, 1),
                                          (2.5, 0.02, 0), (0.6, 0, 0)):
            with self.subTest(aspect=aspect, margin=margin, head_only=head_only):
                r = subprocess.run([str(self.exe), str(res), str(self.dir)], capture_output=True, text=True,
                                   timeout=60, env=dict(os.environ, MII_VIEW=f"{aspect} {margin} {head_only}"))
                self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
                rows = [line.split() for line in r.stdout.splitlines()]
                head = next(row for row in rows if row[:1] == ["view"] and row[2:3] == ["bounds"])
                top, half = float(head[3]), float(head[4])
                proj = [list(map(float, row[1:])) for row in rows if row[0] == "proj"]
                view = [list(map(float, row[1:])) for row in rows if row[0] == "view" and row[2] != "bounds"]
                eye = (0.0, f32(top / 2), -view[2][3])     # the PC's view is only a move
                radius = f32(top + half)
                near, far = max(f32(eye[2] - radius), 1.0), f32(eye[2] + radius)
                want_proj = gu_perspective(20, f32(aspect), near, far)
                want_view = gu_look_at(eye, (0.0, 1.0, 0.0), (0.0, eye[1], 0.0))
                for got, want in ((proj, want_proj), (view, want_view)):
                    for g, w in zip(sum(got, []), sum(want, [])):
                        self.assertLessEqual(abs(g - w), 4 * 2 ** -23 * max(abs(g), abs(w)), (got, want))

    def test_damaged_resource_refused(self):
        good = resource()
        for bad in (good[:100], good[:len(good) // 2], b"\0\x12\x03\x9c" + good[4:],
                    b"\0\x11" + good[2:]):
            res = self.dir / "bad.dat"
            res.write_bytes(bad)
            r, _ = self.run_host(res)
            self.assertEqual(r.returncode, 1, r.stdout)
            self.assertTrue(r.stdout.startswith("res: ") or r.stdout.count("model: "), r.stdout)

    def bodies(self, *names):
        """A synthetic body, a 15 x 15 sheet (body(15)), and with
        MII_REAL_BODIES the user's own bodies NAMES: [(name, path)]."""
        sheet = self.dir / "sheet.brres"
        sheet.write_bytes(body(15))
        real = os.environ.get("MII_REAL_BODIES")
        return [("sheet", sheet)] + [(name, pathlib.Path(real) / name) for name in names if real]

    def test_body_lods(self):
        # Levels of detail: four, each list the body's own vertices, fewer
        # triangles each level (each may move the surface half a pixel where
        # it is drawn), the last under 40%. The sheet's 450 + 1 triangles;
        # the user's own bodies with MII_REAL_BODIES.
        for name, path in self.bodies("maleBody.brres", "femaleBody.brres"):
            r = self.run_body(path, MII_LOD="1")
            self.assertEqual(r.returncode, 0, r.stdout)
            full = int(re.search(r"lod 0: (\d+) triangles", r.stdout)[1])
            if name == "sheet":
                self.assertEqual(full, 2 * 15 * 15 + 1)
            levels = re.findall(r"lod (\d): (\d+) triangles, (\d+) vertices sent, moved at most ([\d.]+), "
                                r"(\d+) bad", r.stdout)
            self.assertEqual(len(levels), 4, r.stdout)
            last = full
            for level, tris, sent, moved, bad in levels:
                tris = int(tris)
                self.assertEqual(bad, "0", r.stdout)
                self.assertLess(tris, last, r.stdout)
                self.assertLess(int(sent), 3 * tris * 0.7, r.stdout)   # strips, not separate triangles
                last = tris
            self.assertLess(last, full * 0.4, r.stdout)
            if name != "sheet":
                print(name, r.stdout.split("lod 0", 1)[1].strip().replace("\n", "; "))

    def test_pose_memo(self):
        # A Mii posed at a frame another Mii was posed at takes the body's
        # remembered pose: one hit, the same bones, bit for bit. The sheet
        # has no animation (its pose is the bind pose, the same at every
        # frame), so it shows the hit; only a real body's Walk can show a
        # wrong pose taken.
        for name, path in self.bodies("maleBody.brres"):
            r = self.run_body(path)
            self.assertEqual(r.returncode, 0, r.stdout)
            self.assertEqual([line for line in r.stdout.splitlines() if line.startswith("memo:")],
                             ["memo: hits 1, same 1"], name)

    def test_shadow_under_feet(self):
        # The shadow under the feet at every height and build (sdk/mii
        # 1.5.1), 0 to 128 every 8, both bodies. On the floor: within 1.5
        # of the lowest skinned vertex in Wait (it lies 0.1 over Y = 0; Wait
        # holds the feet up to 0.8 off the bind pose's floor, on a tall thin
        # Mii; it was ground + 0.1, 33 up a tall wide Mii's legs, 30 under
        # a short one's feet). Centred under the ankles
        # within 5 in Wait and Walk: Walk's stride sways the ankles' midpoint
        # up to 4 from the root the shadow follows, under a seventh of the
        # narrowest shadow's half side (18).
        if not os.environ.get("MII_REAL_BODIES"):
            self.skipTest("set MII_REAL_BODIES")
        for name in ("maleBody.brres", "femaleBody.brres"):
            r = self.run_body(pathlib.Path(os.environ["MII_REAL_BODIES"]) / name)
            self.assertEqual(r.returncode, 0, r.stdout)
            m = re.search(r"shadow sizes: (\d+), y off ([\d.]+) at .*, centre off ([\d.]+) at", r.stdout)
            self.assertTrue(m, r.stdout)
            self.assertEqual(int(m[1]), 17 * 17, m[0])
            self.assertLess(float(m[2]), 1.5, m[0])
            self.assertLess(float(m[3]), 5, m[0])
            print(name, m[0])

    def run_body(self, body, anim=None, frame=0, size=("64", "64"), **extra):
        res = self.dir / "RFL_Res.dat"
        res.write_bytes(resource())
        env = dict(os.environ, MII_BODY=str(body), MII_FRAME=str(frame), **extra)
        if anim:
            env["MII_ANIM"] = anim
        out = self.dir / "out"
        out.mkdir(exist_ok=True)
        return subprocess.run([str(self.exe), str(res), "-d", "0", size[0], size[1], "5", str(out)],
                              capture_output=True, text=True, timeout=120, env=env)

    def test_body_refused(self):
        # Not a BRRES, a BRRES header with nothing behind it, random bytes.
        for data in (b"not a model at all" * 10, b"bres\xfe\xff\0\0" + bytes(56),
                     b"bres\xfe\xff\0\0\0\0\x10\0\0\x10\0\x01" + random.Random(4000).randbytes(4000)):
            body = self.dir / "body.brres"
            body.write_bytes(data)
            r = self.run_body(body)
            self.assertEqual(r.returncode, 1, r.stdout)
            self.assertIn("body: ", r.stdout)

    def test_body_attach_refers_to_the_callers_copy(self):
        # 2026-12-08 Q55: mii_body_attach refers to the caller's buffer, as
        # mii_res_attach does, and mii_body_free leaves it (it free()d it,
        # here a static buffer: the host crashed).
        path = self.dir / "tiny.brres"
        path.write_bytes(body())
        r = subprocess.run([str(self.exe), "--attach", str(path)], capture_output=True, text=True, timeout=60)
        self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
        self.assertEqual(r.stdout.splitlines()[:2], ["attach 0: 1 bones, 2 objects, 1 + 1 triangles",
                                                     "after free: intact"])

    def test_anim_frame_without_a_body(self):
        # 2026-12-08 audit N1: mii_anim_frame(NULL, ...) read through NULL;
        # mii_body_anim and mii_anim_face take NULL. No body: frames
        # run on (60 a second), never done.
        path = self.dir / "tiny.brres"
        path.write_bytes(body())
        r = subprocess.run([str(self.exe), "--attach", str(path)], capture_output=True, text=True, timeout=60)
        self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
        self.assertEqual(r.stdout.splitlines()[2], "no body, 1 s: frame 60, done 0")

    def anim_lines(self):
        """miidraw_host --anim's output, run once for the class's seven tests."""
        cls = type(self)
        if not hasattr(cls, "anim_out"):
            cls.anim_out = hostcc.run(self, [self.exe, "--anim"], text=True).stdout
        return cls.anim_out

    def test_anim_fade_is_the_channels_ten_frames(self):
        # Drawing 2.1.0: the Mii Channel cross-fades in a straight line,
        # the new animation's weight up 0.1 a frame (rate 0x803be484 in its
        # program), so from_weight is 1 at the change and 0 from frame 10.
        # Before 2.1.0 mii_fade_weight was a smoothstep over a length the
        # caller gave; that one is mii_fade_smooth now.
        out = self.anim_lines()
        self.assertIn("fade: 1.000 0.900 0.800 0.700 0.600 0.500 0.400 0.300 0.200 0.100 0.000 0.000, "
                      "half a frame 0.950, smooth half 0.500\n", out)

    def test_anim_speed_and_rates(self):
        # The channel's speed: 0.6 over the height's body scale
        # (0.5 + 0.77 h / 128); Walk 1.45 x speed, Run 4.0 x speed (Miis
        # made in groups) or 2.2 x speed (made one at a time; which screen
        # is which not checked), Wait 1 (0 on an Empty body, which
        # stands still), any other 1; no body 1.
        out = self.anim_lines()
        self.assertIn("speed: 0 1.200, 64 0.678, 127 0.475\n", out)
        self.assertIn("rate at 0.5: Walk 0.725, Run 2.000, Run slow 1.100, Wait 1.000, Greeting 1.000, "
                      "none 1.000\n", out)
        self.assertIn("empty Wait rate 0.000\n", out)

    def test_anim_cues(self):
        # The frames the channel acts on, met frame by frame as an app
        # does: a looping animation's cues again each time round (Walk and
        # Run 40 frames here), a one-shot's once; each slap smoke a frame
        # before its thud. A cue fires when from <= frame < to, once, even
        # in uneven steps (Walk at its rate for a Mii of height 64).
        # The table is tests/lib/mii_cues.py's (test_avatar.py plays it too).
        out = self.anim_lines()
        for name, to in (("bodyWalk", 80), ("bodyRun", 80), ("bodySlap_00", 200), ("bodySlap_03", 200),
                         ("bodyGetDown", 60), ("bodySlip_00", 60), ("bodysnart_01", 60), ("bodyGreeting", 200),
                         ("bodyTalk", 1)):
            met = ", ".join(f"{f} {kind}" for f, kind in mii_cues.met(name, to))
            self.assertIn(f"cues {name}: {met}\n", out)
        self.assertIn("cue edges: at 13 1, before 13 0, to 13 1, out of 2 2 (13 33), stepped 20 of 20\n", out)

    def test_anim_cues_from_a_restart(self):
        # mii_anim_cues_from (drawing 2.1.1), the start of each frame's cue
        # window: the last frame while the animation goes on; a frame
        # before this one when it is new or begun again. mii_anim_frame
        # never wraps a loop, so a loop's frame falls back only when the
        # app starts it over: 59eac4e moved the last frame a lap back then
        # (avatar.c), which gave bodyRun's step at 35 again, a stray
        # Nc_run_smoke01 (2026-12-08 audit F1). A cue at a new animation's
        # first frame (bodyTalk's mark at 0) still comes.
        out = self.anim_lines()
        self.assertIn("cues from: on 30.00, run again 1.64 with 0 cues (lap back 1), new Talk -0.50 with 1, "
                      "Greeting again 0.00\n", out)

    # HBC's avatar playing these (its rates, cues, a restarted loop, face
    # modes and effects) runs on the PC in tests/host/test_avatar.py.

    def test_anim_face_modes(self):
        # mii_anim_face, as the channel sets the face for each action:
        # talking (3) for both talks, eyes shut (4) asleep and through the
        # sneeze, blinking (2) for the rest, waking, slaps, slips and
        # Wallow too (it shows no smile, anger, sorrow or surprise); on an
        # Empty body Normal (1) in place of blinking; KEEP (0) without one.
        out = self.anim_lines()
        self.assertIn("face modes: Wait 2 Walk 2 Run 2 Greeting 2 Talk 3 Talk_01 3 Catnap_00 4 Catnap_01 2 "
                      "Slap_00 2 Slap_03 2 GetDown 2 Slip_00 2 Slip_01 2 snart_00 4 snart_01 4 Wallow 2, none 0, "
                      "empty Wait 1 Talk 3", out)

    def test_anim_blink_and_talk_cadence(self):
        # The channel's face over 6000 frames from seed 1. Blinking: the
        # phase steps 0 to 2 a frame (1 on average) round 300, eyes shut
        # from 295: a blink of about 5 frames about every 300 (5 s).
        # Talking: from 60 the mouth opens at 68 and at 75 goes back to 60,
        # or 1 in 5 times to 0, a pause of about a second: openings about
        # 7 frames long, about 8 shut between (about 15 a round), with the
        # pauses about 21 on average. A seed gives the same face; KEEP and
        # the mode it has leave it; two frames a step blink as often a
        # frame.
        out = self.anim_lines()
        m = re.search(r"blink: (\d+) blinks, gap ([\d.]+), length ([\d.]+), same seed 1, kept 1\n", out)
        self.assertTrue(m, out)
        blinks, gap, length = int(m.group(1)), float(m.group(2)), float(m.group(3))
        self.assertTrue(17 <= blinks <= 22 and 280 < gap < 320 and 4 < length < 6.5, m.group(0))
        m = re.search(r"talk: (\d+) openings, open ([\d.]+), shut ([\d.]+), pauses (\d+)\n", out)
        self.assertTrue(m, out)
        opens, open_, shut, pauses = int(m.group(1)), float(m.group(2)), float(m.group(3)), int(m.group(4))
        self.assertTrue(180 < opens < 260 and 5 < open_ < 10 and 14 < shut < 28, m.group(0))
        self.assertTrue(0.12 < pauses / opens < 0.3, m.group(0))
        m = re.search(r"blink at 2 frames a step: (\d+) blinks in 3000 steps; eyes shut 5, normal 0, null 0\n", out)
        self.assertTrue(m and 17 <= int(m.group(1)) <= 22, out)

    def test_anim_face_constants(self):
        # The constants the cadence above does not pin (2026-12-08 audit
        # F4: each of these mutations passed it), one at a time: blinking
        # starts anywhere below 250, talking at 60 to 65 (60 + up to 5),
        # the mouth opens at 68 (Normal 0 at 67.99, OpenMouth 6 at 68), and
        # past 75 talk goes back to 60, or to 0 about 1 time in 5.
        out = self.anim_lines()
        m = re.search(r"face starts: blink 0 to 249, talk 60 to 64; mouth at 67\.99 0, at 68 6; "
                      r"talk back to 0 (\d+), 60 (\d+), other 0\n", out)
        self.assertTrue(m, out)
        to0, to60 = int(m.group(1)), int(m.group(2))
        self.assertEqual(to0 + to60, 2000, m.group(0))
        self.assertTrue(300 < to0 < 500, m.group(0))

    def test_art_read(self):
        # mii_art_read, the one reader under mii_res_load, mii_body_load and
        # mii_fx_load: the whole file; no file MII_E_NO_FILE (-15), an empty
        # one MII_E_FORMAT (-2), each leaving no buffer.
        whole, empty = self.dir / "art.bin", self.dir / "empty.bin"
        whole.write_bytes(bytes([7]) + bytes(4999))
        empty.write_bytes(b"")
        for path, want in ((whole, "read 0: 5000 bytes, first 7"), (self.dir / "none.bin", "read -15: 0 bytes, first -1"),
                           (empty, "read -2: 0 bytes, first -1")):
            r = subprocess.run([str(self.exe), "--read", str(path)], capture_output=True, text=True, timeout=60)
            self.assertEqual(r.stdout.strip(), want, r.stderr)

    def fuzz(self, body, n, seed):
        r = subprocess.run([str(self.exe), "--fuzz", str(body), str(n), str(seed)],
                           capture_output=True, text=True, timeout=600)
        self.assertEqual(r.returncode, 0, f"seed {seed}: {r.stdout}{r.stderr}")
        return r.stdout

    def test_body_fuzz(self):
        # Seeded mutations of a body, each attached and freed (2026-12-08
        # audit T1; history/1.11.md's one WSL run was never checked in), on
        # the synthetic body: it reaches the BRRES and MDL0 parsers, but it
        # has no animations or materials (docs/review.md's open items).
        seed = self.dir / "seed.brres"
        seed.write_bytes(body())
        out = self.fuzz(seed, 2000, 1)
        self.assertNotIn(" 0 attached", out, "some mutations still attach")

    @unittest.skipUnless(os.environ.get("MII_REAL_BODIES"), "set MII_REAL_BODIES for the user's own body")
    def test_body_fuzz_real(self):
        # The same on the user's own maleBody.brres, which has all of it;
        # MII_FUZZ_N runs more by hand (a long run: MII_FUZZ_N=200000, and
        # build miidraw_host with -fsanitize=address to see reads a crash
        # would not show).
        n = int(os.environ.get("MII_FUZZ_N", "300"))
        out = self.fuzz(pathlib.Path(os.environ["MII_REAL_BODIES"]) / "maleBody.brres", n, 1)
        print(out.strip())

    @unittest.skipUnless(os.environ.get("MII_REAL_BODIES"),
                         "set MII_REAL_BODIES to a folder with your own maleBody.brres and femaleBody.brres")
    def test_real_bodies(self):
        folder = pathlib.Path(os.environ["MII_REAL_BODIES"])
        for name in ("maleBody.brres", "femaleBody.brres"):
            body = folder / name
            r = self.run_body(body)
            self.assertEqual(r.returncode, 0, r.stdout)
            self.assertIn("body: 20 bones", r.stdout)
            # The Mii Channel's look (sdk/mii 1.4.0): env0 (32 x 32 I8) for
            # the shirt and trousers, the shadow's 64 x 64 texture, its quad
            # (75 square) on shadow_model and its colour from mt_shadow's
            # TEV register 0. The shadow sized by the animation: gone as the
            # Mii is lifted (bodyGetDown scales it to 0.01), wider as it
            # falls flat (bodySlip_00), on the ground throughout.
            self.assertIn("look: env 32x32, shadow shadow_model 64x64 half 37.5 rgb 32 40 38", r.stdout)
            self.assertIn("shadow bodyWait: 120 frames, none 0, width 37.5 to 37.5, y 0.10 to 0.10", r.stdout)
            m = re.search(r"shadow bodyGetDown: \d+ frames, none (\d+), width ([\d.]+) to", r.stdout)
            self.assertTrue(m and int(m.group(1)) > 0 and float(m.group(2)) < 5, r.stdout)
            m = re.search(r"shadow bodySlip_00: \d+ frames, none 0, width [\d.]+ to ([\d.]+), y 0.10 to 0.10",
                          r.stdout)
            self.assertTrue(m and float(m.group(1)) > 45, r.stdout)
            # Where effects go (mii_fx_place): on the head bone, about 108
            # up, its X up the neck and its Y out of the face (+Z); the
            # ground at the feet; for an icon, the chin at the origin, the
            # face to the front.
            m = re.search(r"place: head [-\d.]+ ([\d.]+) [-\d.]+, up -?0.0\d 1.00 -?0.0\d, "
                          r"face -?0.0\d -?0.0\d 1.00, ground y 0.0", r.stdout)
            self.assertTrue(m and 90 < float(m.group(1)) < 130, r.stdout)
            self.assertIn("place icon: head 0.0 0.0 0.0, face 0.00 0.00 1.00", r.stdout)
            # pose.reuse (sdk/mii 1.5.0): mii_body_pose and mii_fx_place
            # take the bones as the last draw posed them, the frame unread
            # and the memo untouched; a model never drawn poses from the
            # fields.
            self.assertIn("reuse: same 1, place same 1, memo calls 0, undrawn same 0", r.stdout)
            # mii_fx_place_in: the Mii's place (a quarter turn about Y,
            # moved) times its own: (x, y, z) to (z + 100, y + 5, -x - 50),
            # the face's axis turned with it; NULL is mii_fx_place.
            m = re.search(r"place in: own ([-\d.]+) ([-\d.]+) ([-\d.]+), placed ([-\d.]+) ([-\d.]+) ([-\d.]+), "
                          r"face ([-\d.]+) ([-\d.]+) ([-\d.]+), null same 1", r.stdout)
            self.assertTrue(m, r.stdout)
            x, y, z, px, py, pz, fx_, fy, fz = map(float, m.groups())
            for got, want in ((px, z + 100), (py, y + 5), (pz, -x - 50), (fx_, 1), (fy, 0), (fz, 0)):
                self.assertAlmostEqual(got, want, delta=0.02, msg=r.stdout)
            effects = os.environ.get("MII_REAL_EFFECTS")
            if effects:
                # The effects there (your own effect files): the sneeze's
                # splash about 110 in front of the face; talk's balloons in
                # front of the mouth; the zzz up over the head.
                r = self.run_body(body, MII_FX_DIR=effects)
                fx = {m.group(1): tuple(map(float, m.group(3, 4, 5))) for m in re.finditer(
                    r"fx (\w+): (\d+) shown, side ([-\d.]+), up ([-\d.]+), forward ([-\d.]+)", r.stdout)}
                self.assertEqual(len(fx), 3, r.stdout)
                side, up, fwd = fx["Nc_sneeze01"]
                self.assertTrue(80 < fwd < 140 and 0 < up < 50, fx)
                side, up, fwd = fx["Nc_talk01"]
                self.assertTrue(fwd > 20 and -20 < up < 80, fx)
                side, up, fwd = fx["Nc_zzz01"]
                self.assertTrue(up > 60, fx)
            # The Mii Channel's face modes for the animations
            # (mii_anim_face): eyes shut asleep and sneezing (4), talking
            # (3), blinking for the rest (2, waking and slipping too); KEEP
            # (0) without an animation.
            self.assertIn("faces: Catnap_00 4, Catnap_01 2, Greeting 2, Talk 3, snart_00 4, Slip_00 2, none 0",
                          r.stdout)
            anims =[line for line in r.stdout.splitlines() if line.startswith("anim ")]
            # All 21, Wallow and Slip_00 too (their rotation keys are the
            # 4-byte kind, sdk/mii 1.3.0).
            self.assertGreaterEqual(len(anims), 21, r.stdout)
            names = {line.split(":")[0][5:] for line in anims}
            self.assertLessEqual({"bodyWallow", "bodySlip_00"}, names, r.stdout)
            # The loop flag (CHR0 0x20): Wait, Walk, Run, Talk, Talk_01,
            # Catnap_00 and Wallow go round; the rest play once.
            loops = {line.split(":")[0][5:] for line in anims if line.endswith(", loops")}
            self.assertEqual(loops, {"bodyWait", "bodyWalk", "bodyRun", "bodyTalk", "bodyTalk_01",
                                     "bodyCatnap_00", "bodyWallow"}, r.stdout)
            # mii_anim_frame: Wait counts on unwrapped (drawing wraps it),
            # Greeting (96 frames, 1.6 s) holds its end and says it is done.
            self.assertIn("frame bodyWait 10.0 s: 600.00\n", r.stdout)
            self.assertIn("frame bodyGreeting 1.5 s: 90.00\n", r.stdout)
            self.assertIn("frame bodyGreeting 1.6 s: 95.99 done\n", r.stdout)
            self.assertIn("frame bodyGreeting 10.0 s: 95.99 done\n", r.stdout)
            # HBC's two animations at thousands of frames: every posed
            # vertex finite and near the body (the GPU is fed them as they
            # are). Not every animation: bodySlap_03 throws the body 2737
            # units.
            # The GPU's way (docs/plans/mii-sdk-2.md, step 1): every vertex through its bone's
            # palette matrix lands where CPU skinning puts it; its normal
            # points within 7 degrees (the GPU leaves out the scale's
            # inverse; exact at middle height and build); every primitive
            # of the display lists moved to GX_VTXFMT1.
            for size, least in ((("64", "64"), 0.9999), (("127", "127"), 0.99), (("0", "0"), 0.99)):
                r = self.run_body(body, size=size, MII_PALETTE="1")
                self.assertEqual(r.returncode, 0, r.stdout)
                m = re.search(r"palette: (\d+) poses, objects (\d+), matrices (\d+), worst position ([\d.]+), "
                              r"least normal dot ([\d.]+), primitives (\d+), on VTXFMT1 (\d+)", r.stdout)
                self.assertTrue(m, r.stdout)
                self.assertEqual(int(m.group(2)), 2, m.group(0))
                self.assertLess(float(m.group(4)), 0.01, m.group(0))
                self.assertGreater(float(m.group(5)), least, (size, m.group(0)))
                self.assertGreater(int(m.group(6)), 0, m.group(0))
                self.assertEqual(m.group(6), m.group(7), m.group(0))
            # Cross-fades: a pose faded into itself unchanged (the
            # quaternion round trip), weight 1 is the animation before
            # alone, and a fade from Wait to Greeting moves in small steps
            # (60 of them; the hand travels about 100 units).
            r = self.run_body(body, MII_FADE="1")
            self.assertEqual(r.returncode, 0, r.stdout)
            m = re.search(r"fade: self ([\d.]+), whole ([\d.]+), largest step ([\d.]+)", r.stdout)
            self.assertTrue(m, r.stdout)
            self.assertLess(float(m.group(1)), 0.001, m.group(0))
            self.assertLess(float(m.group(2)), 0.001, m.group(0))
            self.assertLess(float(m.group(3)), 5, m.group(0))
            # Out of the wave as HBC does it (Greeting held at its last
            # frame, Wait fading in over the Mii Channel's 10 frames; the
            # bound of 2 was measured with the 0.4 s smoothstep before
            # drawing 2.1.0 and not since): no frame jumps. Playing
            # the finished wave on wraps it to its start: about 10 units in
            # one frame, the jump the user saw.
            m = re.search(r"out of the wave: largest frame step: wait alone ([\d.]+), held ([\d.]+), "
                          r"played on ([\d.]+)", r.stdout)
            self.assertTrue(m, r.stdout)
            self.assertLess(float(m.group(2)), 2, m.group(0))
            for anim in ("bodyWait", "bodyGreeting", "bodyWallow", "bodySlip_00"):
                r = self.run_body(body, anim, MII_SWEEP="1")
                self.assertEqual(r.returncode, 0, r.stdout)
                m = re.search(r"sweep: (\d+) poses, (\d+) non-finite, largest position ([\d.]+), "
                              r"normal ([\d.]+)", r.stdout)
                self.assertTrue(m, r.stdout)
                self.assertEqual(int(m.group(2)), 0, (anim, m.group(0)))
                self.assertLess(float(m.group(3)), 300, (anim, m.group(0)))
                self.assertLess(float(m.group(4)), 1.01, (anim, m.group(0)))
            for anim, frame in (("bodyWait", 37), ("bodyGreeting", 45), ("bodyWalk", 10), ("bodyRun", 7)):
                r = self.run_body(body, anim, frame)
                self.assertEqual(r.returncode, 0, (anim, r.stdout))
            # Idle stays put: through bodyWait no vertex of the shirt or
            # trousers strays far from where it starts (7.9 at most). Read
            # raw, the right ankle's X (179.1, -179.2, 179.1 degrees) swung
            # the foot a whole turn: 22.6.
            first, worst = None, 0
            for frame in range(0, 120, 4):
                r = self.run_body(body, "bodyWait", frame)
                self.assertEqual(r.returncode, 0, r.stdout)
                vs, on = [], False
                for line in (self.dir / "out" / "mii.obj").read_text().splitlines():
                    if line.startswith("o "):
                        on = line.startswith("o body_")
                    elif on and line.startswith("v "):
                        vs.append(tuple(map(float, line.split()[1:4])))
                if first is None:
                    first = vs
                worst = max(worst, max(sum((a - b) ** 2 for a, b in zip(p, q)) ** 0.5 for p, q in zip(first, vs)))
            self.assertLess(worst, 12, (name, worst))
            # Cut short anywhere: refused, never a crash.
            data = body.read_bytes()
            cut = self.dir / "cut.brres"
            for size in range(64, len(data), len(data) // 23):
                cut.write_bytes(data[:size])
                r = self.run_body(cut)
                self.assertIn(r.returncode, (0, 1), (size, r.stdout, r.stderr))

    @unittest.skipUnless(os.environ.get("MII_REAL_RES") and os.environ.get("MII_REAL_DB"),
                         "set MII_REAL_RES and MII_REAL_DB to your own files")
    def test_real_database(self):
        built = 0
        for slot in range(100):
            r, out = self.run_host(os.environ["MII_REAL_RES"], os.environ["MII_REAL_DB"], slot)
            if r.returncode == 1 and "db: no Mii there" in r.stdout:
                continue   # an empty slot
            self.assertEqual(r.returncode, 0, (slot, r.stdout))
            built += 1
        self.assertGreater(built, 0)
        print(f"{built} Miis built")


@unittest.skipUnless(test_sdk_quickstarts.GCC and test_sdk_quickstarts.libogc_include(),
                     "no devkitPPC with libogc")
class WiiCameraTest(unittest.TestCase):
    def test_wii_build_uses_libogcs_camera(self):
        """The Wii's mii_view is libogc's guPerspective and guLookAt, as
        before 2.0.1 (built with devkitPPC, mii_view's own section calls
        both): the PC's written-out camera is only near them
        (test_view_matches_libogc)."""
        gcc = test_sdk_quickstarts.GCC
        objdump = hbc.devkit_tool("powerpc-eabi-objdump")
        with tempfile.TemporaryDirectory() as tmp:
            obj = pathlib.Path(tmp, "miidraw.o")
            r = subprocess.run([gcc, "-c", "-O2", "-ffunction-sections", "-DGEKKO", "-mrvl", "-mcpu=750", "-meabi",
                                "-mhard-float", "-I", str(root / "sdk/mii"),
                                f"-I{test_sdk_quickstarts.libogc_include()}", str(root / "sdk/mii/miidraw.c"),
                                "-o", str(obj)],
                               capture_output=True, text=True, env=dict(os.environ, TMP=tmp, TEMP=tmp, TMPDIR=tmp))
            self.assertEqual(r.returncode, 0, r.stderr)
            relocs = subprocess.run([objdump, "-r", "-j", ".text.mii_view", str(obj)],
                                    capture_output=True, text=True, check=True).stdout.split()
        self.assertIn("guPerspective", relocs)
        self.assertIn("guLookAt", relocs)


LIBOGC_TEV = "65d910a15192fde2dfa5105a11739a1ebf174cf8cb2ea43468720adbd7ebcccf"


def libogc_tev(tree):
    """libogc's TEV setters cut out of TREE's libogc/gx.c, with _gxtevcolid,
    GX_Init's loops that give their registers' BP addresses, and the macros
    and constants they use from its own headers: C for pack.c's
    -DPACK_LIBOGC build, each word sent into pack_words."""
    gx = (tree / "libogc/gx.c").read_text()
    util, head = (tree / "gc/gcutil.h").read_text(), (tree / "gc/ogc/gx.h").read_text()
    defines = [re.search(rf"(?m)^#define {name}\b(?:.*\\\n)*.*", text)[0] for name, text in
               [("_SHIFTL", util), ("_SHIFTR", util)] + [(name, head) for name in (
                   "GX_TEV_SUB", "GX_MAX_TEXMAP", "GX_MAXCOORD", "GX_TEXMAP_NULL", "GX_ALPHA_BUMP", "GX_COLORNULL")]]
    setters = [re.search(rf"(?ms)^void GX_SetTev{name}\(.*?^\}}\n", gx)[0] for name in (
        "Order", "ColorIn", "AlphaIn", "ColorOp", "AlphaOp", "KColorSel", "SwapMode", "SwapModeTable")]
    inits = re.findall(r"(?ms)^\ti=0;\n\tre0 = 0x(?:c0|25|f6);\n.*?^\t\}\n", gx)
    assert len(inits) == 3, inits
    return "\n".join([
        "#include <stdint.h>", "typedef uint8_t u8;", "typedef uint32_t u32;", *defines,
        re.search(r"(?m)^static const u8 _gxtevcolid\[9\].*$", gx)[0],
        "static struct { u32 tevTexMap[16], tevColorEnv[16], tevAlphaEnv[16], tevSwapModeTable[8],",
        "\ttevRasOrder[11], tevTexCoordEnable, dirtyState; } gx_state, *__gx = &gx_state;",
        "u32 pack_words[4];", "int pack_n;",
        "#define GX_LOAD_BP_REG(x) (pack_words[pack_n++ & 3] = (x))",
        "void pack_init(void) {", "\tu32 i, re0, re1;", *inits, "\t(void) re1;", "}", *setters])


@hostcc.requires_cc
class MiiGXTest(unittest.TestCase):
    """sdk/mii's Wii drawing (miidraw.c, miibody.c, miifx.c built without
    -DMII_NO_OGC) against tests/host/miigx_host's recording GX: it keeps
    libogc's copy of the registers the drawing sets and what the GPU has,
    records display lists and replays them, and notes the TEV set-up each
    primitive is drawn with (gxrec.c says what it models). The head and
    body drawing, the faces the GPU draws (mii_model_make_faces) and an
    effect's particles (mii_fx_draw, synthetic files from test_miifx)."""

    @classmethod
    def setUpClass(cls):
        cls.tmp = tempfile.TemporaryDirectory()
        cls.dir = pathlib.Path(cls.tmp.name)
        host = root / "tests/host/miigx_host"
        flags = ["-std=gnu99", "-O2", "-Wall", "-Wextra", "-Werror", "-D_CRT_SECURE_NO_WARNINGS",
                 "-D_USE_MATH_DEFINES"]
        # mii.c's Wii half (NAND, the MAC, the Remote) is not drawing: PC only.
        mii_o = hostcc.build("miigx_mii", flags + ["-DMII_NO_OGC", "-I", root / "sdk/mii", root / "sdk/mii/mii.c"],
                             kind="object")
        cls.exe = hostcc.build("miigx_host", flags + ["-I", host / "include", "-I", root / "tests/host/ogc_common",
                                                      "-I", host, "-I", root / "sdk/mii"]
                               + [root / "sdk/mii" / f for f in ("miidraw.c", "miibody.c", "miifx.c")]
                               + [host / "gxrec.c", host / "main.c", mii_o]
                               + ([] if os.name == "nt" else ["-lm"]))
        files = {"RFL_Res.dat": resource(), "body.brres": body(),
                 "t.breff": test_miifx.breff([("a", test_miifx.emitter())]), "t.breft": test_miifx.breft()}
        for name, data in files.items():
            (cls.dir / name).write_bytes(data)
        r = subprocess.run([str(cls.exe)] + [str(cls.dir / name) for name in files],
                           capture_output=True, text=True, timeout=60)
        cls.out = r.stdout + r.stderr
        cls.code = r.returncode
        cls.lines = r.stdout.splitlines()

    @classmethod
    def tearDownClass(cls):
        cls.tmp.cleanup()

    def line(self, prefix):
        found = [line for line in self.lines if line.startswith(prefix)]
        self.assertEqual(len(found), 1, f"{prefix!r}:\n{self.out}")
        return found[0]

    def test_light_and_gpu_time(self):
        # pose.light picks the light (2.3.0): each preset's ambient reaches
        # the colour channel, NULL is RFL's icon light; a mii_gpu_begin/end
        # pair's two tokens come back through the draw-sync callback (the
        # stand-in time base counts one a call).
        self.assertEqual(self.code, 0, self.out)
        for name, amb in (("icon", 0xA0A0A0FF), ("soft", 0x707070FF), ("mid", 0x808080FF), ("null", 0xA0A0A0FF)):
            self.assertEqual(self.line(f"light {name}:"), f"light {name}: ambient {amb:#x}")
        self.assertGreater(int(self.line("gpu ticks:").split()[-1]), 0, self.out)

    def test_gpu_time_keeps_apps_draw_sync(self):
        """mii_gpu_begin chains to the app's draw-sync callback: it puts its
        own in front of the one GX_SetDrawSyncCallback hands back and passes
        on every token not its own (0x4d49, 0x4d4a). The app's first
        callback, set before a begin, gets its 0x1234; a second one set
        after (in place of sdk/mii's) gets its 0x5678 at once and its 0x9abc
        after the next begin, never sdk/mii's tokens, and the GPU's time
        still comes back. Before, the first callback saw nothing and the
        second sdk/mii's tokens."""
        self.assertEqual(self.code, 0, self.out)
        self.assertEqual(self.line("gpu sync:"), "gpu sync: first 1234, second 5678 9abc; ticks 1")

    def test_icon_keeps_translucent_alpha(self):
        """Round 2: in an icon the opaque parts write alpha 255
        (GX_SetDstAlpha), but the translucent layers (the face's mask, the
        nose line, the glasses) are drawn twice so the copy keeps their alpha
        (a glasses' soft edge over a clear background stays soft): first the
        colour, alpha writes off and no destination alpha; then the alpha
        alone, colour writes off, blended ONE, INVSRCALPHA (a + (1 - a) dst).
        After, capture's own state is back (colour on, SRCALPHA,
        INVSRCALPHA), and the destination alpha off."""
        self.assertEqual(self.code, 0, self.out)
        line = self.line("icon: ")
        m = re.fullmatch(r"icon: (.*); after: (.*)", line)
        self.assertTrue(m, line)
        blend = lambda src, dst: 1 | src << 2 | dst << 5   # GX_BM_BLEND, gxrec.c's packing
        over, under = blend(4, 5), blend(1, 5)              # SRCALPHA/INVSRCALPHA; ONE/INVSRCALPHA
        runs = [re.fullmatch(r"([ot]) c(\d) a(\d) b([0-9a-f]+) d([0-9a-f]+) x(\d+)", run) for run in m[1].split(" | ")]
        self.assertTrue(all(runs), line)
        got = [(r[1], int(r[2]), int(r[3]), int(r[4], 16), int(r[5], 16)) for r in runs]
        self.assertEqual(got, [("o", 1, 1, over, 0x1FF), ("t", 1, 0, over, 0), ("t", 0, 1, under, 0)], line)
        self.assertEqual(runs[1][6], runs[2][6], line)   # the same layers in both passes
        self.assertGreaterEqual(int(runs[1][6]), 3, line)   # mask, nose line, glasses
        self.assertEqual(m[2], f"c1 a1 b{over:x} d0", line)

    def test_head_lists_send_tev_order_back(self):
        # 2026-12-08 audit B4: libogc's GX_SetTevOrder keeps stages 0 and 1
        # in one BP register (RAS1_TREF) and sends both from its own copy, so
        # the head's display lists, which set stage 0's order, also replay
        # stage 1's as it was when they were recorded. After the last list
        # draw_head sets stage 0's order through libogc, which sends the
        # app's stage 1 back. Here the app changes stage 1 between two
        # draws: without that call TREF0 on the GPU keeps the recorded stage
        # 1 (TREF0 hw 0x4a040 shadow 0x5d040). Each case: the head's two
        # lists recorded at the first draw at the level asked for, called
        # once a draw, and every register the drawing sets as libogc thinks;
        # "faces" is a model whose faces the GPU draws (gpu_faces). Since
        # round 2 every head primitive uses two TEV stages (head_tev): stage
        # 0 reads konstant K0 but for the mask and nose line, the faceline's
        # texture through swap table 1; stage 1 reads none. A Wii body is
        # drawn with one stage first. The lists and draw_head's end send all
        # of it through libogc: still no mismatch.
        self.assertEqual(self.code, 0, self.out)
        cases = (("whole lod 0", 0), ("head lod 0", 0), ("whole lod 1", 1), ("head lod 2", 2), ("faces", 0),
                 ("dressed", 0), ("body lod 0", 0), ("body lod 1", 1))
        head = "2: 0/0 k12, 0/0 | 2: 0/1 k12, 0/0 | 2: 0/0, 0/0"
        self.assertEqual(len([line for line in self.lines if " draw " in line]), 6 * len(cases), self.out)
        for name, level in cases:
            for n, called in ((1, 2), (2, 4)):
                line = self.line(f"{name} draw {n}: ")
                m = re.fullmatch(rf"{name} draw {n}: level (\d+), recorded (\d+), called (\d+), "
                                 r"primitives (\d+), mismatches: (.*)", line)
                self.assertTrue(m, line)
                self.assertEqual((int(m[1]), int(m[2]), int(m[3])), (level, 2, called), line)
                self.assertGreater(int(m[4]), 0, line)
                self.assertEqual(m[5], "none", line)
                self.assertEqual(self.line(f"{name} draw {n} setups:"),
                                 f"{name} draw {n} setups: {'1: 0/0 | ' if name.startswith('body') else ''}{head}")

    def test_head_tev_setups(self):
        """Round 2: each kind of head part is drawn as RFLDrawOpaCore and
        RFLDrawXluCore draw it (RFL_Model.c 461-598): stage 0 makes its
        colour from konstant 0 (K0, alpha select 1) and its texture, stage 1
        multiplies that by the lit colour channel (material white), alpha
        through. "dressed" (a cap, glasses, a beard) shows all six kinds, in
        the order first drawn; the default Mii (no glasses) all but the
        glasses, its built body's parts plain; a Wii body's one-stage
        primitives are not listed."""
        self.assertEqual(self.code, 0, self.out)
        lit = "C=ZERO,CPREV,RASC,ZERO A=ZERO,ZERO,ZERO,APREV sw0/0 ras; mat ffffffff"
        kinds = {
            "plain": "C=ZERO,ZERO,ZERO,KONST A=ZERO,ZERO,ZERO,KONST k12/0 sw0/0 -",
            "cap": "C=ZERO,KONST,TEXC,KONST/2 A=ZERO,ZERO,ZERO,KONST k12/0 sw0/0 tex",
            "face": "C=KONST,TEXC,TEXA,ZERO A=ZERO,ZERO,ZERO,KONST k12/0 sw0/1=RABG tex",
            "mask": "C=ZERO,ZERO,ZERO,TEXC A=ZERO,ZERO,ZERO,TEXA sw0/0 tex",
            "noseline": "C=ZERO,ZERO,ZERO,ZERO A=ZERO,ZERO,ZERO,TEXA sw0/0 tex",
            "glasses": "C=ZERO,KONST,TEXC,ZERO A=ZERO,ZERO,ZERO,TEXA k12/0 sw0/0 tex",
        }
        order = ["plain", "cap", "face", "mask", "noseline", "glasses"]
        for name in ("dressed", "head lod 0", "whole lod 1", "faces", "body lod 0"):
            want = order if name == "dressed" else order[:-1]
            for n in (1, 2):
                self.assertEqual(self.line(f"{name} draw {n} tev:"), f"{name} draw {n} tev: " +
                                 " | ".join(f"2: {kinds[k]}; {lit}" for k in want))

    def test_gpu_faces_tev_setups(self):
        # mii_model_make_faces (miidraw.c's tev() and gpu_face) draws each face
        # part into its texture with TEV stages whose konstant selects sit
        # two stages to a KSEL register, next to the swap tables' entries;
        # the mouth and eye read their texture's red, green and blue through
        # tables 1 to 3. Per primitive: the stages' count, each stage's
        # raster/texture swap table and its konstant select (k12 = K0,
        # k13 = K1), for the mouth, a flat brow and the eye (straight colour,
        # no stage multiplying it by alpha: issue #58). Then it leaves
        # stages 0 to 3 on swap table 0, as the drawing after it expects, and
        # the tables as GX_Init set them.
        self.assertEqual(self.code, 0, self.out)
        self.assertEqual(self.line("faces made setups:"),
                         "faces made setups: 3: 0/1 k12, 0/2 k13, 0/3 | 1: 0/0 k12 | "
                         "3: 0/1 k12, 0/3 k13, 0/2")
        self.assertEqual(self.line("faces left:"), "faces left: swaps 0/0 0/0 0/0 0/0, tables RGBA RRRA GGGA BBBA")

    def test_fx_draw_tev_setup(self):
        # mii_fx_draw (miifx.c) draws particles with one stage reading
        # konstant K1, after the app set stage 0's select to K0: the select
        # must reach the GPU (KSEL0 holds stages 0 and 1).
        self.assertEqual(self.code, 0, self.out)
        m = re.fullmatch(r"fx: (\d+) particles, mismatches: (.*)", self.line("fx: "))
        self.assertTrue(m, self.out)
        self.assertGreater(int(m[1]), 0, self.out)
        self.assertEqual(m[2], "none", self.out)
        self.assertEqual(self.line("fx setups:"), "fx setups: 1: 0/0 k13")

    def state(self, prefix):
        """main.c's print_state line as {name: int}."""
        words = self.line(prefix + ":")[len(prefix) + 1:].split()
        return {k: int(v, 16) for k, v in zip(words[::2], words[1::2])}

    ZMODE_ON = 1 | 3 << 1 | 1 << 4                      # on, GX_LEQUAL, update (gxrec.c's packing)
    BLEND_OVER, BLEND_UNDER = 1 | 4 << 2 | 5 << 5, 1 | 1 << 2 | 5 << 5   # SRCALPHA/INV; ONE/INV
    ACMP_GREATER_0 = 4 | 7 << 13                        # alpha > 0, AND, always

    def test_fx_draw_leaves_late_z(self):
        # Issue #60: after an app's early Z (GX_Init's GX_SetZCompLoc TRUE),
        # mii_fx_draw leaves Z on, LEQUAL, update and compared after
        # texturing, as mii_draw leaves it (miidraw.h).
        self.assertEqual(self.code, 0, self.out)
        st = self.state("fx left")
        self.assertEqual((st["zmode"], st["zcomploc"]), (self.ZMODE_ON, 0), self.out)

    def test_icon_fx_particles_keep_alpha(self):
        """Issue #62: mii_icon_fx draws the effects with mii_fx_draw_alpha. A
        blended particle (the test emitter: SRCALPHA, INVSRCALPHA) goes twice:
        its alpha alone first (colour writes off, ONE, INVSRCALPHA, no
        destination alpha), then its colour (alpha writes off, its own
        blend). Drawn once with GX_SetDstAlpha(255) still on from the head,
        every particle pixel was opaque in the icon, its fading edge dark.
        After: both writes on, the destination alpha off."""
        self.assertEqual(self.code, 0, self.out)
        m = re.fullmatch(r"icon fx: (.*); after: (.*)", self.line("icon fx: "))
        self.assertTrue(m, self.out)
        alpha, colour = f"o c0 a1 b{self.BLEND_UNDER:x} d0 x1", f"o c1 a0 b{self.BLEND_OVER:x} d0 x1"
        runs = m[1].split(" | ")
        self.assertGreater(len(runs), 0, m[1])
        self.assertEqual(runs, [alpha, colour] * (len(runs) // 2), m[1])
        self.assertEqual(m[2], "c1 a1 d0", self.out)

    def test_offscreen_passes_turn_dither_off_and_back(self):
        # Issue #61: the passes that copy the EFB out with alpha (the GPU's
        # faces, an icon, mii_smooth_capture) draw into RGBA6 undithered, so
        # no dither pattern lands in the copy, and leave the dither on, as
        # GX_Init has it (the app's next frame is dithered as before).
        self.assertEqual(self.code, 0, self.out)
        for name in ("faces", "icon", "smooth"):
            self.assertEqual(self.line(f"{name} dither:"), f"{name} dither: drawn off, after on")

    def test_smooth_shadow_keeps_alpha(self):
        """The Wii body's shadow in mii_smooth_capture: drawn twice as the
        head's translucent layers are (xlu_pass), its colour first (alpha
        writes off, no destination alpha), then its alpha alone (colour off,
        ONE, INVSRCALPHA). Drawn once with GX_SetDstAlpha(255) it was opaque
        in the texture, and its fading edge came out near black over the
        screen (mii_smooth_draw blends ONE, INVSRCALPHA)."""
        self.assertEqual(self.code, 0, self.out)
        self.assertEqual(self.line("smooth shadow:"), "smooth shadow: "
                         f"o c1 a0 b{self.BLEND_OVER:x} d0 x1 | o c0 a1 b{self.BLEND_UNDER:x} d0 x1")

    def test_smooth_leaves_state(self):
        # What mii_smooth_capture leaves (miidraw.h: mii_capture's and
        # mii_draw's): RGB8_Z24 (pixfmt 0), dithered, both writes on, no
        # destination alpha, SRCALPHA blending, Z on and late, alpha > 0,
        # back culling, one stage, one channel. mii_smooth_draw: ONE,
        # INVSRCALPHA, Z on, LEQUAL, update and late, no culling, no
        # channels. Each through libogc: no mismatch.
        self.assertEqual(self.code, 0, self.out)
        common = {"dither": 1, "pixfmt": 0, "cupdate": 1, "aupdate": 1, "dstalpha": 0, "zmode": self.ZMODE_ON,
                  "zcomploc": 0, "acmp": self.ACMP_GREATER_0, "tev": 1, "texgens": 1}
        self.assertEqual(self.state("smooth capture"), dict(common, blend=self.BLEND_OVER, cull=2, chans=1))
        self.assertEqual(self.state("smooth drawn"), dict(common, blend=self.BLEND_UNDER, cull=0, chans=0))
        self.assertEqual(self.line("smooth capture mismatches:"), "smooth capture mismatches: none")
        self.assertEqual(self.line("smooth drawn mismatches:"), "smooth drawn mismatches: none")

    PACK = root / "tests/host/miigx_host"
    PACK_FLAGS = ["-std=gnu99", "-O2", "-Wall", "-Wextra", "-Werror", "-D_CRT_SECURE_NO_WARNINGS"]

    def pack_words(self):
        """pack.c's listing through gxrec.c's setters: 6000 lines, one a call."""
        host = self.PACK
        exe = hostcc.build("miigx_pack", self.PACK_FLAGS + [
            "-I", host / "include", "-I", root / "tests/host/ogc_common", "-I", host, host / "gxrec.c", host / "pack.c",
            *([] if os.name == "nt" else ["-lm"])], asan=True)
        got = hostcc.run(self, [exe], text=True).stdout
        self.assertEqual(got.count("\n"), 6000)
        return got

    def test_tev_words_are_libogcs(self):
        """gxrec.c's TEV setters send the words libogc's own send, to the same
        BP registers: 6000 seeded calls of GX_SetTevOrder, ColorIn, AlphaIn,
        ColorOp, AlphaOp, KColorSel, SwapMode and SwapModeTable (pack.c),
        arguments past each field's width too. LIBOGC_TEV is the listing's
        sha256 from libogc 3.1.0's own setters, built on the PC from its gx.c
        (devkitPro's libogc tag v3.1.0, the libogc HBC builds with)."""
        self.assertEqual(hashlib.sha256(self.pack_words().encode()).hexdigest(), LIBOGC_TEV,
                         "not libogc 3.1.0's words: set LIBOGC_SRC to its source to see where")

    @testenv.needs("LIBOGC_SRC")
    def test_tev_words_line_by_line(self):
        """The same listing from LIBOGC_SRC's own setters (a libogc 3.1.0
        source tree, tools/wii_paths.py), built here and compared line by
        line: the first line that differs names the call."""
        got = self.pack_words()
        tev = libogc_tev(pathlib.Path(testenv.data("LIBOGC_SRC")))
        gen = hostcc.sources("miigx_pack_libogc", {"libogc_tev.c": tev})
        ogc = hostcc.build("miigx_pack_libogc", self.PACK_FLAGS + ["-DPACK_LIBOGC", gen / "libogc_tev.c",
                                                                   self.PACK / "pack.c"], asan=True)
        want = hostcc.run(self, [ogc], text=True).stdout
        first = next((pair for pair in zip(got.splitlines(), want.splitlines()) if pair[0] != pair[1]), None)
        self.assertIsNone(first, "gxrec.c's words, then libogc's")
        self.assertEqual(got, want)


if __name__ == "__main__":
    unittest.main()
