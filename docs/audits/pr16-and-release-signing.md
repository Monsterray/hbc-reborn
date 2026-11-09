# Audit: PR 16 (signed updates) and release signing

> **Resolution (2026-11-09).** Every fix listed in section 6 is done on the
> branch `signed-updates`, which merges `pr16-signed-updates` (keeping
> quatric's commits) and the three release-pipeline commits onto develop
> 1.15.21, as HBC 1.15.22. `merge-pr16` and `release-signing` are not needed
> any more. The fixes, the evidence and the Wii results are in
> [docs/history/1.15.md](../history/1.15.md), "1.15.22"; what is still open
> is in [docs/review.md](../review.md), "Signed updates: what is still open".
> Two things this audit did not foresee came up while fixing it: the merged
> build fell below the MEM1 floor (the unwind tables are dropped now), and
> develop's new `tools/check_secrets.py` needed one reviewed exception
> (mbedTLS's PEM header strings). The audit below is kept as written, with
> this PC's paths taken out.


Date: 2026-11-09. Read-only audit against the local `develop` at `0bdfbf4`
(HBC 1.15.20). Nothing on the audited branches was changed.

| Branch | Checkout | Tip | Base | Commits not on develop |
|---|---|---|---|---|
| `pr16-signed-updates` | its own worktree | `9309fef` | `25c23d4` (1.15.15) | 23 |
| `merge-pr16` | its own worktree | `e39969f` | `ce9e732` (1.15.16) | 24 |
| `release-signing` | its own worktree | `1674255` | `25c23d4` (1.15.15) | 24 |

How the branches relate:

- `pr16-signed-updates` holds quatric's 4 commits (`4a8479d`..`5cc1680`),
  the merge `7daa47e`, and 18 fix and test commits on top.
- `merge-pr16` is `pr16-signed-updates` plus one merge commit, `e39969f`,
  into the old develop `ce9e732` (1.15.16). The merge was clean: the
  remerge diff is empty. It adds nothing of its own.
- `release-signing` is `pr16-signed-updates` up to `23a895c`. It does not
  have the last two test commits, `e8a4513` and `9309fef`. It adds three
  commits of its own: `374f1cc`, `9076ca5` and `1674255`.

So there are two bodies of work to judge: **PR 16** (shared by all three
branches) and the **release pipeline** (the three commits only on
`release-signing`).

## 1. Sensitive data (the top concern)

I searched the full history of each branch against develop
(`git log -p develop..<branch>`), every commit and not only the tip. The
search left out the vendored `sdk/wiiupdate/mbedtls`. I looked for PEM
blocks, private-key words, `keys/`, `.venv`, home and project paths, NAND,
OTP, boot0 and SEEPROM dumps, `keys.bin`, device and console IDs, serials,
tokens, passwords, long hex strings and base64 blobs. I also listed every
path that any commit added, changed or deleted.

**No private key, Wii key, dump, token or password is in any commit of any
of the three branches.**

- No commit adds a file under `keys/`, a `.pem`, a `.bin` or any other
  binary file outside mbedTLS.
- The only `-----BEGIN` text is the public root certificates in
  `sdk/wiiupdate/certs.h`.
- Every `generate_private_key` call is in test code or doc examples that
  make a throwaway key in memory: `tests/test_wiiupdate.py`,
  `tests/test_release_sign.py`, `tests/make_update_blobs.py` and the dry-run
  recipe in `docs/releasing.md`.
- The device ID and MAC show up only as code. `entropy.c` mixes them into
  the TLS seed and `update.c` logs whether each call worked, but no value
  is ever written into the repo.
- The REVIEW.md notes name bench job IDs and one IOS address
  (`0x93A75626`). None of them identifies a console.

**Public keys in the branches. All are fine to publish:**

- `channel/channelapp/config.h` `UPDATE_PUBLIC_KEY`, added in commit
  `23a895c`. This is the project's release key, an uncompressed P-256
  point of 65 bytes. I checked it with `cryptography`: it is a valid point.
  Its private half is not in any repo or checkout I looked at.
- The roots in `sdk/wiiupdate/certs.h`: the public CA certificates for the
  GitHub hosts.
- The three 40-hex strings are GitHub Action commit pins, not secrets.

**Local key files on this PC (ignored, never committed):**

- `keys/pr16-test.pem` and `keys/pr16-test-pubkey.h` in the pr16-signed-updates worktree. This
  is the throwaway PR 16 test key. `git check-ignore` shows that
  `.gitignore:12 *.pem` and `.gitignore:2 /keys/*` cover them.
- The main checkout's `keys/` holds a console `*_keys.bin`. It is
  ignored by `/keys/*` and `*keys.bin`, and no branch touches it.

**Workstation paths: these must be removed before a push.** None is a
secret, but they break develop's `tests/host/test_workstation_paths.py`.
One of them also publishes the folder where the signing key lives:

| File | Commit | Path |
|---|---|---|
| `docs/releasing.md` lines 63, 64, 165, 170, 181 (release-signing only) | `374f1cc` | a path in the owner's home folder: the Windows user name and the location of the **private signing key** |
| `tests/wii_wiiupdate.py` lines 22, 23, 77, 80 | `c37eae1` | a Python install, a research folder and the main checkout, by absolute path |
| `tests/wii_sigscan_probe.py` lines 11, 25 | `6781ba3` | two checkouts and a venv, by absolute path |
| `REVIEW.md` (PR 16 section) | `c37eae1` | the research folder, by absolute path |

These paths are in the **history** as well as the tips. A squash, or a
fix commit before the first push, is enough. Nothing from these branches
is on GitHub yet, so no history rewrite on GitHub is needed. If you
squash, the old commits stay only in the local branches.

**`.gitignore` against what the signing flow writes:**

- `tools/wadsign.py keygen` writes a PEM. `*.pem` covers it anywhere in
  the tree.
- `tools/release_sign.py` refuses a key file inside any git checkout
  (`check_key_path`), and it works in a `tempfile.mkdtemp()` folder outside
  the repo. Its packed WADs, `.sig` files and `SHA256SUMS` never land in the
  checkout. The temp folder is deleted, except after `--dry-run`, where it
  is kept on purpose and holds no key.
- `tests/make_update_blobs.py OUTDIR` writes `*.wad` (ignored) and
  `*.wad.sig` (**not** ignored). If someone points OUTDIR inside the repo,
  the test signatures show up as untracked files. They are not secret (they
  are signatures by a throwaway key), but a `*.sig` line, or making the
  script refuse an OUTDIR inside the repo, would close the gap. This is low
  priority.
- The signing key is written as **unencrypted** PKCS#8
  (`NoEncryption()` in `wadsign.py`), and `chmod 0o600` does nothing on
  Windows. Anyone who reads that file can sign an update that every
  installed HBC takes. This is the biggest key-handling gap. See the fixes.

## 2. PR 16: what it changes

Compared with its base (leaving out mbedTLS, which is 205 vendored files of
Mbed TLS 3.6.7), PR 16 changes 59 files: +6363/-1520 lines.

- **New `sdk/wiiupdate/`**:
  - `https.c`: mbedTLS client with `MBEDTLS_SSL_VERIFY_REQUIRED` and
    redirects.
  - `url.c`: https only, port 443 only, a host allowlist checked on every
    redirect hop.
  - `release.c`: walks GitHub's `/releases` JSON.
  - `verify.c`: ECDSA P-256 over SHA-256, with the domain prefix
    `HBC-WAD-SIGNATURE-1\0`.
  - `wad.c`: parse, title check, downgrade check, ES install.
  - `entropy.c`: the TLS seed, which fails closed.
  - `tlsverify.c`, `certs.h` and a README.
- **`update.c` rewritten.** The old `http.c`, `ecdsa.c` and `sha1.c` are
  removed, along with the XML update feed in `xml.c`.
- **`nandperm.c`**: one lock and one MEM2_PROT window for the NAND
  permission patch and the new signature-check patch
  (`nand_sigcheck_lift` and `nand_sigcheck_restore`).
  `sigscan.c` is a pure scan function with a limit on matches.
- **An Options row** to switch the update check off.
- **Tools**: `tools/wadsign.py`, `tools/gen_certs.py` and
  `tools/check_certs_live.py`.
- **Tests**:
  - host tests: `tests/test_wiiupdate.py`,
    `tests/test_wii_wiiupdate_install.py` and `tests/wiiupdate_host/`;
  - Dolphin: `tests/dolphin_wiiupdate_install.py`;
  - Wii: `tests/wii_wiiupdate.py` and `tests/wii_sigscan_probe.py`;
  - apps: `tests/wiiupdate_app`, `tests/wiiupdate_install_app` and
    `tests/sigscan_probe`.

### Does it still merge onto develop?

I checked with `git merge-tree --write-tree develop <branch>`, which
changes nothing. All three branches give the same two conflicts:

1. **`REVIEW.md`, modify/delete.** Develop split it into `docs/review.md`,
   `docs/history/` and `CHANGELOG.md`. The PR 16 notes (148 lines) must
   move by hand into `docs/review.md` or `docs/history/`.
2. **`channel/channelapp/Makefile`, content.** Develop's `USBGUARD` lines
   and PR 16's `WIIUPDATE` and `MBEDTLS` lines sit in the same three places.
   The fix is to keep both sides.

Git's rename detection carries PR 16's edits to tests that already existed
(`dolphin_meta`, `dolphin_options_edges`, `dolphin_transfer_progress`,
`test_memory_layout` and `wii_transfer_progress`) into `tests/dolphin`,
`tests/host` and `tests/wii`. **New** files still land in the old layout,
and develop's guards would fail on them:

- In the `tests/` root: `test_wiiupdate.py` and
  `test_wii_wiiupdate_install.py` belong in `tests/host`;
  `dolphin_wiiupdate_install.py` belongs in `tests/dolphin`;
  `wii_wiiupdate.py` and `wii_sigscan_probe.py` belong in `tests/wii`;
  `wiiupdate_app/`, `wiiupdate_install_app/` and `sigscan_probe/` belong in
  `tests/apps`; `wiiupdate_host/` belongs in `tests/host`;
  `make_update_blobs.py` belongs in `tests/lib` or `tools`.
  - `tests/host/test_tests_index.py::test_only_layer_folders` fails on the
    stray files.
  - `tests/README.md` must be regenerated (`tests/lib/make_index.py`).
  - CI runs `unittest discover -s tests/host`, so the new host tests would
    **silently not run** until they move.
  - Their `parents[...]` and `sys.path` lines must change after the move
    (to `tests/lib/testenv`).
- `tools/wadsign.py`, `gen_certs.py` and `check_certs_live.py` must take
  `--help`, as develop's kept tools do, or move to `tools/research`.
- `sdk/wiiupdate/README.md` needs an entry in `sdk/README.md` and the shape
  of develop's SDK READMEs.

## 3. PR 16: correctness and security

The core is sound and **fails closed** at every step I traced:

- **No key, no check.** `update_signal` returns at once while
  `UPDATE_PUBLIC_KEY` is all zeros. It also runs only when HBC runs as its
  own installed title (`title_get_id() == MY_TITLEID`).
- **Signature.** `wiiupdate_verify` needs exactly 64 bytes and a key that
  starts with 0x04. It runs `mbedtls_ecp_check_pubkey` and checks
  SHA-256(domain || WAD). Any mbedTLS error gives -1. `install_func`
  verifies the signature **before** the parse, the version check and any
  IOS patch.
- **Downgrade and replay.** `wiiupdate_wad_check` refuses a WAD whose
  *signed* TMD `title_version` is not greater than the installed version
  (`w.version <= installed`). It also refuses a WAD for another title
  (ticket title == TMD title == `MY_TITLEID`). This runs before the IOS
  patch. An old signed release that is replayed, even under a newer tag,
  is refused, because the tag is only used to decide whether to *offer*
  the update. The installed version is read back after
  `ES_AddTitleFinish`.
- **Partial or bad download.**
  - The WAD buffer is sized from the API's `size`, at most
    `UPDATE_MAX_WAD`. A longer `Content-Length` is refused before any byte
    is stored.
  - `to_buffer` stops at the buffer's end.
  - The install needs `wad.len == found->wad_size` exactly.
  - A cut or tampered WAD fails the signature.
  - The `.sig` must be exactly 64 bytes.
  - On an ES error mid-install, `ES_AddTitleCancel` runs. A first install
    that fails also deletes the ticket it added.
- **Transport.** TLS certificates are required and pinned to the roots in
  `certs.h`. Hosts are allowlisted on every redirect hop: `github.com`,
  `api.github.com` and `*.githubusercontent.com`. Only https on port 443 is
  allowed, with no userinfo and no IP literals. A wrong Wii clock gives a
  clear error. It does not let the connection through.
- **IOS patch.** The patch is lifted only around `wiiupdate_wad_install`,
  only with AHBPROT, and only after a scan for exact patterns at even
  addresses, at most two per pattern. Only the bytes it changed are put
  back. If it finds no site, it refuses ("IOS can not be patched").

**Wii evidence. This replaces the earlier "never tested on a Wii".** Bench
job `20261105-223327-015850` ran the install path on the dev Wii (IOS 58,
AHBPROT) from `tests/wiiupdate_install_app`, using the throwaway test key.
The results are in the bench run folder of job 20261105-223327-015850 (`install_result.txt`):

- tampered WAD, wrong key and 63-byte signature: each refused at the
  signature, with no lift;
- downgrade and same version: refused at the pre-check, with no lift;
- newer version: installed. One site was lifted, and the version went
  from 2543 to 2559;
- `lift_restored`: PASS. The site is found again after the restore;
- the restore to 1.15.15 with `wadinstall` on IOS 249: installed 2543.

The job's exit code was 1. The two later commits, `e8a4513` and `9309fef`,
change the LULZ checks in that script. I did not rerun it, so I have not
confirmed that they fix the exit code.

**Not yet shown on a Wii:**

- the whole flow from the channel's own UI against a real, signed GitHub
  release (network → offer → download → verify → install → restart into
  the new version);
- `wad_size` from a real release;
- the Wii Menu showing the updated channel.

### Findings, by weight

1. **Medium: the signature-check scan is heuristic.**
   `nand_sigcheck_lift` patches every exact 4-byte match from IOS's heap
   start up to `0x94000000`, data as well as code, up to two per pattern.
   On IOS 58 it found one site. On another IOS, a matching data word would
   be patched. The patch is put back afterwards, but it could still corrupt
   IOS during the install. REVIEW.md already names this as an open point.
   The fix: pin the site to known IOS versions (check `IOS_GetVersion()`
   and the revision, or hash the routine around the site), and refuse
   anything else.
2. **Low: `get_string` cuts long strings without saying so** (`release.c`).
   A tag or URL longer than its buffer is cut short. The allowlist and the
   signature still protect the install, but a cut URL fails in a confusing
   way. Fix: return false when the string does not fit.
3. **Low: the allowlist takes any `*.githubusercontent.com`**, which
   includes `raw.` and user-content hosts that anyone can serve files from.
   The signature makes this harmless for the WAD. Narrowing the list to
   `objects.` and `release-assets.` would be stricter. This is optional.
4. **Low (maintenance): pinned roots in `certs.h`.** If GitHub changes its
   CA chain, updates stop. They fail closed, so this is safe but quiet.
   `tools/check_certs_live.py` exists. Run it before each release.
5. **Info: a power cut during `ES_AddTitleFinish`** is a known risk of any
   channel self-update, and Priiloader is the recovery path. Do not test it
   on purpose.

## 4. PR 16: readability and AGENTS.md

- **Code quality: good.** The code is written cleanly, not hacked together.
  The functions are small, the comments explain why, and the pure parts
  (`url.c`, `release.c`, `verify.c`, `sigscan.c`) have host tests.
  `wad.c` and `update.c` read clearly and handle errors in one place.
- **LF line endings: pass.** No CRLF in any changed or added file,
  vendored mbedTLS included.
- **Workstation paths: fail.** See the table in section 1.
- **One version bump per push: not followed.** All 23 commits leave the
  version at 1.15.15. `merge-pr16` shows 1.15.16 only because of its base.
  Nothing was pushed, so the fix is one bump in the commit that lands PR 16
  on develop. PR 16 is a headline feature, so it fits a **minor** release:
  1.16.0, TMD version 2560 (`1<<11|16<<5|0`, computed). Develop is at
  1.15.20, which is 2548.
- quatric's four commits must keep quatric as the author, as the
  release-after-pr-work note asks. A merge (not a squash) of
  `pr16-signed-updates` keeps that. If you squash to remove the paths,
  squash only your own fix commits, not quatric's.

## 5. Release pipeline (only on `release-signing`)

Files: `.github/workflows/release.yml` (new), `tools/release_sign.py`,
`tests/test_release_sign.py`, `docs/releasing.md`, a `--tag` mode in
`tests/release_version.py`, and changes to comments and docs.

The design is good:

- CI builds only what needs no key: both DOLs, the ELF and the banner. It
  publishes them as a **draft** with `SHA256SUMS`, and checks that the tag
  is on `master` and matches `config.h` and the Makefile.
- `release_sign.py` runs on the owner's PC. It:
  - checks every hash against the CI `SHA256SUMS`;
  - packs both WADs from a `git archive` of the tag;
  - checks each WAD's ticket and TMD title ID, TMD version and decrypted
    main content against CI's DOL;
  - checks that the key matches `config.h`'s `UPDATE_PUBLIC_KEY`;
  - signs each WAD and verifies the signature, and also checks that the
    signature fails on a changed WAD;
  - uploads the WADs and signatures, re-reads the uploaded `SHA256SUMS`, and
    publishes only with `--publish`.
- Neither the Wii common key nor the signing key ever reaches CI. Actions
  are pinned to commit SHAs. Permissions are `contents: read` by default,
  with `contents: write` only for the draft job. The workflow sets
  `persist-credentials: false`. The tag reaches shell steps only through
  `env` and is checked twice.

### Findings

1. **Must fix: `docs/releasing.md` names the signing key's folder and the
   Windows user name** (a path in the owner's home folder). Use a
   placeholder such as `<a folder outside every repo>/hbc-update.pem`.
2. **Must fix: the private key is stored unencrypted.** Make `wadsign.py
   keygen` write an encrypted PEM (`BestAvailableEncryption`, with the
   passphrase read through `getpass`). Make `wadsign.load` and
   `release_sign.py` prompt for the passphrase. Keep one offline backup, as
   the doc says.
3. **Must fix (merge): `release.yml` uses the old test paths:**
   `tests/release_version.py`, `tests/stub_layout.sh`,
   `tests/host_bounds.sh` and `unittest discover -s tests`. On develop
   these are `tests/host/...`, and discovery runs with `-s tests/host`, as
   `ci.yml` does. As written, the workflow fails on its first step that
   uses a moved file. `tests/test_release_sign.py` must move to
   `tests/host/`.
4. **Should fix: the signer trusts CI's DOL.** The owner signs whatever
   DOL CI built, after checking it against CI's own hashes. A compromised
   workflow or devkitPro image would get its DOL signed. The image is
   pinned by tag (`devkitpro/devkitppc:20260503`), not by digest. Two ways
   to reduce this:
   - pin the image by digest;
   - in `release_sign.py`, build the DOL locally at the tag and compare it
     with CI's DOL, or at least compare the tag's commit SHA on GitHub
     with the local tag (`git rev-parse vX.Y.Z^{commit}` against the
     release's target).

   The packing step already uses the local tag's tree.
5. **Low: `tests/release_version.py --tag` uses `assert`**, which `python
   -O` removes. Use an explicit exit code.
6. **Note: the TMD packing range.** `tmd_version` allows a minor number up
   to 63 and a patch number up to 31, which matches the packing. AGENTS.md
   only mentions the patch limit of 31.

LF line endings: pass. Workstation paths: fail (finding 1). Version: these
commits do not bump it. The release that ships the pipeline does the bump.

## 6. Verdicts

### `merge-pr16`: do not merge. Delete it after PR 16 lands.

It is PR 16 merged into the old, pre-reorg develop (1.15.16). Its only
content of its own is an empty, clean merge. Merging it would bring in that
stale merge as well. Merge `pr16-signed-updates` onto the current develop
instead.

### `pr16-signed-updates`: merge after the named fixes

Fixes before the merge commit is pushed:

1. Solve the two conflicts: move the PR 16 REVIEW.md notes into
   `docs/review.md` or `docs/history/`, and keep both the USBGUARD and the
   WIIUPDATE lines in the Makefile.
2. Move the new tests into `tests/host|dolphin|wii|apps|lib`, as listed in
   section 2. Fix their paths through `tests/lib/testenv`. Regenerate
   `tests/README.md`.
3. Remove the workstation paths from `tests/wii_wiiupdate.py` and
   `tests/wii_sigscan_probe.py` (use `wii_paths.py`, or `REPO`, the
   interpreter that runs the test, and a configurable restore folder), and
   from the PR 16 notes.
4. Make `tools/wadsign.py`, `gen_certs.py` and `check_certs_live.py`
   take `--help`, or move the one-off scripts to `tools/research`. Add
   `sdk/wiiupdate` to `sdk/README.md`.
5. Make `wadsign.py keygen` and `load` use an encrypted key (release
   finding 2). This belongs with PR 16, because `wadsign.py` comes from it.
6. Bump the version to 1.16.0 in both `config.h` and
   `channel/title/Makefile` in the commit that lands PR 16 on develop, or
   to 1.15.21 if the release is cut later.
7. Recommended, not blocking: tie the sigscan to the IOS version (finding
   1) and make `get_string` refuse on overflow (finding 2).

Tests after the merge:

- Host: the full `unittest discover -s tests/host`, including
  `test_workstation_paths`, `test_tests_index`, `test_line_endings`,
  `test_memory_layout` (mbedTLS makes the binary bigger), and the moved
  `test_wiiupdate` and `test_wii_wiiupdate_install`.
- A clean build of OHBC and LULZ with `-Werror`. Check that the GX FIFO is
  still in MEM1 with the bigger `.bss` (see the earlier GX FIFO overrun).
- Dolphin: smoke, meta, options edges, transfer progress, and
  `tests/dolphin/dolphin_wiiupdate_install.py`.
- **Attended Wii (dev Wii):**
  1. Rerun `tests/wii/wii_wiiupdate.py --install` from the merged tree. It
     writes OHBC and restores it afterwards. Confirm that it now exits 0.
  2. Run the read-only `wii_wiiupdate.py` (network, TLS, redirects, parse).
  3. Do an end-to-end update from the channel's UI against a real signed
     release (see below).
  4. Use HBC normally afterwards (Mii faces, Message Board play log), to
     show that the shared MEM2_PROT lock did not break the NAND permission
     patch.

### `release-signing`: merge after the named fixes, on top of PR 16

Rebuild it on develop after PR 16 lands, so that it takes PR 16 from
`pr16-signed-updates`, with `e8a4513` and `9309fef`, rather than its own
older copy. In practice, cherry-pick or rebase `374f1cc`, `9076ca5` and
`1674255` onto the new develop.

Fixes:

1. Replace every home-folder path in `docs/releasing.md` with a
   placeholder.
2. Point `release.yml` at the `tests/host/...` paths and use `-s tests/host`.
   Move `tests/test_release_sign.py` to `tests/host/`.
3. Use the encrypted key in `release_sign.py`, with a passphrase prompt.
4. Pin the devkitPro image by digest, and compare the tag's commit on
   GitHub with the local tag before signing. Recommended: compare CI's DOL
   with a local build.
5. Replace the `assert` in `release_version.py --tag`.

Tests:

- Host: `tests/host/test_release_sign.py` and the full host suite.
- `release_sign.py vX.Y.Z --from-dir DIR --dry-run` with a throwaway key,
  following the recipe in `docs/releasing.md`.
- The first real run: push a release-candidate tag, let CI draft it, run
  `release_sign.py` without `--publish`, and inspect the draft. Then
  `--publish`.
- **Attended Wii:** install the version before the release from a WAD. Let
  the channel find the published release, download it, install it and
  restart. Check the new version in HBC and in the Wii Menu. Do this for
  OHBC on the dev Wii, and for LULZ if LULZ is shipped. Only the first real
  signed release can show this, so plan it as the release's acceptance
  test.

## Method

All of the following was read-only:

- `git merge-tree --write-tree` for each branch against develop;
- `git log -p develop..<branch>`, searched with a Python script for the
  patterns in section 1 (mbedTLS left out);
- the same path regex as `test_workstation_paths.py`, and a CRLF check,
  over every file each merged tree changes;
- `git check-ignore` on the local key files;
- the public key parsed with `cryptography`;
- version numbers computed with Python;
- bench results read from the bench queue's run folders.

Nothing was sent to the Wii bench. No branch was changed.
