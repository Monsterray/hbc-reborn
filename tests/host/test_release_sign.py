"""tools/release_sign.py, the parts that do not need gh: the SHA256SUMS check,
the WAD's title ID and version check, the .sig names against what HBC asks
for (checked with HBC's own release.c, built on the host), and the refusal of
a key inside a git checkout. Keys here are throwaway, made in the test.

Packing a real WAD needs the Wii common key, which no test uses: the pack and
check path runs with a stand-in packer that writes a synthetic WAD, and the
real packing is checked by hand (docs/releasing.md, "Dry run on this PC")."""

import argparse
import hashlib
import os
import pathlib
import struct
import sys
import tempfile
import unittest

root = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(root / "tests" / "lib"))
import testenv  # noqa: E402,F401  tools/ and every test layer on sys.path
import release_sign as rs  # noqa: E402

try:
    import wadsign  # noqa: E402
    from cryptography.hazmat.primitives.asymmetric import ec  # noqa: E402
except ImportError:  # pragma: no cover
    wadsign = None


def pad(b):
    return b + bytes(-len(b) % 64)


def make_wad(title="OHBC", version=(1, 15, 16), tik_title=None, tmd_ver=None, main=None):
    """main: the bytes of content 1, whose size and SHA-1 go into the TMD records."""
    tid = rs.title_id(title)
    tik = bytearray(0x2a4)
    tik[0:4] = struct.pack(">I", 0x10001)
    struct.pack_into(">Q", tik, 0x1dc, rs.title_id(tik_title or title))
    tmd = bytearray(0x1e4 + (0x24 if main is not None else 0))
    tmd[0:4] = struct.pack(">I", 0x10001)
    struct.pack_into(">Q", tmd, 0x18c, tid)
    struct.pack_into(">H", tmd, 0x1dc, rs.tmd_version(version) if tmd_ver is None else tmd_ver)
    if main is not None:
        struct.pack_into('>H', tmd, 0x1de, 1)
        struct.pack_into('>IHHQ', tmd, 0x1e4, 1, 1, 1, len(main))
        tmd[0x1e4 + 16:0x1e4 + 36] = hashlib.sha1(main).digest()
    certs = bytes(0xa00)
    head = struct.pack(">I4sIIIIII", 0x20, b"Is\0\0", len(certs), 0, len(tik), len(tmd), 0x100, 0)
    return pad(head) + pad(certs) + pad(bytes(tik)) + pad(bytes(tmd)) + pad(bytes(0x100))


class NamesTest(unittest.TestCase):
    def test_tag(self):
        self.assertEqual(rs.parse_tag("v1.15.16"), (1, 15, 16))
        for bad in ("1.15.16", "v1.15", "v1.15.16-rc1", "v01.2.3", "latest", "v1.2.3\n"):
            with self.assertRaises(rs.Refusal, msg=bad):
                rs.parse_tag(bad)

    def test_names_as_in_past_releases(self):
        v = (1, 15, 0)
        self.assertEqual(rs.release_asset_names(v), [
            "hbc-1.15.0.elf", "hbc-1.15.0.dol", "hbc-1.15.0-LULZ.dol", "hbc-1.15.0.imet",
            "hbc-reborn-1.15.0-OHBC.wad", "hbc-reborn-1.15.0-LULZ.wad",
            "hbc-reborn-1.15.0-OHBC.wad.sig", "hbc-reborn-1.15.0-LULZ.wad.sig", "SHA256SUMS"])
        self.assertEqual(rs.ci_asset_names(v), [
            "hbc-1.15.0.elf", "hbc-1.15.0.dol", "hbc-1.15.0-LULZ.dol", "hbc-1.15.0.imet", "SHA256SUMS"])
        # CI has no Wii key: it can not have made a WAD, and signs nothing.
        for n in rs.ci_asset_names(v):
            assert not n.endswith((".wad", ".sig")), n

    def test_tmd_version_packing(self):
        self.assertEqual(rs.tmd_version((1, 15, 15)), 1 << 11 | 15 << 5 | 15)
        self.assertEqual(rs.tmd_version((1, 8, 0)), 0x900)
        with self.assertRaises(rs.Refusal):
            rs.tmd_version((1, 15, 32))

    def test_hbc_matcher_takes_these_names(self):
        # HBC's own matcher (sdk/wiiupdate/release.c) on a release named as
        # release_sign.py and the workflow name it: the WAD ending -OHBC.wad
        # (-LULZ.wad), and WADNAME.sig beside it. Without the sig, no offer.
        import test_wiiupdate as tw
        probe = tw.WiiUpdateReleaseTest("run_parser")
        v = (1, 15, 16)
        reply = [tw.release("v1.15.16", rs.release_asset_names(v))]
        for title in rs.TITLES:
            r, tag, url, sig_url, _, _ = probe.run_parser(reply, "-%s.wad" % title)
            self.assertEqual((r, tag), (0, "v1.15.16"))
            self.assertTrue(url.endswith("hbc-reborn-1.15.16-%s.wad" % title), url)
            self.assertEqual(sig_url, url + ".sig")
        before = [tw.release("v1.15.16", rs.ci_asset_names(v))]
        self.assertEqual(probe.run_parser(before, "-OHBC.wad")[0], -1)
        # A draft is never offered, whatever it carries.
        draft = [tw.release("v1.15.16", rs.release_asset_names(v), draft=True)]
        self.assertEqual(probe.run_parser(draft, "-OHBC.wad")[0], -1)

    def test_hbc_matcher_ignores_the_extra_assets(self):
        # Beside the WADs and .sigs the release holds the ELF, both DOLs, the
        # banner and SHA256SUMS. Whatever order GitHub lists them in, they
        # must not be taken for a WAD, a signature or a different title.
        import test_wiiupdate as tw
        probe = tw.WiiUpdateReleaseTest("run_parser")
        v = (1, 15, 16)
        names = rs.release_asset_names(v)
        for order in (names, names[::-1], sorted(names)):
            for title in rs.TITLES:
                r, tag, url, sig_url, _, _ = probe.run_parser(
                    [tw.release("v1.15.16", order)], "-%s.wad" % title)
                self.assertEqual((r, tag), (0, "v1.15.16"), order)
                self.assertTrue(url.endswith("hbc-reborn-1.15.16-%s.wad" % title), url)
                self.assertEqual(sig_url, url + ".sig")
        # Extras alone, or a WAD of the other title only, offer nothing.
        extras = [n for n in names if not n.endswith((".wad", ".sig"))]
        self.assertEqual(probe.run_parser([tw.release("v1.15.16", extras)], "-OHBC.wad")[0], -1)
        lulz = extras + ["hbc-reborn-1.15.16-LULZ.wad", "hbc-reborn-1.15.16-LULZ.wad.sig"]
        self.assertEqual(probe.run_parser([tw.release("v1.15.16", lulz)], "-OHBC.wad")[0], -1)
        # A newer release with extras only is skipped for an older full one.
        both = [tw.release("v1.15.16", extras), tw.release("v1.15.15", names)]
        self.assertEqual(probe.run_parser(both, "-OHBC.wad")[:2], (0, "v1.15.15"))


class HashTest(unittest.TestCase):
    def test_sums(self):
        a, b = b"first", b"second"
        text = "%s  one.wad\n%s *two.wad\n" % (hashlib.sha256(a).hexdigest(), hashlib.sha256(b).hexdigest())
        sums = rs.parse_sums(text)
        rs.check_hashes(sums, {"one.wad": a, "two.wad": b}, ["one.wad", "two.wad"])
        with self.assertRaisesRegex(rs.Refusal, "SHA-256"):
            rs.check_hashes(sums, {"one.wad": a + b"x"}, [])
        with self.assertRaisesRegex(rs.Refusal, "does not list"):
            rs.check_hashes(sums, {}, ["hbc-1.0.0.dol"])
        with self.assertRaisesRegex(rs.Refusal, "does not list"):
            rs.check_hashes(sums, {"three.wad": a}, [])
        with self.assertRaises(rs.Refusal):
            rs.parse_sums("not a sum line\n")


class CheckDirTest(unittest.TestCase):
    """What CI runs on the built files (release_sign.py TAG --check-dir)."""

    def build(self, folder):
        files = {"hbc-1.15.16.elf": b"elf", "hbc-1.15.16.dol": b"dol ohbc",
                 "hbc-1.15.16-LULZ.dol": b"dol lulz", "hbc-1.15.16.imet": b"imet"}
        for n, d in files.items():
            (folder / n).write_bytes(d)
        self.sums(folder, files)
        return files

    def sums(self, folder, files):
        (folder / "SHA256SUMS").write_text("".join(
            "%s  %s\n" % (hashlib.sha256(d).hexdigest(), n) for n, d in files.items()))

    def test_check_dir(self):
        with tempfile.TemporaryDirectory() as tmp:
            folder = pathlib.Path(tmp)
            files = self.build(folder)
            rs.check_dir(folder, (1, 15, 16))
            with self.assertRaisesRegex(rs.Refusal, "missing"):
                rs.check_dir(folder, (1, 15, 17))
            (folder / "hbc-1.15.16.dol").write_bytes(b"changed")
            with self.assertRaisesRegex(rs.Refusal, "SHA-256"):
                rs.check_dir(folder, (1, 15, 16))
            # Two identical DOLs: the title ID was not rebuilt.
            same = files["hbc-1.15.16.dol"]
            (folder / "hbc-1.15.16.dol").write_bytes(same)
            (folder / "hbc-1.15.16-LULZ.dol").write_bytes(same)
            files["hbc-1.15.16-LULZ.dol"] = same
            self.sums(folder, files)
            with self.assertRaisesRegex(rs.Refusal, "identical"):
                rs.check_dir(folder, (1, 15, 16))
            (folder / "hbc-1.15.16.elf").unlink()
            with self.assertRaisesRegex(rs.Refusal, "missing"):
                rs.check_dir(folder, (1, 15, 16))

    def test_check_dir_refuses_a_wad_or_sig(self):
        with tempfile.TemporaryDirectory() as tmp:
            folder = pathlib.Path(tmp)
            self.build(folder)
            (folder / "hbc-reborn-1.15.16-OHBC.wad").write_bytes(b"w")
            with self.assertRaisesRegex(rs.Refusal, "must not hold"):
                rs.check_dir(folder, (1, 15, 16))


class SumsTest(unittest.TestCase):
    def test_merge_adds_wads_and_drops_old_ones(self):
        v = (1, 15, 16)
        ci = rs.ci_asset_names(v)[:-1]
        old = {n: hashlib.sha256(n.encode()).hexdigest() for n in ci}
        old["hbc-reborn-1.15.16-OHBC.wad"] = "0" * 64  # left by an earlier run
        names = rs.wad_names(v) + [rs.sig_name(n) for n in rs.wad_names(v)]
        text = rs.merged_sums(old, {n: n.encode() for n in names}, ci)
        sums = rs.parse_sums(text)
        rs.check_sums_complete(sums, v)
        self.assertEqual(text.count("hbc-reborn-1.15.16-OHBC.wad\n"), 1)
        self.assertEqual(sums["hbc-reborn-1.15.16-OHBC.wad"],
                         hashlib.sha256(b"hbc-reborn-1.15.16-OHBC.wad").hexdigest())
        del sums["hbc-reborn-1.15.16-LULZ.wad.sig"]
        with self.assertRaisesRegex(rs.Refusal, "does not list"):
            rs.check_sums_complete(sums, v)


class PackTest(unittest.TestCase):
    """The pack-and-check path with a stand-in packer (the real one needs the
    Wii common key, which no test uses)."""
    v = (1, 15, 16)

    def inputs(self):
        return {"hbc-1.15.16.dol": b"OHBC dol", "hbc-1.15.16-LULZ.dol": b"LULZ dol",
                "hbc-1.15.16.imet": b"imet"}

    @staticmethod
    def good(tree, title, version, dol, imet, out):
        pathlib.Path(out).write_bytes(make_wad(title, version, main=dol))

    def test_packs_each_wad_from_its_own_dol(self):
        seen = []

        def packer(tree, title, version, dol, imet, out):
            seen.append((title, dol, imet))
            self.good(tree, title, version, dol, imet, out)
        with tempfile.TemporaryDirectory() as tmp:
            wads = rs.pack_and_check(tmp, self.v, self.inputs(), tmp, packer)
        self.assertEqual(seen, [("OHBC", b"OHBC dol", b"imet"), ("LULZ", b"LULZ dol", b"imet")])
        self.assertEqual(list(wads), rs.wad_names(self.v))

    def refused(self, packer, pattern):
        with tempfile.TemporaryDirectory() as tmp:
            with self.assertRaisesRegex(rs.Refusal, pattern):
                rs.pack_and_check(tmp, self.v, self.inputs(), tmp, packer)

    def test_wrong_main_content(self):
        def packer(tree, title, version, dol, imet, out):
            pathlib.Path(out).write_bytes(make_wad(title, version, main=dol + b"x"))
        self.refused(packer, "main content")

    def test_wrong_title_or_version(self):
        def swapped(tree, title, version, dol, imet, out):
            pathlib.Path(out).write_bytes(make_wad("LULZ", version, main=dol))
        self.refused(swapped, "title ID")

        def old(tree, title, version, dol, imet, out):
            pathlib.Path(out).write_bytes(make_wad(title, (1, 15, 15), main=dol))
        self.refused(old, "version")

    def test_no_content_record(self):
        def packer(tree, title, version, dol, imet, out):
            pathlib.Path(out).write_bytes(make_wad(title, version))
        self.refused(packer, "no content 1")

    def test_load_inputs_checks_the_sums(self):
        with tempfile.TemporaryDirectory() as tmp:
            folder = pathlib.Path(tmp)
            files = dict(self.inputs(), **{"hbc-1.15.16.elf": b"elf"})
            for n, d in files.items():
                (folder / n).write_bytes(d)
            (folder / "SHA256SUMS").write_text("".join(
                "%s  %s\n" % (hashlib.sha256(d).hexdigest(), n) for n, d in files.items()))
            source = {n: folder / n for n in rs.ci_asset_names(self.v)}
            inputs, _ = rs.load_inputs(source, self.v)
            self.assertEqual(inputs, self.inputs())
            (folder / "hbc-1.15.16.imet").write_bytes(b"other")
            with self.assertRaisesRegex(rs.Refusal, "SHA-256"):
                rs.load_inputs(source, self.v)

    def test_common_key_location_follows_wii_keys_dir(self):
        with tempfile.TemporaryDirectory() as tmp:
            old = os.environ.get("WII_KEYS_DIR")
            os.environ["WII_KEYS_DIR"] = tmp
            try:
                self.assertEqual(rs.common_key_path(), pathlib.Path(tmp, "common-key"))
                with self.assertRaisesRegex(rs.Refusal, "common key"):
                    rs.check_common_key_present()
                pathlib.Path(tmp, "common-key").write_bytes(bytes(15))  # not a key
                with self.assertRaisesRegex(rs.Refusal, "common key"):
                    rs.check_common_key_present()
                pathlib.Path(tmp, "common-key").write_bytes(bytes(16))  # a stand-in
                rs.check_common_key_present()
            finally:
                if old is None:
                    del os.environ["WII_KEYS_DIR"]
                else:
                    os.environ["WII_KEYS_DIR"] = old


class WadTest(unittest.TestCase):
    def test_good(self):
        rs.check_wad(make_wad("OHBC"), "OHBC", (1, 15, 16))
        rs.check_wad(make_wad("LULZ"), "LULZ", (1, 15, 16))

    def test_wrong_things(self):
        with self.assertRaisesRegex(rs.Refusal, "title ID"):
            rs.check_wad(make_wad("LULZ"), "OHBC", (1, 15, 16))
        with self.assertRaisesRegex(rs.Refusal, "title ID"):
            rs.check_wad(make_wad("OHBC", tik_title="LULZ"), "OHBC", (1, 15, 16))
        with self.assertRaisesRegex(rs.Refusal, "version"):
            rs.check_wad(make_wad("OHBC", version=(1, 15, 15)), "OHBC", (1, 15, 16))
        with self.assertRaisesRegex(rs.Refusal, "version"):
            rs.check_wad(make_wad("OHBC", tmd_ver=0), "OHBC", (1, 15, 16))
        with self.assertRaises(rs.Refusal):
            rs.check_wad(b"\0" * 64, "OHBC", (1, 15, 16))
        with self.assertRaises(rs.Refusal):
            rs.check_wad(make_wad()[:0x200], "OHBC", (1, 15, 16))
        with self.assertRaises(rs.Refusal):
            rs.check_wad(b"", "OHBC", (1, 15, 16))


@unittest.skipUnless(wadsign, "needs cryptography")
class SignTest(unittest.TestCase):
    def test_sign_names_and_verify(self):
        key = ec.generate_private_key(ec.SECP256R1())
        wads = {n: make_wad(t) for n, t in zip(rs.wad_names((1, 15, 16)), rs.TITLES)}
        with tempfile.TemporaryDirectory() as tmp:
            out = rs.sign_wads(key, wads, tmp)
            for name, data in wads.items():
                path = out[name]
                self.assertEqual(path.name, name + ".sig")
                sig = path.read_bytes()
                self.assertEqual(len(sig), 64)
                self.assertTrue(wadsign.verify(key.public_key(), sig, data))
                self.assertFalse(wadsign.verify(key.public_key(), sig, data + b"x"))
                other = ec.generate_private_key(ec.SECP256R1()).public_key()
                self.assertFalse(wadsign.verify(other, sig, data))

    def test_config_key_is_read(self):
        key = ec.generate_private_key(ec.SECP256R1())
        text = "#define A 1\n" + wadsign.c_initializer(wadsign.public_point(key)) + "\n#define B 2\n"
        self.assertEqual(rs.config_public_key(text), wadsign.public_point(key))
        real = (root / "channel/channelapp/config.h").read_text()
        self.assertEqual(len(rs.config_public_key(real)), 65)

    def test_key_inside_a_checkout_is_refused(self):
        with tempfile.TemporaryDirectory() as tmp:
            repo = pathlib.Path(tmp, "checkout")
            (repo / ".git").mkdir(parents=True)
            inside = repo / "sub" / "k.pem"
            inside.parent.mkdir()
            inside.write_text("x")
            with self.assertRaisesRegex(rs.Refusal, "git checkout"):
                rs.check_key_path(inside)
            # A worktree has a .git file, not a folder.
            wt = pathlib.Path(tmp, "worktree")
            wt.mkdir()
            (wt / ".git").write_text("gitdir: elsewhere")
            (wt / "k.pem").write_text("x")
            with self.assertRaisesRegex(rs.Refusal, "git checkout"):
                rs.check_key_path(wt / "k.pem")
            outside = pathlib.Path(tmp, "safe", "k.pem")
            outside.parent.mkdir()
            outside.write_text("x")
            rs.check_key_path(outside)
            with self.assertRaisesRegex(rs.Refusal, "no key file"):
                rs.check_key_path(outside.with_name("none.pem"))


class RefusalsTest(unittest.TestCase):
    def args(self, **kw):
        d = dict(tag="v1.15.16", check_dir=None, from_dir=None, tree=None, key=None,
                 dry_run=False, publish=False, repo="x/y")
        d.update(kw)
        return argparse.Namespace(**d)

    def test_publish_with_dry_run(self):
        with self.assertRaisesRegex(rs.Refusal, "do not go together"):
            rs.run(self.args(publish=True, dry_run=True, key="k"))

    def test_from_dir_needs_dry_run(self):
        with self.assertRaisesRegex(rs.Refusal, "dry run only"):
            rs.run(self.args(from_dir="d", key="k"))
        with self.assertRaisesRegex(rs.Refusal, "dry run only"):
            rs.run(self.args(from_dir="d", key="k", publish=True))

    def test_key_in_checkout_is_refused_by_run(self):
        # Any file in this very checkout.
        with self.assertRaisesRegex(rs.Refusal, "git checkout"):
            rs.run(self.args(key=str(root / "README.md"), dry_run=True))

    def test_no_wii_key_in_ci(self):
        wf = (root / ".github/workflows/release.yml").read_text()
        for word in ("WII_COMMON_KEY", "common-key", "WII_KEYS_DIR", "secrets.", "channel_retail.wad"):
            self.assertNotIn(word, wf)


if __name__ == "__main__":
    unittest.main()
