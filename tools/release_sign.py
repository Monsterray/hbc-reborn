#!/usr/bin/env python3
"""Packs the WADs of a drafted HBC release on the owner's PC, signs them, and
publishes, so that installed channels will take the release as an update.

  release_sign.py vX.Y.Z --key KEY.pem [--dry-run | --publish] [--repo OWNER/REPO]
  release_sign.py vX.Y.Z --key KEY.pem --from-dir DIR --dry-run   (local test)
  release_sign.py vX.Y.Z --check-dir DIR      (CI: checks the built files, no key)

CI (.github/workflows/release.yml) builds everything that needs no Wii key,
the OHBC DOL and ELF, the LULZ DOL and the banner, and leaves them on a draft
with SHA256SUMS. No Wii key and no signing key is in CI. This script, on the
PC that has both:

  1. downloads those files with gh into a temporary folder and checks every
     hash against SHA256SUMS;
  2. packs hbc-reborn-X.Y.Z-OHBC.wad and -LULZ.wad from them with the
     channel/title recipe and PyWii's tools as they are at the tag, using the
     Wii common key the build already reads (~/.wii/common-key or
     $WII_KEYS_DIR; README, "Retail WAD"). Only those tools read the key:
     this script never reads, prints, copies or uploads it;
  3. checks each WAD's ticket and TMD title ID and its TMD version against the
     tag, and that its main content is CI's DOL;
  4. signs both with tools/wadsign.py's code and verifies each signature
     (also against the key built into channel/channelapp/config.h);
  5. uploads the WADs and .sig files, and re-uploads SHA256SUMS with their
     hashes added.

It publishes the draft only with --publish, after a last check that every
asset is there. --dry-run does all of it into the temporary folder and
uploads nothing. --from-dir takes CI's files from a local folder instead of
the draft (a dry run only; --tree REV picks the sources to pack with, the tag
by default). The private key is read, never printed, copied or uploaded, and
a key file inside a git checkout is refused. Outside a dry run the key must
have a passphrase (tools/wadsign.py encrypt), asked for once, and the tag
must point to the same commit on GitHub as here: CI built the one, the WADs
are packed from the other.

Needs `gh` (logged in with `gh auth login`), `git`, and the packages in
requirements.txt (cryptography, pycryptodomex).
"""

import argparse
import hashlib
import io
import json
import os
import pathlib
import re
import shutil
import struct
import subprocess
import sys
import tarfile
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


def dol_name(version, title):
    """The DOL CI built for a title. The OHBC one is the release's own DOL."""
    v = "%d.%d.%d" % version
    return "hbc-%s.dol" % v if title == "OHBC" else "hbc-%s-%s.dol" % (v, title)


def imet_name(version):
    return "hbc-%d.%d.%d.imet" % version


def input_names(version):
    """What CI builds for the WADs: a DOL per title, and the banner."""
    return [dol_name(version, t) for t in TITLES] + [imet_name(version)]


def ci_asset_names(version):
    """What the CI draft carries, before packing and signing."""
    return ["hbc-%d.%d.%d.elf" % version] + input_names(version) + [SUMS_NAME]


def release_asset_names(version):
    """Every asset a published release has: what CI built, both WADs with
    their signatures, and the sums."""
    wads = wad_names(version)
    return ci_asset_names(version)[:-1] + wads + [sig_name(w) for w in wads] + [SUMS_NAME]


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


def merged_sums(old, added, keep):
    """The new SHA256SUMS text: the old lines for the names in keep (what CI
    built), then the hashes of added (name -> bytes). A repeat run drops the
    last run's WAD and .sig lines, so none is listed twice."""
    out = {n: h for n, h in old.items() if n in keep}
    for n, data in added.items():
        out[n] = hashlib.sha256(data).hexdigest()
    return "".join("%s  %s\n" % (h, n) for n, h in out.items())


def check_sums_complete(sums, version):
    """SHA256SUMS lists every asset but itself."""
    missing = [n for n in release_asset_names(version) if n != SUMS_NAME and n not in sums]
    if missing:
        raise Refusal("SHA256SUMS does not list: " + ", ".join(missing))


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


def _parts(data):
    """(ticket bytes, TMD bytes) of a WAD."""
    if len(data) < 0x20:
        raise Refusal("the WAD is shorter than its header")
    hdr, kind, certs, _, tik, tmd, _, _ = struct.unpack(">I4sIIIIII", data[:0x20])
    if hdr != 0x20 or kind not in (b"Is\0\0", b"ib\0\0"):
        raise Refusal("not a WAD: header %r" % data[:8])
    tik_at = _align(hdr) + _align(certs)
    tmd_at = tik_at + _align(tik)
    if tmd_at + tmd > len(data) or tik < 0x1e4 or tmd < 0x1e4:
        raise Refusal("the WAD's ticket or TMD runs past the file")
    return data[tik_at:tik_at + tik], data[tmd_at:tmd_at + tmd]


def wad_info(data):
    """(ticket title ID, TMD title ID, TMD version) from a WAD's bytes."""
    tik_b, tmd_b = _parts(data)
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


def wad_content_records(data):
    """[(index, size, sha1)] from the WAD's TMD content records (0x24 bytes each on the Wii)."""
    _, tmd_b = _parts(data)
    m0 = _body_offset(tmd_b, "TMD")
    n = struct.unpack(">H", tmd_b[m0 + 0x9e:m0 + 0xa0])[0]
    out = []
    for i in range(n):
        rec = tmd_b[m0 + 0xa4 + 0x24 * i:m0 + 0xa4 + 0x24 * (i + 1)]
        if len(rec) < 0x24:
            raise Refusal("the WAD's TMD content records run past the TMD")
        _, index, _, size = struct.unpack(">IHHQ", rec[:16])
        out.append((index, size, rec[16:36]))
    return out


def check_content(data, dol):
    """The TMD says content 1 (the channel's DOL) is CI's DOL: size and SHA-1."""
    recs = {i: (size, sha) for i, size, sha in wad_content_records(data)}
    if 1 not in recs:
        raise Refusal("the WAD's TMD has no content 1")
    size, sha = recs[1]
    if size != len(dol) or sha != hashlib.sha1(dol).digest():
        raise Refusal("the WAD's main content is not the DOL CI built")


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


# ---- packing ---------------------------------------------------------------

def export_tree(rev, dest):
    """The sources the packing needs, from git at rev, into dest: what `make`
    in channel/title would use at that revision."""
    r = subprocess.run(["git", "-C", str(ROOT), "archive", "--format=tar", rev,
                        "channel/title", "channel/channelapp/config.h", "pywii"],
                       stdout=subprocess.PIPE, stderr=subprocess.PIPE)
    if r.returncode:
        raise Refusal("git archive %s failed: %s (git fetch --tags?)" %
                      (rev, r.stderr.decode(errors="replace").strip()))
    with tarfile.open(fileobj=io.BytesIO(r.stdout)) as tar:
        for m in tar.getmembers():
            if m.name.startswith("/") or ".." in pathlib.PurePosixPath(m.name).parts:
                raise Refusal("git archive: unsafe path %r" % m.name)
        tar.extractall(dest, **({"filter": "data"} if hasattr(tarfile, "data_filter") else {}))
    return pathlib.Path(dest)


def check_tree_version(tree, version):
    text = (pathlib.Path(tree) / "channel/title/Makefile").read_text()
    m = re.search(r"^CHANNEL_VERSION\s*=\s*(\S+)$", text, re.M)
    if not m or m.group(1) != "%d.%d.%d" % version:
        raise Refusal("channel/title/Makefile says version %s, the tag says %d.%d.%d" %
                      (m and m.group(1), *version))


def common_key_path():
    """Where the packing tools look for the Wii common key (PyWii's key_dir)."""
    base = os.environ.get("WII_KEYS_DIR")
    if not base:
        home = os.path.expanduser("~")
        if home == "~":
            home = os.environ.get("HOME", "")
        base = os.path.join(home, ".wii")
    return pathlib.Path(base) / "common-key"


def check_common_key_present():
    """Only that the file is there and 16 bytes long: it is not read here."""
    p = common_key_path()
    if not p.is_file() or p.stat().st_size != 16:
        raise Refusal("no 16-byte Wii common key at %s (README.md, 'Retail WAD'; "
                      "docs/releasing.md): packing the WADs needs it on this PC" % p)


def _tool(tree, name, *args, cwd):
    tool = pathlib.Path(tree) / "pywii/pywii-tools" / name
    r = subprocess.run([sys.executable, str(tool), *args], cwd=str(cwd),
                       stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
    if r.returncode:
        raise Refusal("%s failed:\n%s" % (name, r.stdout.decode(errors="replace").strip()))


def pack_wad(tree, title, version, dol, imet, out):
    """The recipe of channel/title/Makefile (channel_retail.wad), step by step,
    in a copy of the tree's channel/title: contents, retitled ticket and TMD,
    TMD contents and version, wadpack.py. The tools read the common key, as
    they do under `make`."""
    work = pathlib.Path(tree) / ("work-" + title)
    shutil.copytree(pathlib.Path(tree) / "channel/title", work)
    (work / "00000000").write_bytes((work / "footer").read_bytes() + imet)
    (work / "00000001").write_bytes(dol)
    shutil.copyfile(work / "cetk.template", work / "retail/cetk")
    shutil.copyfile(work / "tmd.template", work / "retail/tmd")
    _tool(tree, "retitle.py", "tik", "retail/cetk", title, cwd=work)
    _tool(tree, "retitle.py", "tmd", "retail/tmd", title, cwd=work)
    _tool(tree, "tmdupdatecr.py", "retail/tmd", str(work), cwd=work)
    _tool(tree, "tmdvers.py", "retail/tmd", "%d.%d.%d" % version, cwd=work)
    _tool(tree, "wadpack.py", "channel_retail.wad", "retail/", ".", cwd=work)
    shutil.copyfile(work / "channel_retail.wad", out)


def pack_and_check(tree, version, inputs, outdir, packer=pack_wad):
    """Packs both WADs from CI's files and checks each one. inputs: name ->
    bytes. Returns name -> bytes."""
    wads = {}
    for name, title in zip(wad_names(version), TITLES):
        dol = inputs[dol_name(version, title)]
        path = pathlib.Path(outdir) / name
        packer(tree, title, version, dol, inputs[imet_name(version)], path)
        data = path.read_bytes()
        check_wad(data, title, version)
        check_content(data, dol)
        print("packed %s: title %s, version 0x%04x, main content is %s: ok" %
              (name, title, tmd_version(version), dol_name(version, title)))
        wads[name] = data
    return wads


def check_decrypts(tree, wad_path, dol):
    """The WAD's main content, decrypted with its own ticket, is CI's DOL
    (PyWii, in this process; the common key is not printed)."""
    sys.path.insert(0, str(pathlib.Path(tree) / "pywii/Common"))
    import pywii as wii
    wii.loadkeys()
    w = wii.WiiWad(str(wad_path))
    try:
        got = w.getcontent(1)
    finally:
        w.f.close()
    if got != dol:
        raise Refusal("%s: the decrypted main content is not the DOL CI built" %
                      pathlib.Path(wad_path).name)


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


def remote_tag_commit(repo, tag):
    """The commit the tag points to on GitHub (an annotated tag followed to
    its commit)."""
    obj = json.loads(gh("api", "repos/%s/git/ref/tags/%s" % (repo, tag)).decode())["object"]
    for _ in range(4):
        if obj["type"] == "commit":
            return obj["sha"]
        if obj["type"] != "tag":
            break
        obj = json.loads(gh("api", "repos/%s/git/tags/%s" % (repo, obj["sha"])).decode())["object"]
    raise Refusal("the tag %s on GitHub does not point to a commit" % tag)


def local_commit(rev):
    r = subprocess.run(["git", "-C", str(ROOT), "rev-parse", "--verify", "--quiet", rev + "^{commit}"],
                       stdout=subprocess.PIPE, stderr=subprocess.PIPE)
    if r.returncode:
        raise Refusal("%s is not a commit here (git fetch --tags?)" % rev)
    return r.stdout.decode().strip()


def check_same_commit(remote, local, tag):
    """CI built the remote tag; the WADs are packed from the local one. They
    must be the same commit, or a moved tag could get a WAD signed."""
    if remote != local:
        raise Refusal("the tag %s is %s on GitHub but %s here: fetch the tags (git fetch --tags "
                      "--force) and look at why it moved before signing" % (tag, remote[:12], local[:12]))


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
    """For CI, after the build: the folder has every file CI builds, SHA256SUMS
    matches all of them, the two DOLs differ (the title ID is built in), and
    no WAD is there (CI has no Wii key)."""
    folder = pathlib.Path(folder)
    names = ci_asset_names(version)
    missing = [n for n in names if not (folder / n).is_file()]
    if missing:
        raise Refusal("missing from %s: %s" % (folder, ", ".join(missing)))
    stray = [p.name for p in folder.iterdir() if p.suffix in (".wad", ".sig")]
    if stray:
        raise Refusal("CI must not hold WADs or signatures: " + ", ".join(stray))
    sums = parse_sums((folder / SUMS_NAME).read_text())
    others = [n for n in names if n != SUMS_NAME]
    files = {n: (folder / n).read_bytes() for n in others}
    check_hashes(sums, files, others)
    if files[dol_name(version, "OHBC")] == files[dol_name(version, "LULZ")]:
        raise Refusal("the OHBC and LULZ DOLs are identical: the title ID was not rebuilt")
    for n in others:
        print("%s: hash ok" % n)


def load_inputs(source, version):
    """name -> bytes of the files CI built, checked against SHA256SUMS. source
    maps names to a way of getting them (a path); the sums text is returned
    too."""
    sums_text = source[SUMS_NAME].read_text()
    sums = parse_sums(sums_text)
    inputs = {n: source[n].read_bytes() for n in input_names(version)}
    check_hashes(sums, inputs, ci_asset_names(version)[:-1])
    print("hashes: ok (%d files listed)" % len(sums))
    return inputs, sums


def run(args):
    version = parse_tag(args.tag)
    if args.check_dir:
        check_dir(args.check_dir, version)
        return 0
    if args.publish and args.dry_run:
        raise Refusal("--publish and --dry-run do not go together")
    if args.from_dir and not args.dry_run:
        raise Refusal("--from-dir is for a dry run only (--dry-run): nothing local is uploaded")
    check_key_path(args.key)
    import wadsign
    if not args.dry_run and not wadsign.is_encrypted(args.key):
        raise Refusal("the key has no passphrase: run tools/wadsign.py encrypt KEY first "
                      "(only a --dry-run takes a key without one)")
    if args.tree and not args.dry_run:
        raise Refusal("--tree is for a dry run only (--dry-run): a release is packed from its tag")
    if not args.from_dir and not shutil.which("gh"):
        raise Refusal("gh is not installed or not on PATH")
    if not shutil.which("git"):
        raise Refusal("git is not installed or not on PATH")
    key = wadsign.load(args.key)  # asks for the passphrase; exits, without printing the key, on a bad file
    check_common_key_present()

    tmp = pathlib.Path(tempfile.mkdtemp(prefix="hbc-release-"))
    keep = args.dry_run
    try:
        tree = export_tree(args.tree or args.tag, tmp / "tree")
        check_tree_version(tree, version)
        pub = config_public_key((tree / "channel/channelapp/config.h").read_text())
        if pub != wadsign.public_point(key):
            raise Refusal("this key is not the one in channel/channelapp/config.h "
                          "(UPDATE_PUBLIC_KEY): HBC would refuse what it signs")

        release = None
        if args.from_dir:
            folder = pathlib.Path(args.from_dir)
            source = {n: folder / n for n in ci_asset_names(version)}
            absent = [n for n, p in source.items() if not p.is_file()]
            if absent:
                raise Refusal("missing from %s: %s" % (folder, ", ".join(absent)))
        else:
            check_same_commit(remote_tag_commit(args.repo, args.tag), local_commit(args.tag), args.tag)
            print("the tag %s is the same commit on GitHub and here: ok" % args.tag)
            release = find_release(args.repo, args.tag)
            if not release["draft"]:
                raise Refusal("%s is already published; nothing to sign" % args.tag)
            have = asset_map(release)
            absent = [n for n in ci_asset_names(version) if n not in have]
            if absent:
                raise Refusal("the draft is missing: " + ", ".join(absent))
            (tmp / "ci").mkdir()
            source = {n: tmp / "ci" / n for n in ci_asset_names(version)}
            for n, p in source.items():
                download(args.repo, have[n], p)
        inputs, old_sums = load_inputs(source, version)

        out = tmp / "out"
        out.mkdir()
        wads = pack_and_check(tree, version, inputs, out)
        for n, title in zip(wad_names(version), TITLES):
            check_decrypts(tree, out / n, inputs[dol_name(version, title)])
            print("%s: decrypted main content equals %s: ok" % (n, dol_name(version, title)))
        sigs = sign_wads(key, wads, out)
        for n, path in sigs.items():
            print("signed %s -> %s (%d bytes), verified" % (n, path.name, path.stat().st_size))
        added = dict(wads)
        added.update({sig_name(n): p.read_bytes() for n, p in sigs.items()})
        sums_text = merged_sums(old_sums, added, ci_asset_names(version)[:-1])
        check_sums_complete(parse_sums(sums_text), version)
        (out / SUMS_NAME).write_text(sums_text)

        if args.dry_run:
            print("dry run: nothing uploaded; the WADs, signatures and SHA256SUMS are in %s" % out)
            return 0
        for n in wads:
            upload(args.repo, release, n, out / n)
            print("uploaded", n)
            upload(args.repo, release, sig_name(n), sigs[n])
            print("uploaded", sig_name(n))
        release = find_release(args.repo, args.tag)
        upload(args.repo, release, SUMS_NAME, out / SUMS_NAME)
        print("uploaded", SUMS_NAME)
        release = find_release(args.repo, args.tag)
        final_check(release, version)
        # The sums on GitHub list every asset, with the hashes just computed.
        got = tmp / "sums-check"
        download(args.repo, asset_map(release)[SUMS_NAME], got)
        if parse_sums(got.read_text()) != parse_sums(sums_text):
            raise Refusal("the SHA256SUMS on the draft is not the one just made")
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
    ap.add_argument("--from-dir", metavar="DIR",
                    help="take CI's files from this folder, not the draft (with --dry-run)")
    ap.add_argument("--tree", metavar="REV",
                    help="pack with the sources at this git revision (default: the tag)")
    ap.add_argument("--key", help="the private key, a PEM file outside every repository")
    ap.add_argument("--dry-run", action="store_true",
                    help="do everything into a temporary folder; upload nothing")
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
