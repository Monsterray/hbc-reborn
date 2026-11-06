#!/usr/bin/env python3
"""Signs a drafted HBC release on the owner's PC, so that installed channels
will take it as an update.

  release_sign.py vX.Y.Z --key KEY.pem [--dry-run | --publish] [--repo OWNER/REPO]
  release_sign.py vX.Y.Z --check-dir DIR      (CI: checks the built files, no key)

CI (.github/workflows/release.yml) builds the release and leaves it as a
draft, with no signing key anywhere. This script then:

  1. downloads the draft's two WADs and SHA256SUMS with gh into a temporary
     folder and checks every hash;
  2. checks each WAD's ticket and TMD title ID and its TMD version against
     the tag;
  3. signs both with tools/wadsign.py's code and verifies each signature
     (also against the key built into channel/channelapp/config.h);
  4. uploads the two .sig files to the draft.

It publishes the draft only with --publish, after a last check that every
asset is there. --dry-run signs into the temporary folder and uploads
nothing. The private key is read, never printed, copied or uploaded, and a
key file inside a git checkout is refused.

Needs `gh` (logged in with `gh auth login`) and `pip install cryptography`.
"""

import argparse
import hashlib
import json
import pathlib
import re
import shutil
import struct
import subprocess
import sys
import tempfile

HERE = pathlib.Path(__file__).resolve().parent
ROOT = HERE.parent
sys.path.insert(0, str(HERE))

DEFAULT_REPO = "Monsterray/hbc-reborn"
# Title ID low halves the channel is built for, and the suffix of each WAD.
TITLES = ("OHBC", "LULZ")
TITLE_HIGH = 0x00010001
SUMS_NAME = "SHA256SUMS"
SIG_SIZE = 64


class Refusal(Exception):
    """A check failed; the message says what to do."""


# ---- names and versions ----------------------------------------------------

def parse_tag(tag):
    m = re.fullmatch(r"v(0|[1-9]\d*)\.(0|[1-9]\d*)\.(0|[1-9]\d*)", tag)
    if not m:
        raise Refusal("the tag must look like v1.15.16, not %r" % tag)
    return tuple(int(x) for x in m.groups())


def tmd_version(version):
    """The TMD's 16-bit title version: major << 11 | minor << 5 | patch."""
    major, minor, patch = version
    if major > 31 or minor > 63 or patch > 31:
        raise Refusal("%d.%d.%d does not fit the TMD's version field" % version)
    return major << 11 | minor << 5 | patch


def wad_names(version):
    """The WADs a release carries, named as before: hbc-reborn-X.Y.Z-OHBC.wad.
    HBC takes the asset ending in -OHBC.wad (-LULZ.wad) and asks for the
    asset of the same name plus .sig (sdk/wiiupdate/release.c)."""
    v = "%d.%d.%d" % version
    return ["hbc-reborn-%s-%s.wad" % (v, t) for t in TITLES]


def sig_name(wad_name):
    return wad_name + ".sig"


def release_asset_names(version):
    """Every asset a published release has: the DOL and ELF, both WADs with
    their signatures, and the sums."""
    v = "%d.%d.%d" % version
    wads = wad_names(version)
    return ["hbc-%s.dol" % v, "hbc-%s.elf" % v] + wads + [sig_name(w) for w in wads] + [SUMS_NAME]


def ci_asset_names(version):
    """What the CI draft carries, before signing."""
    return [n for n in release_asset_names(version) if not n.endswith(".sig")]


# ---- hashes ----------------------------------------------------------------

def parse_sums(text):
    """sha256sum's format: 64 hex digits, two spaces (or a space and *), name."""
    sums = {}
    for line in text.splitlines():
        if not line.strip():
            continue
        m = re.fullmatch(r"([0-9a-fA-F]{64}) [ *]([^/\\]+)", line.rstrip("\r"))
        if not m:
            raise Refusal("SHA256SUMS has a line that is not 'HASH  NAME': %r" % line[:80])
        sums[m.group(2)] = m.group(1).lower()
    return sums


def check_hashes(sums, files, required):
    """files: name -> bytes. Every required name must be listed in sums, and
    every file given must match its line."""
    for name in required:
        if name not in sums:
            raise Refusal("SHA256SUMS does not list %s" % name)
    for name, data in files.items():
        if name not in sums:
            raise Refusal("SHA256SUMS does not list %s" % name)
        got = hashlib.sha256(data).hexdigest()
        if got != sums[name]:
            raise Refusal("%s: SHA-256 is %s, SHA256SUMS says %s" % (name, got, sums[name]))


# ---- the WAD ---------------------------------------------------------------

def _align(n):
    return (n + 63) & ~63


def _body_offset(blob, what):
    """Where the signed body starts in a ticket or TMD (after signature and padding)."""
    if len(blob) < 4:
        raise Refusal("the WAD's %s is cut short" % what)
    sig_type = struct.unpack(">I", blob[:4])[0]
    sizes = {0x10000: 0x200, 0x10001: 0x100, 0x10002: 0x3c}
    if sig_type not in sizes:
        raise Refusal("the WAD's %s has signature type 0x%x" % (what, sig_type))
    return _align(4 + sizes[sig_type])


def wad_info(data):
    """(ticket title ID, TMD title ID, TMD version) from a WAD's bytes."""
    if len(data) < 0x20:
        raise Refusal("the WAD is shorter than its header")
    hdr, kind, certs, _, tik, tmd, _, _ = struct.unpack(">I4sIIIIII", data[:0x20])
    if hdr != 0x20 or kind not in (b"Is\0\0", b"ib\0\0"):
        raise Refusal("not a WAD: header %r" % data[:8])
    tik_at = _align(hdr) + _align(certs)
    tmd_at = tik_at + _align(tik)
    if tmd_at + tmd > len(data) or tik < 0x1e4 or tmd < 0x1e4:
        raise Refusal("the WAD's ticket or TMD runs past the file")
    tik_b = data[tik_at:tik_at + tik]
    tmd_b = data[tmd_at:tmd_at + tmd]
    t0 = _body_offset(tik_b, "ticket")
    m0 = _body_offset(tmd_b, "TMD")
    # Ticket body: title ID at +0x9c. TMD body: title ID at +0x4c, version at +0x9c.
    tik_id = struct.unpack(">Q", tik_b[t0 + 0x9c:t0 + 0xa4])[0]
    tmd_id = struct.unpack(">Q", tmd_b[m0 + 0x4c:m0 + 0x54])[0]
    version = struct.unpack(">H", tmd_b[m0 + 0x9c:m0 + 0x9e])[0]
    return tik_id, tmd_id, version


def title_id(title):
    return TITLE_HIGH << 32 | int.from_bytes(title.encode("ascii"), "big")


def check_wad(data, title, version):
    """The WAD's ticket and TMD carry the title's ID, and the TMD the tag's version."""
    tik_id, tmd_id, tmd_ver = wad_info(data)
    want = title_id(title)
    if tik_id != want or tmd_id != want:
        raise Refusal("%s WAD: ticket title ID %016x, TMD title ID %016x, expected %016x" %
                      (title, tik_id, tmd_id, want))
    if tmd_ver != tmd_version(version):
        raise Refusal("%s WAD: TMD version 0x%04x, but the tag says 0x%04x" %
                      (title, tmd_ver, tmd_version(version)))


# ---- the key ---------------------------------------------------------------

def in_git_checkout(path):
    p = pathlib.Path(path).resolve()
    return any((d / ".git").exists() for d in [p.parent, *p.parent.parents])


def check_key_path(path):
    p = pathlib.Path(path)
    if not p.is_file():
        raise Refusal("no key file at %s" % path)
    if in_git_checkout(p):
        raise Refusal("the key file is inside a git checkout; keep it outside every repository")


def config_public_key(config_text):
    """The 65 bytes of UPDATE_PUBLIC_KEY in config.h, or None."""
    m = re.search(r"#define UPDATE_PUBLIC_KEY\s*\{((?:[^}\\]|\\\r?\n)*)\}", config_text)
    if not m:
        return None
    vals = re.findall(r"0x([0-9a-fA-F]{2})", m.group(1))
    return bytes(int(v, 16) for v in vals)


def sign_wads(key, wads, outdir):
    """wads: name -> bytes. Writes NAME.sig into outdir, verifies each, returns the paths."""
    import wadsign
    public = key.public_key()
    out = {}
    for name, data in wads.items():
        sig = wadsign.sign(key, data)
        if not wadsign.verify(public, sig, data):
            raise Refusal("%s: the signature just made does not verify" % name)
        # A signature must also fail on a changed WAD.
        if wadsign.verify(public, sig, data + b"\0"):
            raise Refusal("%s: the signature also verifies a changed WAD" % name)
        path = pathlib.Path(outdir) / sig_name(name)
        path.write_bytes(sig)
        out[name] = path
    return out


# ---- gh --------------------------------------------------------------------

def gh(*args, out=None):
    cmd = ["gh", *args]
    if out is not None:
        with open(out, "wb") as f:
            r = subprocess.run(cmd, stdout=f, stderr=subprocess.PIPE)
    else:
        r = subprocess.run(cmd, stdout=subprocess.PIPE, stderr=subprocess.PIPE)
    if r.returncode:
        raise Refusal("gh %s failed: %s" % (" ".join(args[:3]), r.stderr.decode(errors="replace").strip()))
    return r.stdout


def find_release(repo, tag):
    """The release (draft or not) whose tag_name is tag, from the API list."""
    text = gh("api", "--paginate", "repos/%s/releases?per_page=100" % repo,
              "--jq", '.[] | select(.tag_name == "%s")' % tag).decode()
    found = [json.loads(line) for line in text.splitlines() if line.strip()]
    if not found:
        raise Refusal("no release for %s in %s (did the Release workflow finish?)" % (tag, repo))
    if len(found) > 1:
        raise Refusal("%d releases carry the tag %s; delete the extras first" % (len(found), tag))
    return found[0]


def asset_map(release):
    return {a["name"]: a for a in release["assets"]}


def download(repo, asset, path):
    gh("api", "repos/%s/releases/assets/%d" % (repo, asset["id"]),
       "-H", "Accept: application/octet-stream", out=path)


def upload(repo, release, name, path):
    existing = asset_map(release).get(name)
    if existing:
        gh("api", "-X", "DELETE", "repos/%s/releases/assets/%d" % (repo, existing["id"]))
    gh("api", "-X", "POST", "https://uploads.github.com/repos/%s/releases/%d/assets?name=%s" %
       (repo, release["id"], name), "-H", "Content-Type: application/octet-stream",
       "--input", str(path))


def final_check(release, version):
    """Every asset present, and each .sig 64 bytes."""
    have = asset_map(release)
    missing = [n for n in release_asset_names(version) if n not in have]
    if missing:
        raise Refusal("the release is missing: " + ", ".join(missing))
    for w in wad_names(version):
        if have[sig_name(w)].get("size") != SIG_SIZE:
            raise Refusal("%s is not %d bytes on GitHub" % (sig_name(w), SIG_SIZE))


# ---- main ------------------------------------------------------------------

def check_dir(folder, version):
    """For CI, after the build: the folder has every unsigned asset, SHA256SUMS
    matches all of them, and each WAD is for its title and the tag's version."""
    folder = pathlib.Path(folder)
    names = ci_asset_names(version)
    missing = [n for n in names if not (folder / n).is_file()]
    if missing:
        raise Refusal("missing from %s: %s" % (folder, ", ".join(missing)))
    sums = parse_sums((folder / SUMS_NAME).read_text())
    others = [n for n in names if n != SUMS_NAME]
    check_hashes(sums, {n: (folder / n).read_bytes() for n in others}, others)
    for n, title in zip(wad_names(version), TITLES):
        check_wad((folder / n).read_bytes(), title, version)
        print("%s: title %s, version 0x%04x, hash: ok" % (n, title, tmd_version(version)))


def run(args):
    version = parse_tag(args.tag)
    if args.check_dir:
        check_dir(args.check_dir, version)
        return 0
    if args.publish and args.dry_run:
        raise Refusal("--publish and --dry-run do not go together")
    check_key_path(args.key)
    if not shutil.which("gh"):
        raise Refusal("gh is not installed or not on PATH")
    import wadsign
    key = wadsign.load(args.key)  # exits, without printing the key, on a bad file

    pub = config_public_key((ROOT / "channel/channelapp/config.h").read_text())
    if pub != wadsign.public_point(key):
        raise Refusal("this key is not the one in channel/channelapp/config.h "
                      "(UPDATE_PUBLIC_KEY): HBC would refuse what it signs")

    release = find_release(args.repo, args.tag)
    if not release["draft"]:
        raise Refusal("%s is already published; nothing to sign" % args.tag)
    have = asset_map(release)
    missing = [n for n in ci_asset_names(version) if n not in have]
    if missing:
        raise Refusal("the draft is missing: " + ", ".join(missing))

    tmp = pathlib.Path(tempfile.mkdtemp(prefix="hbc-release-"))
    keep = args.dry_run
    try:
        names = wad_names(version)
        for n in names + [SUMS_NAME]:
            download(args.repo, have[n], tmp / n)
        sums = parse_sums((tmp / SUMS_NAME).read_text())
        wads = {n: (tmp / n).read_bytes() for n in names}
        check_hashes(sums, wads, ci_asset_names(version))
        print("hashes: ok (%d files listed)" % len(sums))
        for n, title in zip(names, TITLES):
            check_wad(wads[n], title, version)
            print("%s: title %s, version 0x%04x: ok" % (n, title, tmd_version(version)))
        sigs = sign_wads(key, wads, tmp)
        for n, path in sigs.items():
            print("signed %s -> %s (%d bytes), verified" % (n, path.name, path.stat().st_size))

        if args.dry_run:
            print("dry run: nothing uploaded; signatures are in %s" % tmp)
            return 0
        for n, path in sigs.items():
            upload(args.repo, release, sig_name(n), path)
            print("uploaded", sig_name(n))
        release = find_release(args.repo, args.tag)
        final_check(release, version)
        print("every asset is on the draft: " + ", ".join(release_asset_names(version)))
        if args.publish:
            gh("api", "-X", "PATCH", "repos/%s/releases/%d" % (args.repo, release["id"]),
               "-F", "draft=false")
            print("published %s: %s" % (args.tag, release["html_url"]))
        else:
            print("still a draft: look at it, then run again with --publish")
        return 0
    finally:
        if not keep:
            shutil.rmtree(tmp, ignore_errors=True)


def main(argv):
    ap = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    ap.add_argument("tag", help="the release's tag, vX.Y.Z")
    ap.add_argument("--check-dir", metavar="DIR",
                    help="CI: check a folder of built assets against the tag; no key, no gh")
    ap.add_argument("--key", help="the private key, a PEM file outside every repository")
    ap.add_argument("--dry-run", action="store_true", help="sign into a temporary folder; upload nothing")
    ap.add_argument("--publish", action="store_true", help="publish the draft after uploading")
    ap.add_argument("--repo", default=DEFAULT_REPO)
    try:
        args = ap.parse_args(argv[1:])
        if not args.key and not args.check_dir:
            ap.error("--key is required")
        return run(args)
    except Refusal as e:
        print("release_sign: %s" % e, file=sys.stderr)
        return 1


if __name__ == "__main__":
    sys.exit(main(sys.argv))
