"""tools/release_sign.py, the parts that do not need gh: the SHA256SUMS check,
the WAD's title ID and version check, the .sig names against what HBC asks
for (checked with HBC's own release.c, built on the host), and the refusal of
a key inside a git checkout. Keys here are throwaway, made in the test."""

import hashlib
import pathlib
import struct
import sys
import tempfile
import unittest

root = pathlib.Path(__file__).resolve().parents[1]
sys.path.insert(0, str(root / "tools"))
sys.path.insert(0, str(root / "tests"))
import release_sign as rs  # noqa: E402

try:
    import wadsign  # noqa: E402
    from cryptography.hazmat.primitives.asymmetric import ec  # noqa: E402
except ImportError:  # pragma: no cover
    wadsign = None


def pad(b):
    return b + bytes(-len(b) % 64)


def make_wad(title="OHBC", version=(1, 15, 16), tik_title=None, tmd_ver=None):
    tid = rs.title_id(title)
    tik = bytearray(0x2a4)
    tik[0:4] = struct.pack(">I", 0x10001)
    struct.pack_into(">Q", tik, 0x1dc, rs.title_id(tik_title or title))
    tmd = bytearray(0x1e4)
    tmd[0:4] = struct.pack(">I", 0x10001)
    struct.pack_into(">Q", tmd, 0x18c, tid)
    struct.pack_into(">H", tmd, 0x1dc, rs.tmd_version(version) if tmd_ver is None else tmd_ver)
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
            "hbc-1.15.0.dol", "hbc-1.15.0.elf",
            "hbc-reborn-1.15.0-OHBC.wad", "hbc-reborn-1.15.0-LULZ.wad",
            "hbc-reborn-1.15.0-OHBC.wad.sig", "hbc-reborn-1.15.0-LULZ.wad.sig", "SHA256SUMS"])
        self.assertNotIn("hbc-reborn-1.15.0-OHBC.wad.sig", rs.ci_asset_names(v))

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

    def build(self, folder, v=(1, 15, 16)):
        files = {"hbc-1.15.16.dol": b"dol", "hbc-1.15.16.elf": b"elf"}
        for n, t in zip(rs.wad_names(v), rs.TITLES):
            files[n] = make_wad(t, v)
        for n, d in files.items():
            (folder / n).write_bytes(d)
        (folder / "SHA256SUMS").write_text("".join(
            "%s  %s\n" % (hashlib.sha256(d).hexdigest(), n) for n, d in files.items()))

    def test_check_dir(self):
        with tempfile.TemporaryDirectory() as tmp:
            folder = pathlib.Path(tmp)
            self.build(folder)
            rs.check_dir(folder, (1, 15, 16))
            with self.assertRaisesRegex(rs.Refusal, "missing"):
                rs.check_dir(folder, (1, 15, 17))
            (folder / "hbc-1.15.16.dol").write_bytes(b"changed")
            with self.assertRaisesRegex(rs.Refusal, "SHA-256"):
                rs.check_dir(folder, (1, 15, 16))
            (folder / "hbc-1.15.16.elf").unlink()
            with self.assertRaisesRegex(rs.Refusal, "missing"):
                rs.check_dir(folder, (1, 15, 16))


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


if __name__ == "__main__":
    unittest.main()
