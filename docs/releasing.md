# Releasing HBC

CI builds everything that needs no Wii key and leaves it as a **draft**. The
owner then packs the two WADs from CI's files, signs them and publishes, with
one command, on the PC that holds both keys. No key of any kind is in GitHub.

```
git tag vX.Y.Z  ->  Release workflow (GitHub)  ->  DRAFT: ELF, OHBC DOL, LULZ DOL,
                                                   banner (.imet), SHA256SUMS
                                                        |
      tools/release_sign.py vX.Y.Z --key ...  (owner's PC, both keys here)
        download + hash check -> pack both WADs from CI's files -> check
        title ID, version, main content -> sign + verify -> upload WADs,
        .sig files and the new SHA256SUMS
                                                        v
                                         --publish after the last check
```

All commands are for Windows in Git Bash, from the repository root, with the
repo's `.venv` Python. Set it once per shell:

```sh
PY=.venv/Scripts/python.exe
```

## Why neither key is in CI

CI runs on a repository many people can push to, with code from pull
requests, and a workflow file can be edited by anyone who can push a branch
there. A secret in CI is a secret that whoever can change a workflow can
read.

- **The update signing key** would let that person sign code for every Wii
  that trusts it.
- **The Wii common key** is Nintendo's. The owner's decision is that no Wii key
  goes to GitHub, in a secret or anywhere else, and it stays out of logs and
  out of git. (It only unlocks the title key of the ticket template, so it
  protects nothing here; the reason is the rule, not the risk.)

So CI builds, and tests, what it can without a key, and publishes exactly the
inputs the WADs are made of. The PC packs the WADs from **CI's binaries**, not
from a local rebuild, and signs the result after checking hashes, title IDs,
versions and content. The cost is one command.

**Why the WAD inputs are draft assets and not a workflow artifact.** The
inputs are the OHBC DOL (also the release's DOL), the LULZ DOL and the banner
`hbc-X.Y.Z.imet`. They are assets of the draft because: `release_sign.py`
already talks to the draft and needs no extra access (an artifact needs the run
ID and the `actions:read` permission); artifacts expire (90 days by default),
so a re-sign next year would have nothing to start from; `SHA256SUMS` in one
place covers all of it, so the check is one list; and once published, anyone
can pack the same WAD from the public inputs and compare. The cost is two
small extra files on the release page, `hbc-X.Y.Z-LULZ.dol` and
`hbc-X.Y.Z.imet`. The workflow still passes the files between its own two jobs
as an artifact; that one is not used by the PC.

## One-time setup

1. **The signing key.** In a folder of your own user profile, outside every
   repository (the script refuses a key inside a git checkout). Set `KEY` to
   its path once per shell, for example `KEY=~/hbc-signing/hbc-update.pem`:

   ```sh
   mkdir -p "$(dirname "$KEY")"
   $PY tools/wadsign.py keygen "$KEY"
   ```

   It asks twice for a passphrase (12 characters or more), refuses to
   overwrite a file, writes the key encrypted with it, and prints the
   `#define UPDATE_PUBLIC_KEY` block. A key made before passphrases (HBC
   1.15.21) is encrypted in place, with the same public key, by
   `$PY tools/wadsign.py encrypt "$KEY"`; `release_sign.py` refuses a key
   without a passphrase except in a dry run. `$PY tools/wadsign.py pubkey
   "$KEY"` prints the block again. The public block goes into
   `channel/channelapp/config.h` (already done: it is there).
   `release_sign.py` checks that the key you give it is the one in
   `config.h` at the tag, so a wrong key is caught before anything is signed.
2. **Back the key up in two places** (for example an encrypted drive and a
   password manager), and keep the passphrase in the password manager. One
   copy is one disk failure from losing every installed Wii's update path.
3. **The Wii common key, on this PC.** The packing uses the same 16-byte key
   as `make -C channel/title` (README.md, "Retail WAD"): it is read from
   `~/.wii/common-key`, or from `$WII_KEYS_DIR/common-key`. If a retail WAD
   builds on this PC, it is in place. `release_sign.py` checks only that the
   file exists and is 16 bytes; the packing tools of `pywii/` read it, and
   nothing here prints, copies or uploads it. Keep it out of git (`keys/` and
   loose key files are ignored).
4. **GitHub CLI**, logged in as an account that can edit releases on
   `Monsterray/hbc-reborn`:

   ```sh
   gh auth login
   gh auth status
   ```
5. **Python packages**: `$PY -m pip install -r requirements.txt` (the script
   needs `cryptography` for signing and `pycryptodomex` for the packing).
6. **The first release that carries the key must be installed by hand**
   (install its WAD with a WAD manager, as for any HBC). An installed HBC
   accepts only the key it was built with, so a Wii running a build with no
   key (or another key) can not update itself to the first signed release.
   After that one, Wiis update themselves.

## Each release

1. **Bump the version and write the notes.** The last commit before the push
   sets both version fields (`channel/channelapp/config.h` and
   `channel/title/Makefile`, `major.minor.patch`, the patch at most 31) and
   its title starts `HBC x.y.z:` (a headline release: `Release HBC x.y.0`).
   Write `docs/release-notes/vX.Y.Z.md`. Its first line, if it starts with
   `# `, is the release title (`# HBC 1.16.0: the headline`); the rest is
   the body. With no file the draft gets a placeholder.

   ```sh
   $PY tests/host/release_version.py          # both fields agree
   git add channel/channelapp/config.h channel/title/Makefile docs/release-notes/v1.16.0.md
   git commit -m "Release HBC 1.16.0"
   git push origin develop
   ```
2. **Merge develop into master with `git commit-tree`, and tag the merge**
   (AGENTS.md: master moves only at a release, by merging `develop`; this is
   how 1.14.0 and 1.15.0 were made). The merge commit has the parents master
   and develop and the tree of develop, so there is no branch switch and no
   merge conflict to resolve; the annotated tag goes on that commit:

   ```sh
   M=$(git commit-tree -p master -p develop -m "Merge HBC 1.16.0 into master" "develop^{tree}")
   git update-ref refs/heads/master "$M" "$(git rev-parse master)"
   git tag -a v1.16.0 -m "HBC 1.16.0" "$M"
   git show --stat --format='%H %P' "$M" | head -3   # two parents
   ```

   Push master first (CI runs on its push), then the tag. The Release workflow
   refuses a tag that is not on master, or that does not match both version
   fields:

   ```sh
   git push origin master
   git push origin v1.16.0
   ```

   If `master` is checked out in a worktree, `update-ref` leaves that
   worktree's files behind: update it with `git -C <worktree> reset --hard master`
   once it is clean.
3. **Watch the workflow.** It builds the banner, the OHBC DOL and ELF, runs the
   tests, builds the LULZ DOL (each build checks its TMD), writes
   `SHA256SUMS`, and creates the draft:

   ```sh
   gh run list -R Monsterray/hbc-reborn --workflow Release --limit 3
   gh run watch -R Monsterray/hbc-reborn
   ```

   The draft has `hbc-X.Y.Z.dol`, `hbc-X.Y.Z.elf`, `hbc-X.Y.Z-LULZ.dol`,
   `hbc-X.Y.Z.imet` and `SHA256SUMS`: **no WAD and no `.sig` yet**. Re-run by
   hand with *Run workflow* (a tag input) if it failed for a reason outside
   the code; delete a half-made draft first (`gh release delete v1.16.0`,
   which keeps the tag). HBC never sees a draft.
4. **Fetch the tag**, so the PC packs with the sources of the tagged commit
   (the script reads `channel/title` and `pywii/` from the tag with `git
   archive`, not from the working tree):

   ```sh
   git fetch origin --tags
   ```
5. **Dry run.** Downloads CI's files, checks the hashes, packs both WADs,
   checks each WAD's title ID, version and main content, signs and verifies,
   and uploads nothing. Everything lands in a temporary folder whose path it
   prints:

   ```sh
   $PY tools/release_sign.py v1.16.0 --key "$KEY" --dry-run
   ```
6. **Pack, sign and upload** (still a draft):

   ```sh
   $PY tools/release_sign.py v1.16.0 --key "$KEY"
   ```

   It adds `hbc-reborn-X.Y.Z-OHBC.wad`, `-LULZ.wad` and a `.sig` for each,
   replaces `SHA256SUMS` with a list that also holds their hashes, and checks
   that every asset is on the draft.
7. **Check the draft** in the browser (`gh release view v1.16.0 --web`):
   the notes, the nine assets, "Draft".
8. **Publish:**

   ```sh
   $PY tools/release_sign.py v1.16.0 --key "$KEY" --publish
   ```

   `--publish` runs the whole flow again (it packs again; a new, equally valid
   WAD and signature replace each old one, and `SHA256SUMS` follows), checks
   that every asset is on the draft, then publishes. After it, test an update
   from the previous release on the dev Wii (the bench queue).

`release_sign.py` refuses to publish while any asset is missing, so a draft
that has no WADs or `.sig` files can not go out by this script.

The signed bytes are the WADs this script packed from CI's DOLs, listed in
`SHA256SUMS`. Never sign a WAD from a local rebuild in its place: a rebuilt
DOL, even from the same source, is another file.

## Dry run on this PC, before the first real tag

To try the packing without a release (no draft, no upload), take CI's files
from a folder, with a throwaway key whose public block is in a scratch copy of
the repository; `--from-dir` allows `--dry-run` only, and `--tree REV` picks
the sources to pack with (the tag by default). The WADs it packs must equal
what `make -C channel/title` packs from the same DOLs (checked on 2026-11-05:
byte for byte, both titles).

In Git Bash, from the repository root. `D` holds CI-style files and `S` the
scratch area; `V` is the version in `config.h`. Never use the real key here:

```sh
PY=$PWD/.venv/Scripts/python.exe; V=1.15.15; S=$TEMP/rel_dry; D=$S/ci
mkdir -p $D && cd "$(git rev-parse --show-toplevel)"
# 1. CI's files, built as CI builds them (MSYS2 devkitPro shell, see README):
make -C wiipax && make -C channel/banner PYTHON=$PY
cp channel/banner/channel.imet $D/hbc-$V.imet
make -C channel/channelapp channel TITLE=OHBC
make -C channel/channelapp channelapp-channel.elf TITLE=OHBC
cp channel/channelapp/channelapp-channel.dol $D/hbc-$V.dol
cp channel/channelapp/channelapp-channel.elf $D/hbc-$V.elf
make -C channel/title PYTHON=$PY TITLE=OHBC check      # what make packs
cp channel/title/channel_retail.wad $S/make-OHBC.wad
make -C channel/channelapp clean && make -C wiipax
make -C channel/channelapp channel TITLE=LULZ
cp channel/channelapp/channelapp-channel.dol $D/hbc-$V-LULZ.dol
make -C channel/title PYTHON=$PY TITLE=LULZ check
cp channel/title/channel_retail.wad $S/make-LULZ.wad
(cd $D && sha256sum hbc-* > SHA256SUMS)
# 2. A scratch clone whose config.h has the public half of a throwaway key
#    (the key goes outside every checkout; the clone is where the script's
#    "key = key in config.h" check is satisfied):
git clone -q . $S/clone && cp tools/release_sign.py $S/clone/tools/
(cd $S/clone && $PY - <<'EOF'
import pathlib, re, sys
sys.path.insert(0, "tools")
import wadsign
from cryptography.hazmat.primitives import serialization
from cryptography.hazmat.primitives.asymmetric import ec
key = ec.generate_private_key(ec.SECP256R1())
pathlib.Path("../fake.pem").write_bytes(key.private_bytes(
    serialization.Encoding.PEM, serialization.PrivateFormat.PKCS8,
    serialization.NoEncryption()))
cfg = pathlib.Path("channel/channelapp/config.h")
text = cfg.read_text()
m = re.search(r"#define UPDATE_PUBLIC_KEY\s*\{(?:[^}\\]|\\\r?\n)*\}", text)
cfg.write_text(text[:m.start()] + wadsign.c_initializer(wadsign.public_point(key)) + text[m.end():])
EOF
git -c user.name=t -c user.email=t@t commit -qam scratch)
# 3. The dry run (HEAD of the clone is the scratch commit):
cd $S/clone && $PY tools/release_sign.py v$V --key $S/fake.pem --from-dir $D --tree HEAD --dry-run
# 4. Compare with what make packed; the script prints the folder it wrote:
cmp <OUT>/hbc-reborn-$V-OHBC.wad $S/make-OHBC.wad
cmp <OUT>/hbc-reborn-$V-LULZ.wad $S/make-LULZ.wad
```

Expect "hashes: ok", a "packed ... ok" and a "decrypted main content ... ok"
line per WAD, "signed ... verified" per WAD, and no key or key bytes anywhere.
Delete `$S` and the `hbc-release-*` folder in `%TEMP%` afterwards; the key is
throwaway, but it is a key.

## What HBC looks for

(`sdk/wiiupdate/release.c`, `channel/channelapp/source/update.c`.) The newest
release that is not a draft and not a prerelease, whose tag has a number, and
that has an asset whose name ends in `-OHBC.wad` (`-LULZ.wad` for a LULZ
build) with the asset of the same name plus `.sig` beside it. The names,
`hbc-reborn-X.Y.Z-OHBC.wad` and its `.wad.sig`, are what past releases used
and what that matches; the prefix is free. A release whose WAD has no `.sig`
is skipped, so a draft that is published by hand without the signatures
offers nothing. `tests/host/test_release_sign.py` runs HBC's own matcher on these
names.

## If the key is lost

No installed HBC can update again, because the key is part of the installed
channel and a Wii accepts one key only. Make a new key (`keygen`), put its
public block in `config.h`, release as usual, and tell users to install that
WAD by hand once (as for the first release). Back the new key up better.

## If the key leaks

Anyone who can put a file on a release can install code on every Wii that
trusts the key. Destroy the leaked key, make a new
one and put it in `config.h`. Installed Wiis keep trusting the old key and
refuse updates signed with the new one, so there is no remote fix: release a
WAD with the new key and have users install it by hand. Until they do, anyone
holding the old key can sign code those Wiis accept. Treat every release
signed after the leak as suspect, and say so in the notes. Delete the
published releases that carry old-key signatures, so HBC finds nothing to
offer from them.

## What is checked where

| Where | What |
| --- | --- |
| Workflow | tag form; tag is on master; tag = `config.h` = `channel/title/Makefile` version (`tests/host/release_version.py --tag`); host tests; each build's TMD; the files and `SHA256SUMS`, no WAD or signature, the two DOLs differ (`release_sign.py TAG --check-dir`) |
| `release_sign.py` | the key is not in a git checkout and is the key in `config.h` at the tag; the common key is on this PC; the release is a draft; hashes of CI's files; WADs packed from them with the tagged recipe; title IDs and versions; the main content is CI's DOL (TMD record and decrypted); each signature verifies, and fails on a changed WAD; every asset present and `SHA256SUMS` listing them before publishing |
| HBC on the Wii | the `.sig` against the built-in key; the title ID three times; a newer version than installed |
