# Releasing HBC

CI builds a release and leaves it as a **draft**. The owner signs it on the
PC that holds the key, with one command, and publishes. The signing key is
never in CI.

```
git tag vX.Y.Z  ->  Release workflow (GitHub)  ->  draft: DOL, ELF, 2 WADs, SHA256SUMS
                                                        |
        tools/release_sign.py vX.Y.Z --key ...  (owner's PC)
                                                        v
                      .sig files added to the draft  ->  --publish
```

All commands are for Windows in Git Bash, from the repository root, with the
repo's `.venv` Python. Set it once per shell:

```sh
PY=.venv/Scripts/python.exe
```

## One-time setup

1. **The signing key.** Outside every repository (the script refuses a key
   inside a git checkout):

   ```sh
   mkdir -p "$(dirname "$KEY")"
   $PY tools/wadsign.py keygen "$KEY"
   ```

   It refuses to overwrite a file and prints the `#define UPDATE_PUBLIC_KEY`
   block. `$PY tools/wadsign.py pubkey KEY.pem` prints it again. The public
   block goes into `channel/channelapp/config.h` (already done: it is there).
   `release_sign.py` checks that the key you give it is the one in
   `config.h`, so a wrong key is caught before anything is signed.
2. **Back the key up in two places** (for example an encrypted drive and a
   password manager). One copy is one disk failure from losing every
   installed Wii's update path.
3. **GitHub CLI**, logged in as an account that can edit releases on
   `Monsterray/hbc-reborn`:

   ```sh
   gh auth login
   gh auth status
   ```
4. **The Wii common key, as a repository secret.** The WAD packer needs the
   16-byte Wii common key (README, "Retail WAD"), so the Release workflow
   reads it from the secret `WII_COMMON_KEY`: 32 hex digits. It is a
   Nintendo key, not the update signing key. Set it once (it reads the
   value from your keys file and does not print it):

   ```sh
   xxd -p -c 32 ~/.wii/common-key | gh secret set WII_COMMON_KEY -R Monsterray/hbc-reborn
   ```

   The workflow masks it, writes it to a temporary folder only for the
   packing steps, and deletes it afterwards. Without the secret the
   workflow fails at once with a message that says so.
5. **The first release that carries the key must be installed by hand**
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
   $PY tests/release_version.py          # both fields agree
   git add channel/channelapp/config.h channel/title/Makefile docs/release-notes/v1.16.0.md
   git commit -m "Release HBC 1.16.0"
   git push origin develop
   ```
2. **Merge develop into master** (AGENTS.md: master moves only at a
   release) and push it; CI runs on master's push:

   ```sh
   git switch master
   git merge --no-ff develop -m "Merge HBC 1.16.0 into master"
   git push origin master
   git switch develop
   ```
3. **Tag the merge on master and push the tag.** The workflow refuses a tag
   that is not on master, or that does not match both version fields.

   ```sh
   git tag v1.16.0 master
   git push origin v1.16.0
   ```
4. **Watch the workflow.** It builds the OHBC DOL, ELF and WAD, runs the
   tests, builds the LULZ WAD, writes `SHA256SUMS`, and creates the draft:

   ```sh
   gh run list -R Monsterray/hbc-reborn --workflow Release --limit 3
   gh run watch -R Monsterray/hbc-reborn
   ```

   The draft has `hbc-X.Y.Z.dol`, `hbc-X.Y.Z.elf`,
   `hbc-reborn-X.Y.Z-OHBC.wad`, `hbc-reborn-X.Y.Z-LULZ.wad` and `SHA256SUMS`.
   Re-run by hand with *Run workflow* (a tag input) if it failed for a
   reason outside the code; delete a half-made draft first
   (`gh release delete v1.16.0`, which keeps the tag).
5. **Dry run.** Downloads the WADs, checks the hashes and each WAD's title
   ID and version against the tag, signs both, verifies the signatures,
   uploads nothing:

   ```sh
   $PY tools/release_sign.py v1.16.0 --key "$KEY" --dry-run
   ```
6. **Sign and upload** (still a draft):

   ```sh
   $PY tools/release_sign.py v1.16.0 --key "$KEY"
   ```

   It adds `hbc-reborn-X.Y.Z-OHBC.wad.sig` and `-LULZ.wad.sig`, then checks
   that every asset is on the draft.
7. **Check the draft** in the browser (`gh release view v1.16.0 --web`):
   the notes, the seven assets, "Draft".
8. **Publish:**

   ```sh
   $PY tools/release_sign.py v1.16.0 --key "$KEY" --publish
   ```

   `--publish` runs the whole flow again (a new, equally valid signature
   replaces each `.sig`), checks that every asset is on the draft, then
   publishes. After it, test an update from the previous release on the dev
   Wii (the bench queue).

Never sign a WAD you built yourself in place of the draft's: a rebuilt WAD,
even from the same source, does not fit the signature of the other. The
signed bytes are the ones CI built and listed in `SHA256SUMS`.

## What HBC looks for

(`sdk/wiiupdate/release.c`, `channel/channelapp/source/update.c`.) The newest
release that is not a draft and not a prerelease, whose tag has a number, and
that has an asset whose name ends in `-OHBC.wad` (`-LULZ.wad` for a LULZ
build) with the asset of the same name plus `.sig` beside it. The workflow's
names, `hbc-reborn-X.Y.Z-OHBC.wad` and its `.wad.sig`, are what past
releases used and what that matches; the prefix is free. A release whose WAD
has no `.sig` is skipped, so a draft that is published by hand without the
signatures offers nothing. `tests/test_release_sign.py` runs HBC's own
matcher on these names.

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

## Why the key is not in CI

CI runs on a repository many people can push to, with code from pull
requests, and a workflow file can be edited by anyone who can push a branch
there. A key in CI secrets is a key that whoever can change a workflow can
read; and with it they could sign code for every Wii. So CI only builds, and
a person with the key, on a PC they control, signs the exact bytes CI built
after checking their hashes, title IDs and versions. The cost is one command.
The Wii common key in the secret `WII_COMMON_KEY` is a different matter: it
only packs the WAD, a signature by it protects nothing here, and the key is
well known; but it is Nintendo's, so it stays out of the logs and out of git.

## What is checked where

| Where | What |
| --- | --- |
| Workflow | tag form; tag is on master; tag = `config.h` = `channel/title/Makefile` version (`tests/release_version.py --tag`); host tests; each WAD's title ID and TMD version against the tag, and `SHA256SUMS` (`release_sign.py TAG --check-dir`) |
| `release_sign.py` | the key is not in a git checkout and is the key in `config.h`; the release is a draft; hashes; title IDs and versions again, on the files as downloaded; each signature verifies, and fails on a changed WAD; every asset present before publishing |
| HBC on the Wii | the `.sig` against the built-in key; the title ID three times; a newer version than installed |
