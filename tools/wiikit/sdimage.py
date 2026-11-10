# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Monty Perrotti (wii-bench)
"""Read files out of a FAT32 SD card image (Dolphin's sd.raw / WiiSD.raw), without mounting it.

Moved into the kit from WiiStation/scripts/sdimage_read.py (Wii64/scripts/sdimage_read.py is a
copy) and vbagx/scripts/sdimage.py (same author). Library and script.

Why not 7-Zip or the sync folder: a Dolphin that was killed never writes its SD card back to the
sync folder, and its image can hold a file whose directory entry is newer than its last
clusters. This reader follows each file's cluster chain, returns every byte the chain holds, says
how many bytes short of the directory's size it is, and never writes to the image.

    python sdimage.py IMAGE ls [DIR]
    python sdimage.py IMAGE get PATH [OUT]        (no OUT: the bytes go to stdout)
    python sdimage.py IMAGE getdir DIR OUTDIR     (the whole tree under DIR)
    python sdimage.py IMAGE info                  (geometry, and whether the card was left dirty)

Library:

    with FatImage("sd.raw") as img:
        data = img.read("hello-input/last.txt")          # bytes; FileNotFoundError if absent
        info = img.read_file("a/b.bin")                  # FileData(data, size), with .complete
        for e in img.listdir("hello-input"): print(e.name, e.is_dir, e.size)
        img.extract("hello-input", "out/")                # a file or a tree

Names match case-insensitively, against the long name or the 8.3 name (Wii64's copy matched
both, vbagx's only the long one). A leading "sd:/" is ignored. Python 3.8+, standard library
only.

Exit codes: 0 done; 1 not found; 2 usage error or not a FAT32 image; 3 done, but a file held
fewer bytes than its directory entry says (what was there is written).
"""
import argparse
import pathlib
import struct
import sys


class NotFat32(ValueError):
    """The file is not a FAT32 image (or an MBR disk whose first partition is not)."""


class FileData:
    """A file read from an image. complete is False when the cluster chain ended before the
    size the directory entry gives (the state a killed emulator leaves): data holds what the
    chain had."""
    def __init__(self, data, size):
        self.data, self.size = data, size
        self.complete = len(data) >= size

    @property
    def shortfall(self):
        return max(0, self.size - len(self.data))


class Entry:
    def __init__(self, name, short, is_dir, first, size):
        self.name, self.short, self.is_dir, self.first, self.size = name, short, is_dir, first, size

    def __repr__(self):
        return f"Entry({self.name!r}, dir={self.is_dir}, size={self.size})"


def _short_sum(short11):
    s = 0
    for b in short11:
        s = (((s & 1) << 7) | (s >> 1)) + b & 0xFF
    return s


def _parts(path):
    path = str(path).replace("\\", "/")
    if path.lower().startswith("sd:"):
        path = path[3:]
    return [p for p in path.split("/") if p]


class FatImage:
    FAT_CACHE = 512                     # FAT sectors kept in memory

    def __init__(self, path):
        self.path = str(path)
        self.f = open(path, "rb")
        try:
            self._open()
        except Exception:
            self.f.close()
            raise

    def __enter__(self):
        return self

    def __exit__(self, *exc):
        self.close()

    def close(self):
        self.f.close()

    # ---- layout ----------------------------------------------------------------------------
    def _read(self, offset, size):
        self.f.seek(offset)
        return self.f.read(size)

    def _open(self):
        boot = self._read(0, 512)
        if len(boot) < 512:
            raise NotFat32(f"{self.path}: too small to be a disk image")
        base = 0
        if not self._is_fat32(boot):            # an MBR: the first partition that holds FAT32
            for i in range(4):
                p = boot[0x1BE + 16 * i:0x1CE + 16 * i]
                lba = struct.unpack_from("<I", p, 8)[0]
                if p[4] and lba:
                    cand = self._read(lba * 512, 512)
                    if len(cand) == 512 and self._is_fat32(cand):
                        base, boot = lba * 512, cand
                        break
            else:
                raise NotFat32(f"{self.path}: not a FAT32 image")
        bps, spc, reserved, nfats = struct.unpack_from("<HBHB", boot, 11)
        fat_sectors = struct.unpack_from("<I", boot, 36)[0]
        self.bps, self.cluster = bps, bps * spc
        self.fat = base + reserved * bps
        self.data = self.fat + nfats * fat_sectors * bps
        self.root = struct.unpack_from("<I", boot, 44)[0]
        self.max_cluster = fat_sectors * bps // 4          # one past the last usable entry
        self._fat_cache = {}

    @staticmethod
    def _is_fat32(b):
        bps, spc, reserved, nfats = struct.unpack_from("<HBHB", b, 11)
        return (bps in (512, 1024, 2048, 4096) and spc and reserved and nfats
                and struct.unpack_from("<H", b, 17)[0] == 0         # no fixed root directory
                and struct.unpack_from("<I", b, 36)[0] > 0)

    def _fat(self, c):
        if not 0 <= c < self.max_cluster:
            return 0x0FFFFFFF                           # out of the table: end the chain
        sector, off = divmod(c * 4, self.bps)
        block = self._fat_cache.get(sector)
        if block is None:
            if len(self._fat_cache) >= self.FAT_CACHE:
                self._fat_cache.clear()
            block = self._fat_cache[sector] = self._read(self.fat + sector * self.bps, self.bps)
        if len(block) < off + 4:
            return 0x0FFFFFFF
        return struct.unpack_from("<I", block, off)[0] & 0x0FFFFFFF

    @property
    def dirty(self):
        """True when the card was not unmounted cleanly (FAT entry 1, bit 27 clear): what a
        killed Dolphin leaves."""
        return not (self._fat(1) & 0x08000000)

    # ---- clusters --------------------------------------------------------------------------
    def chain(self, first, limit=None):
        """The clusters of a chain from FIRST, at most LIMIT of them."""
        out, c, seen = [], first, set()
        while 2 <= c < 0x0FFFFFF8 and c not in seen and (limit is None or len(out) < limit):
            seen.add(c)
            out.append(c)
            c = self._fat(c)
        return out

    def read_chain(self, first, size=None):
        """The bytes of a chain, cut at SIZE. Shorter than SIZE when the chain is."""
        need = None if size is None else -(-size // self.cluster)
        runs = []                                       # (first cluster, count) of contiguous runs
        for c in self.chain(first, need):
            if runs and runs[-1][0] + runs[-1][1] == c:
                runs[-1][1] += 1
            else:
                runs.append([c, 1])
        data = b"".join(self._read(self.data + (c - 2) * self.cluster, n * self.cluster)
                        for c, n in runs)
        return data if size is None else data[:size]

    # ---- directories -----------------------------------------------------------------------
    def entries(self, first):
        """The entries of the directory whose chain starts at FIRST."""
        raw = self.read_chain(first)
        lfn = {}
        for i in range(0, len(raw) - 31, 32):
            e = raw[i:i + 32]
            if e[0] == 0:
                break
            if e[0] == 0xE5:
                lfn = {}
                continue
            attr = e[11]
            if attr == 0x0F:                            # a long-name part
                chars = (e[1:11] + e[14:26] + e[28:32]).decode("utf-16-le", "replace")
                lfn[e[0] & 0x1F] = (e[13], chars.split("\x00")[0].rstrip("￿"))
                continue
            if attr & 0x08:                             # the volume label
                lfn = {}
                continue
            base, ext = e[0:8].decode("latin-1").rstrip(), e[8:11].decode("latin-1").rstrip()
            if e[12] & 0x08:
                base = base.lower()
            if e[12] & 0x10:
                ext = ext.lower()
            short = base + ("." + ext if ext else "")
            name = short
            if lfn and all(s == _short_sum(bytes(e[0:11])) for s, _ in lfn.values()):
                name = "".join(lfn[k][1] for k in sorted(lfn))
            lfn = {}
            if short in (".", ".."):
                continue
            first_cluster = (struct.unpack_from("<H", e, 20)[0] << 16) | struct.unpack_from("<H", e, 26)[0]
            yield Entry(name, short, bool(attr & 0x10), first_cluster, struct.unpack_from("<I", e, 28)[0])

    def find(self, path):
        """The Entry for PATH, or None; PATH "" is the root (an Entry with no name)."""
        node = Entry("", "", True, self.root, 0)
        for part in _parts(path):
            if not node.is_dir:
                return None
            want = part.lower()
            for e in self.entries(node.first):
                if want in (e.name.lower(), e.short.lower()):
                    node = e
                    break
            else:
                return None
        return node

    def listdir(self, path=""):
        node = self.find(path)
        if node is None:
            raise FileNotFoundError(f"{path}: not in the image")
        if not node.is_dir:
            raise NotADirectoryError(path)
        return list(self.entries(node.first))

    def read_file(self, path):
        node = self.find(path)
        if node is None:
            raise FileNotFoundError(f"{path}: not in the image")
        if node.is_dir:
            raise IsADirectoryError(path)
        return FileData(self.read_chain(node.first, node.size) if node.first else b"", node.size)

    def read(self, path):
        """The bytes of a file (all the chain holds; see read_file for whether that is all)."""
        return self.read_file(path).data

    def extract(self, path, dest):
        """Copy a file, or the tree under a directory, to DEST on the PC. Returns the list of
        "path: N bytes short" for every file the image held incompletely (empty: all complete)."""
        node = self.find(path)
        if node is None:
            raise FileNotFoundError(f"{path}: not in the image")
        short = []
        dest = pathlib.Path(dest)
        if not node.is_dir:
            fd = FileData(self.read_chain(node.first, node.size) if node.first else b"", node.size)
            dest.parent.mkdir(parents=True, exist_ok=True)
            dest.write_bytes(fd.data)
            if not fd.complete:
                short.append(f"{path}: {fd.shortfall} bytes short")
            return short
        dest.mkdir(parents=True, exist_ok=True)
        for e in self.entries(node.first):
            sub = "/".join(_parts(path) + [e.name])
            short += self.extract(sub, dest / e.name)
        return short


# ---- the script ----------------------------------------------------------------------------
def main(argv=None):
    ap = argparse.ArgumentParser(
        prog="sdimage.py", description=__doc__.split("\n\n")[0],
        epilog="Examples:\n"
               "  python sdimage.py .runs/RUN/profile/sd.raw ls hello-input\n"
               "  python sdimage.py sd.raw get hello-input/last.txt last.txt\n"
               "  python sdimage.py sd.raw getdir hello-input out/\n"
               "Exit codes: 0 done; 1 not found; 2 usage or not a FAT32 image; 3 done, but a "
               "file was shorter than its directory entry says.",
        formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("image", help="the image (Dolphin's sd.raw)")
    sub = ap.add_subparsers(dest="cmd", required=True)
    p = sub.add_parser("ls", help="list a directory")
    p.add_argument("dir", nargs="?", default="")
    p = sub.add_parser("get", help="read one file")
    p.add_argument("path")
    p.add_argument("out", nargs="?", help="write here (default: stdout)")
    p = sub.add_parser("getdir", help="copy a directory tree")
    p.add_argument("dir")
    p.add_argument("outdir")
    sub.add_parser("info", help="the image's geometry and whether it was left dirty")
    a = ap.parse_args(argv)
    try:
        img = FatImage(a.image)
    except (OSError, NotFat32) as e:
        print(f"sdimage: {e}", file=sys.stderr)
        return 2
    with img:
        try:
            if a.cmd == "info":
                print(f"{a.image}: FAT32, {img.cluster} bytes per cluster, root cluster {img.root}, "
                      f"{'DIRTY (not unmounted cleanly)' if img.dirty else 'clean'}")
            elif a.cmd == "ls":
                for e in img.listdir(a.dir):
                    print(f"{'<dir>' if e.is_dir else e.size:>10}  {e.name}")
            elif a.cmd == "get":
                fd = img.read_file(a.path)
                if a.out:
                    pathlib.Path(a.out).write_bytes(fd.data)
                    print(f"{a.out}: {len(fd.data)} bytes", file=sys.stderr)
                else:
                    sys.stdout.buffer.write(fd.data)
                if not fd.complete:
                    print(f"sdimage: warning: the directory says {fd.size} bytes, the chain "
                          f"holds {len(fd.data)}", file=sys.stderr)
                    return 3
            else:
                short = img.extract(a.dir, a.outdir)
                for s in short:
                    print(f"sdimage: warning: {s}", file=sys.stderr)
                return 3 if short else 0
        except (FileNotFoundError, NotADirectoryError, IsADirectoryError) as e:
            print(f"sdimage: {e}", file=sys.stderr)
            return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
