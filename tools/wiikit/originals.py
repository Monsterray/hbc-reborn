# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Monty Perrotti (wii-bench)
"""Originals guard: SD files that must be the known originals, checked by SHA-256, put back from
local copies. The manifest, the checks and a small command line to make and use one.

Moved into the kit from bootmii-reborn/tools/reborn_tools.py (originals_in_place, ORIG_SHA) and
tools/bench/bench_stage.py (restore) (same author), generalized to a manifest.

A manifest is a JSON file in the project (for example tests/scenarios/originals.json):

    {"files": {"sd:/bootmii/armboot.bin": {"sha256": "ab..64 hex..", "local": "tests/originals/armboot.bin"}}}

"local" is the PC copy to put back, relative to the project's root (an absolute path also
works). Only sd:/ paths: a NAND path, a wildcard or a ".." is refused when the manifest is read.

Scenarios use it through run.require_originals(manifest) and run.restore_originals(manifest)
(docs/instruments-wii.md). From the command line, inside a queue job on the bench Wii:

    python tools/wiikit/originals.py write tests/scenarios/originals.json sd:/bootmii/armboot.bin
    python tools/wiikit/originals.py check tests/scenarios/originals.json
    python tools/wiikit/originals.py restore tests/scenarios/originals.json

  write    fetch each file, keep a copy under --local-dir (default tests/originals/), and write
           the manifest with the files' hashes. Reads only.
  check    list files whose hash differs. Exit 0 when all match, 1 when not.
  restore  put back each file whose hash differs, from its local copy (the only SD write; the
           copy's own hash must match the manifest first).

exit codes: 0 ok; 1 a file differs (check) or could not be restored; 2 bad usage or manifest.
"""
import argparse
import hashlib
import json
import pathlib
import re
import sys
import tempfile

SHA = re.compile(r"^[0-9a-f]{64}$")


class ManifestError(Exception):
    """The manifest is unusable, or a local copy is missing or not the original."""


def sha256_file(path):
    h = hashlib.sha256()
    with open(path, "rb") as f:
        for block in iter(lambda: f.read(1 << 20), b""):
            h.update(block)
    return h.hexdigest()


def check_path(path):
    """A path this guard may name: a file on the SD card, no wildcard, no '..', not a folder."""
    if not isinstance(path, str) or not path.startswith("sd:/") or path.endswith("/"):
        raise ManifestError(f"{path!r}: only sd:/ files (never NAND, never a folder)")
    if re.search(r"[*?]", path) or ".." in path.split("/") or len(path) <= 4:
        raise ManifestError(f"{path!r}: no wildcards, no '..'")
    return path


def load(manifest):
    """The manifest's {path: {"sha256", "local"}}, checked."""
    try:
        data = json.loads(pathlib.Path(manifest).read_text(encoding="utf-8-sig"))
        files = data["files"]
    except (OSError, ValueError, KeyError, TypeError) as e:
        raise ManifestError(f"{manifest}: not a manifest ({type(e).__name__}: {e})")
    if not isinstance(files, dict) or not files:
        raise ManifestError(f"{manifest}: \"files\" must list at least one file")
    for path, e in files.items():
        check_path(path)
        if not isinstance(e, dict) or not SHA.match(str(e.get("sha256", "")).lower()) or not e.get("local"):
            raise ManifestError(f"{manifest}: {path} needs \"sha256\" (64 hex digits) and \"local\"")
    return {p: {"sha256": e["sha256"].lower(), "local": e["local"]} for p, e in files.items()}


def local_copy(project, entry):
    p = pathlib.Path(entry["local"])
    return p if p.is_absolute() else pathlib.Path(project) / p


def differing(io, files):
    """[(path, wanted, found)] for each file whose hash is not the manifest's. io.sha256(path)
    returns the hash of a file on the card, or None when it is not there."""
    out = []
    for path, e in files.items():
        got = io.sha256(path)
        if got != e["sha256"]:
            out.append((path, e["sha256"], got))
    return out


def describe(bad):
    return "; ".join(f"{p} is {'missing' if got is None else got[:12]}, wanted {want[:12]}"
                     for p, want, got in bad)


def restore(io, files, project):
    """Put back each differing file from its local copy and check it after. Returns the paths
    put back. A local copy that is missing or is not the original stops everything first."""
    bad = differing(io, files)
    for path, want, _ in bad:
        copy = local_copy(project, files[path])
        if not copy.is_file():
            raise ManifestError(f"{path}: no local copy at {copy}")
        if sha256_file(copy) != want:
            raise ManifestError(f"{path}: the local copy {copy} is not the original (hash differs)")
    for path, want, _ in bad:
        io.put(local_copy(project, files[path]), path)
        got = io.sha256(path)
        if got != want:
            raise ManifestError(f"{path}: still differs after the put ({'missing' if got is None else got[:12]})")
    return [p for p, _, _ in bad]


def write_manifest(io, paths, out, project, local_dir="tests/originals"):
    """Fetch each of PATHS (io.fetch(path, dest) -> bool), keep a copy under LOCAL_DIR (relative
    to PROJECT) and write the manifest OUT. Returns the manifest's files."""
    project, files = pathlib.Path(project), {}
    for path in paths:
        check_path(path)
        rel = pathlib.PurePosixPath(local_dir) / path[4:].strip("/")
        dest = project / rel
        dest.parent.mkdir(parents=True, exist_ok=True)
        if not io.fetch(path, dest) or not dest.is_file():
            raise ManifestError(f"{path}: not on the Wii (nothing fetched)")
        files[path] = {"sha256": sha256_file(dest), "local": rel.as_posix()}
    pathlib.Path(out).parent.mkdir(parents=True, exist_ok=True)
    pathlib.Path(out).write_bytes(json.dumps({"files": files}, indent=2).encode() + b"\n")
    return files


class HbcIO:
    """The card through hbc.py (wii_targets.hbc), for the command line and the Wii target."""

    def __init__(self, wt, ip):
        self.wt, self.ip = wt, ip

    def fetch(self, path, dest):
        r = self.wt.hbc(self.ip, "get", path, str(dest), timeout=300)
        return r.rc == 0 and pathlib.Path(dest).is_file()

    def sha256(self, path):
        with tempfile.TemporaryDirectory() as d:
            dest = pathlib.Path(d) / "f"
            return sha256_file(dest) if self.fetch(path, dest) else None

    def put(self, local, path):
        r = self.wt.hbc(self.ip, "put", str(local), path, timeout=300)
        if r.rc:
            raise ManifestError(f"put {path} failed: {r.text[-200:]}")


def main(argv=None):
    sys.path.insert(0, str(pathlib.Path(__file__).resolve().parents[1]))
    import wii_targets as wt
    p = wt.parser(__doc__)
    p.add_argument("command", choices=("write", "check", "restore"))
    p.add_argument("manifest")
    p.add_argument("paths", nargs="*", help="write: the sd:/ files to record")
    p.add_argument("--local-dir", default="tests/originals", help="write: where copies go (default %(default)s)")
    p.add_argument("--project", default=str(wt.REPO), help="the root \"local\" paths are relative to")
    a = p.parse_args(argv)
    try:
        if a.command == "write" and not a.paths:
            p.error("write needs at least one sd:/ path")
        wii = wt.bench_wii("wiikit/originals.py")
        io = HbcIO(wt, wii)
        if a.command == "write":
            files = write_manifest(io, a.paths, a.manifest, a.project, a.local_dir)
            print(f"wrote {a.manifest}: {len(files)} files")
            return 0
        files = load(a.manifest)
        bad = differing(io, files)
        if a.command == "check":
            print(describe(bad) if bad else f"all {len(files)} files match")
            return 1 if bad else 0
        done = restore(io, files, a.project)
        print(f"put back {len(done)} files" + (": " + ", ".join(done) if done else ""))
        return 0
    except ManifestError as e:
        print(f"originals.py: {e}", file=sys.stderr)
        return 1 if a.command != "write" else 2


if __name__ == "__main__":
    sys.exit(main())
