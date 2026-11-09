"""Build sdk/wiiupdate's release.c on the host and check what it picks from a
GitHub /releases reply: the highest-numbered release that is neither a draft
nor a prerelease and has a WAD for the channel's title and a detached
signature beside it, with its notes unescaped, and its version comparison.
Also builds verify.c with the vendored mbedTLS and checks that only a good
signature by the right key is taken (needs `cryptography`, like
tools/wadsign.py)."""

import json
import os
import pathlib
import shutil
import subprocess
import tempfile
import sys
import unittest

root = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(root / "tests" / "lib"))
import testenv  # noqa: E402,F401  tools/ and every test layer on sys.path
CC = os.environ.get("CC") or shutil.which("clang") or shutil.which("gcc") or shutil.which("cc")


def asset(name, size=None):
    a = {"name": name, "uploader": {"name": "not-an-asset-OHBC.wad"},
         "browser_download_url": "https://github.com/o/r/releases/download/x/" + name}
    if size is not None:
        a["size"] = size
    return a


def with_sigs(*names):
    # A WAD's detached signature is the asset of the same name plus ".sig".
    return [n for name in names for n in (name, name + ".sig") if name.endswith(".wad")] + \
           [n for n in names if not n.endswith(".wad")]


def release(tag, assets, body="", draft=False, prerelease=False):
    # "name" and "body" ahead of "assets", as GitHub sends them, so the walk
    # must tell the release's own keys from its assets'.
    return {"tag_name": tag, "name": "HBC " + tag, "draft": draft, "prerelease": prerelease,
            "body": body, "assets": [asset(a) for a in assets]}


REPLY = [
    release("latest", with_sigs("hbc-latest-OHBC.wad")),
    release("v1.14.0", with_sigs("hbc-1.14.0-OHBC.wad"), draft=True),
    release("v1.13.0-rc1", with_sigs("hbc-1.13.0-rc1-OHBC.wad"), prerelease=True),
    # Newest, but its WAD has no signature beside it: not one to install.
    release("v1.13.5", ["hbc-1.13.5-OHBC.wad"]),
    release("v1.12.20", with_sigs("hbc-1.12.20-LULZ.wad", "hbc-1.12.20.zip")),
    release("v1.12.11", with_sigs("hbc-1.12.11.zip", "hbc-1.12.11-OHBC.wad"),
            body="Fixes:\r\n- \"quoted\" \\ and café \U0001F600"),
    release("v1.12.9", with_sigs("hbc-1.12.9-OHBC.wad")),
]


@unittest.skipUnless(CC, "no C compiler")
class WiiUpdateReleaseTest(unittest.TestCase):
    def run_parser(self, reply, suffix, *versions):
        with tempfile.TemporaryDirectory() as tmp:
            exe = pathlib.Path(tmp, "wiiupdate_test.exe" if os.name == "nt" else "wiiupdate_test")
            path = pathlib.Path(tmp, "reply.json")
            path.write_bytes((reply if isinstance(reply, str) else json.dumps(reply, indent=1)).encode())
            subprocess.run([CC, "-O2", "-Wall", "-Werror", "-D_CRT_SECURE_NO_WARNINGS",
                            "-I", str(root / "tests/host/wiiupdate_host/include"),
                            "-I", str(root / "sdk/wiiupdate"),
                            str(root / "tests/host/wiiupdate_host/test.c"),
                            str(root / "sdk/wiiupdate/release.c"), "-o", str(exe)],
                           check=True, env=dict(os.environ, TMP=tmp, TEMP=tmp, TMPDIR=tmp))
            out = subprocess.run([str(exe), str(path), suffix, *versions], check=True,
                                 capture_output=True).stdout.decode("utf-8").replace("\r\n", "\n")  # Windows text mode
        result, tag, url, sig_url, size, rest = out.split("\n", 5)
        self.size = int(size[5:])
        notes, _, cmps = rest.partition("\ncmp ") if "\ncmp " in rest else (rest.rstrip("\n"), "", "")
        return (int(result.split("=")[1]), tag[4:], url[4:], sig_url[8:], notes[6:],
                [int(line.split()[-1]) for line in ("cmp " + cmps).splitlines() if cmps])

    def test_newest_release_with_a_wad(self):
        result, tag, url, sig_url, notes, _ = self.run_parser(REPLY, "-OHBC.wad")
        self.assertEqual(result, 0)
        self.assertEqual(tag, "v1.12.11")
        self.assertEqual(url, "https://github.com/o/r/releases/download/x/hbc-1.12.11-OHBC.wad")
        self.assertEqual(sig_url, url + ".sig")
        # CRs dropped, escapes undone, characters outside the BMP become "?".
        self.assertEqual(notes, "Fixes:\n- \"quoted\" \\ and café ?")

    def test_other_title(self):
        result, tag, url, _, _, _ = self.run_parser(REPLY, "-LULZ.wad")
        self.assertEqual((result, tag), (0, "v1.12.20"))
        self.assertTrue(url.endswith("hbc-1.12.20-LULZ.wad"))

    def test_no_wad(self):
        result, tag, _, _, _, _ = self.run_parser(REPLY, "-XXXX.wad")
        self.assertEqual((result, tag), (-1, ""))
        result, _, _, _, _, _ = self.run_parser({"message": "API rate limit exceeded"}, "-OHBC.wad")
        self.assertEqual(result, -1)

    def test_compare_versions(self):
        *_, cmps = self.run_parser([], "-OHBC.wad",
                                   "v1.12.11", "1.12.10", "v1.12.1", "1.12.10", "v1.10", "1.9.2",
                                   "1.12", "1.12.0", "v1.13.0-beta", "1.13.0")
        self.assertEqual(cmps, [1, -1, 1, 0, 0])

    def test_members_missing(self):
        # A release with no "body", no "name", or an asset with no URL, is read, not crashed on.
        r, tag, *_ = self.run_parser('[{"tag_name": "v1.0.0", "assets": []}]', "-OHBC.wad")
        self.assertEqual(r, -1)
        r, *_ = self.run_parser('[{"assets": [{"name": "a-OHBC.wad"}]}, {"tag_name": "v1.0.0", '
                                '"assets": [{"name": "a-OHBC.wad"}]}]', "-OHBC.wad")
        self.assertEqual(r, -1)
        r, tag, *_ = self.run_parser('[{"tag_name": "v1.0.0", "assets": [{"name": "a-OHBC.wad", '
                                     '"browser_download_url": "https://github.com/a"}, {"name": '
                                     '"a-OHBC.wad.sig", "browser_download_url": "https://github.com/b"}]}]',
                                     "-OHBC.wad")
        self.assertEqual((r, tag), (0, "v1.0.0"))

    def test_a_cut_url_or_tag_is_not_used(self):
        # A URL or tag longer than its buffer (wiiupdate.h: 512 and 48) is not
        # taken cut short: that release is skipped for the next one.
        long_name = "h" * 520 + "-OHBC.wad"
        reply = [release("v2.0.0", with_sigs(long_name)), release("v1.0.0", with_sigs("h-OHBC.wad"))]
        result, tag, url, *_ = self.run_parser(reply, "-OHBC.wad")
        self.assertEqual((result, tag), (0, "v1.0.0"))
        self.assertTrue(url.endswith("/h-OHBC.wad"))
        reply = [release("v2.0.0" + "0" * 60, with_sigs("a-OHBC.wad")), release("v1.0.0", with_sigs("h-OHBC.wad"))]
        result, tag, *_ = self.run_parser(reply, "-OHBC.wad")
        self.assertEqual((result, tag), (0, "v1.0.0"))

    def test_long_notes_are_cut_not_refused(self):
        reply = [release("v1.0.0", with_sigs("h-OHBC.wad"), body="x" * 5000)]
        result, tag, _, _, notes, _ = self.run_parser(reply, "-OHBC.wad")
        self.assertEqual((result, tag), (0, "v1.0.0"))
        self.assertEqual(notes, "x" * 2047)

    def wad_size_of(self, size_json):
        # One release whose WAD asset has the given raw JSON for "size" (None: no member).
        member = "" if size_json is None else '"size": %s, ' % size_json
        reply = ('[{"tag_name": "v1.2.3", "draft": false, "prerelease": false, "assets": ['
                 '{"name": "h-OHBC.wad", %s"browser_download_url": "https://github.com/o/r/h-OHBC.wad"},'
                 '{"name": "h-OHBC.wad.sig", "size": 64, "browser_download_url": "https://github.com/o/r/h.sig"}'
                 ']}]') % member
        result, *_ = self.run_parser(reply, "-OHBC.wad")
        self.assertEqual(result, 0)
        return self.size

    def test_wad_size(self):
        self.assertEqual(self.wad_size_of("1234567"), 1234567)
        self.assertEqual(self.wad_size_of("4294967295"), 4294967295)
        # Not a usable size: 0, which update.c refuses.
        for what, raw in (("missing", None), ("over 4 GiB", "4294967296"), ("a fraction", "1000.5"),
                          ("an exponent", "1e3"), ("a string", '"1000"'), ("negative", "-5"),
                          ("null", "null")):
            with self.subTest(what):
                self.assertEqual(self.wad_size_of(raw), 0)

    def test_wad_size_is_the_wads_not_the_signatures(self):
        self.run_parser(REPLY, "-OHBC.wad")
        self.assertEqual(self.size, 0)  # REPLY's assets carry no size
        reply = [release("v2.0.0", with_sigs("h-OHBC.wad"))]
        reply[0]["assets"][0]["size"] = 777
        reply[0]["assets"][1]["size"] = 64
        self.run_parser(reply, "-OHBC.wad")
        self.assertEqual(self.size, 777)


MBEDTLS = root / "sdk/wiiupdate/mbedtls"
MBEDTLS_FLAGS = ["-DMBEDTLS_CONFIG_FILE=\"hbc_mbedtls_config.h\"", "-I", str(root / "sdk/wiiupdate"),
                 "-I", str(MBEDTLS / "include")]


@unittest.skipUnless(CC, "no C compiler")
class WiiUpdateVerifyTest(unittest.TestCase):
    """verify.c against signatures made by tools/wadsign.py."""

    @classmethod
    def setUpClass(cls):
        try:
            import wadsign
        except ImportError:
            raise unittest.SkipTest("no cryptography module")
        cls.wadsign = wadsign
        cls.tmp = tempfile.TemporaryDirectory()
        tmp = pathlib.Path(cls.tmp.name)
        objs = []
        for src in sorted((MBEDTLS / "library").glob("*.c")):
            obj = tmp / (src.stem + ".o")
            subprocess.run([CC, "-c", "-O1", *MBEDTLS_FLAGS, "-I", str(MBEDTLS / "library"),
                            str(src), "-o", str(obj)], check=True)
            objs.append(str(obj))
        cls.exe = tmp / "verify_test"
        subprocess.run([CC, "-O1", "-Wall", "-Werror", "-D_CRT_SECURE_NO_WARNINGS", *MBEDTLS_FLAGS,
                        "-I", str(root / "tests/host/wiiupdate_host/include"),
                        str(root / "sdk/wiiupdate/verify.c"),
                        str(root / "tests/host/wiiupdate_host/verify_test.c"), *objs,
                        "-o", str(cls.exe)], check=True)
        cls.key = wadsign.ec.generate_private_key(wadsign.ec.SECP256R1())
        cls.wad = os.urandom(70000)

    @classmethod
    def tearDownClass(cls):
        cls.tmp.cleanup()

    def verify(self, key, sig, wad):
        tmp = pathlib.Path(self.tmp.name)
        for name, data in (("key", key), ("sig", sig), ("wad", wad)):
            (tmp / name).write_bytes(data)
        out = subprocess.run([str(self.exe), *(str(tmp / n) for n in ("key", "sig", "wad"))],
                             check=True, capture_output=True).stdout.decode()
        return int(out.split("=")[1])

    def test_good(self):
        point = self.wadsign.public_point(self.key)
        sig = self.wadsign.sign(self.key, self.wad)
        self.assertEqual(self.verify(point, sig, self.wad), 0)

    def test_refused(self):
        point = self.wadsign.public_point(self.key)
        sig = self.wadsign.sign(self.key, self.wad)
        tampered = self.wad[:-1] + bytes([self.wad[-1] ^ 1])
        flipped = bytes([sig[0] ^ 0x80]) + sig[1:]
        other = self.wadsign.sign(self.wadsign.ec.generate_private_key(self.wadsign.ec.SECP256R1()),
                                  self.wad)
        for what, key, s, wad in (
                ("a changed WAD", point, sig, tampered),
                ("a changed signature", point, flipped, self.wad),
                ("another signer's signature", point, other, self.wad),
                ("a short signature", point, sig[:63], self.wad),
                ("a long signature", point, sig + b"\0", self.wad),
                ("a zero signature", point, bytes(64), self.wad),
                ("the unset key", b"\x04" + bytes(64), sig, self.wad),
                ("a point off the curve", b"\x04" + bytes(63) + b"\x01", sig, self.wad)):
            with self.subTest(what):
                self.assertEqual(self.verify(key, s, wad), -1)

    def key_is_set(self, key):
        tmp = pathlib.Path(self.tmp.name, "keyfile")
        tmp.write_bytes(key)
        out = subprocess.run([str(self.exe), "keyset", str(tmp)], check=True,
                             capture_output=True).stdout.decode()
        return int(out.split("=")[1])

    def test_key_is_set(self):
        self.assertEqual(self.key_is_set(b"\x04" + bytes(64)), 0)    # the unset key
        self.assertEqual(self.key_is_set(bytes(65)), 0)
        self.assertEqual(self.key_is_set(b"\x04" + bytes(63) + b"\x01"), 1)
        self.assertEqual(self.key_is_set(b"\x04" + b"\x01" + bytes(63)), 1)
        self.assertEqual(self.key_is_set(self.wadsign.public_point(self.key)), 1)

    def test_signature_is_for_this_use_only(self):
        # The same key signing the bare WAD (no domain prefix) is not a signature of a release.
        from cryptography.hazmat.primitives import hashes
        from cryptography.hazmat.primitives.asymmetric import ec
        from cryptography.hazmat.primitives.asymmetric.utils import decode_dss_signature
        r, s = decode_dss_signature(self.key.sign(self.wad, ec.ECDSA(hashes.SHA256())))
        sig = r.to_bytes(32, "big") + s.to_bytes(32, "big")
        self.assertEqual(self.verify(self.wadsign.public_point(self.key), sig, self.wad), -1)


@unittest.skipUnless(CC, "no C compiler")
class WiiUpdateMiscTest(unittest.TestCase):
    """url.c, tlsverify.c (only mbedTLS's header constants) and sigscan.c."""

    @classmethod
    def setUpClass(cls):
        cls.tmp = tempfile.TemporaryDirectory()
        cls.exe = pathlib.Path(cls.tmp.name, "misc_test.exe" if os.name == "nt" else "misc_test")
        subprocess.run([CC, "-O1", "-Wall", "-Werror", "-D_CRT_SECURE_NO_WARNINGS", *MBEDTLS_FLAGS,
                        "-I", str(root / "tests/host/wiiupdate_host/include"),
                        "-I", str(root / "channel/channelapp/source"),
                        str(root / "tests/host/wiiupdate_host/misc_test.c"),
                        str(root / "sdk/wiiupdate/url.c"), str(root / "sdk/wiiupdate/tlsverify.c"),
                        str(root / "channel/channelapp/source/sigscan.c"), "-o", str(cls.exe)],
                       check=True, env=dict(os.environ, TMP=cls.tmp.name, TEMP=cls.tmp.name,
                                            TMPDIR=cls.tmp.name))

    @classmethod
    def tearDownClass(cls):
        cls.tmp.cleanup()

    def run_exe(self, *args):
        out = subprocess.run([str(self.exe), *map(str, args)], check=True,
                             capture_output=True).stdout.decode().replace("\r\n", "\n")
        return dict(line.split("=", 1) for line in out.splitlines())

    # ---- url.c ----

    def split(self, url):
        r = self.run_exe("split", url)
        return int(r["result"]), r["host"], r["path"]

    def resolve(self, base, loc):
        r = self.run_exe("resolve", base, loc)
        return int(r["result"]), r["url"]

    def test_split_good(self):
        self.assertEqual(self.split("https://github.com/o/r/releases"), (0, "github.com", "/o/r/releases"))
        self.assertEqual(self.split("HTTPS://API.GitHub.com:443/repos?x=1#f"),
                         (0, "api.github.com", "/repos?x=1#f"))

    def test_split_refused(self):
        for what, url in (("http", "http://github.com/x"), ("no scheme", "github.com/x"),
                          ("other scheme", "ftp://github.com/x"), ("empty host", "https:///x"),
                          ("no path", "https://github.com"), ("query without path", "https://github.com?x"),
                          ("a port", "https://github.com:8443/x"), ("port 80", "https://github.com:80/x"),
                          ("empty port", "https://github.com:/x"),
                          ("user info", "https://user@github.com/x"),
                          ("user info trick", "https://github.com@evil.example/x"),
                          ("bracketed address", "https://[::1]/x"), ("space", "https://github.com/a b"),
                          ("CR LF", "https://github.com/a\r\nHost: x"), ("high byte", "https://github.com/\xe9"),
                          ("dot start", "https://.github.com/x"), ("hyphen start", "https://-a.com/x"),
                          ("underscore", "https://a_b.com/x"),
                          ("host too long", "https://" + "a" * 70 + ".com/x")):
            with self.subTest(what):
                self.assertEqual(self.split(url)[0], -1)

    def test_resolve(self):
        base = "https://github.com/o/r/releases/download/v1/a.wad"
        for what, loc, want in (
                ("absolute", "https://release-assets.githubusercontent.com/x/y?z=1",
                 "https://release-assets.githubusercontent.com/x/y?z=1"),
                ("scheme-relative", "//objects.githubusercontent.com/p", "https://objects.githubusercontent.com/p"),
                ("host-relative", "/o/r/other", "https://github.com/o/r/other"),
                ("path-relative", "b.wad", "https://github.com/o/r/releases/download/v1/b.wad"),
                ("query only", "?a=1", base + "?a=1")):
            with self.subTest(what):
                self.assertEqual(self.resolve(base, loc), (0, want))

    def test_resolve_refused(self):
        base = "https://github.com/o/r/a.wad"
        for what, loc in (("http", "http://github.com/x"), ("ftp", "ftp://x/y"), ("data", "data:text/plain,hi"),
                          ("javascript", "javascript:alert(1)"), ("empty", ""),
                          ("space", "/a b"), ("CR LF", "/a\r\nX: y"),
                          ("http scheme-relative host-relative base", "http://evil/x"),
                          ("port", "https://github.com:81/x")):
            with self.subTest(what):
                # resolve itself may pass a bad port through: the next hop's split catches it.
                r, url = self.resolve(base, loc)
                if r == 0:
                    self.assertEqual(self.split(url)[0], -1, url)
        for what, base in (("an http base", "http://github.com/a"), ("no base", "")):
            with self.subTest(what):
                self.assertEqual(self.resolve(base, "/x")[0], -1)

    def test_resolve_too_long_is_refused(self):
        r = self.run_exe("resolve_small", "https://github.com/a", "/" + "x" * 30)
        self.assertEqual(r["result"], "-1")

    def test_hosts_allowed(self):
        for host in ("github.com", "api.github.com", "GitHub.com", "release-assets.githubusercontent.com",
                     "objects.githubusercontent.com", "a.b.githubusercontent.com"):
            with self.subTest(host):
                self.assertEqual(self.run_exe("allowed", host)["allowed"], "1")
        for host in ("evil.com", "githubusercontent.com", ".githubusercontent.com",
                     "evilgithubusercontent.com", "github.com.evil.com", "xgithub.com",
                     "raw.github.com", "githubusercontent.com.evil.com", "api.github.com.evil.com", ""):
            with self.subTest(host):
                self.assertEqual(self.run_exe("allowed", host)["allowed"], "0")

    # ---- tlsverify.c ----

    EXPIRED, NOT_TRUSTED, CN_MISMATCH, FUTURE, REVOKED = 0x01, 0x08, 0x04, 0x200, 0x02
    GOOD_CLOCK = 1_800_000_000  # 2027-01-15
    ERR = {"OK": 0, "URL": -2, "CERT_UNTRUSTED": -9, "CERT_EXPIRED": -10, "CERT_NOT_YET": -11,
           "CERT_HOST": -12, "CERT_OTHER": -13, "CLOCK": -14}

    def verr(self, flags, now):
        return int(self.run_exe("verr", flags, now)["err"])

    def test_verify_error_clock_versus_certificate(self):
        e = self.ERR
        self.assertEqual(self.verr(0, self.GOOD_CLOCK), e["OK"])
        self.assertEqual(self.verr(0, 0), e["OK"])
        # Only dates failed, and the clock is believable: it is the certificate.
        self.assertEqual(self.verr(self.EXPIRED, self.GOOD_CLOCK), e["CERT_EXPIRED"])
        self.assertEqual(self.verr(self.FUTURE, self.GOOD_CLOCK), e["CERT_NOT_YET"])
        # Only dates failed, and the clock is the Wii's default (2000) or far off: the clock.
        for now in (0, 946684800, 1767225599, 2524608000, 4000000000):
            with self.subTest(now=now):
                self.assertEqual(self.verr(self.FUTURE, now), e["CLOCK"])
                self.assertEqual(self.verr(self.EXPIRED, now), e["CLOCK"])
        # The clock window's edges: MIN is a plausible time, MAX is not.
        self.assertEqual(self.verr(self.EXPIRED, 1767225600), e["CERT_EXPIRED"])
        self.assertEqual(self.verr(self.EXPIRED, 2524607999), e["CERT_EXPIRED"])

    def test_verify_error_worse_failures_win(self):
        e = self.ERR
        for now in (946684800, self.GOOD_CLOCK):
            with self.subTest(now=now):
                self.assertEqual(self.verr(self.NOT_TRUSTED | self.EXPIRED, now), e["CERT_UNTRUSTED"])
                self.assertEqual(self.verr(self.CN_MISMATCH | self.EXPIRED, now), e["CERT_HOST"])
                self.assertEqual(self.verr(self.CN_MISMATCH | self.NOT_TRUSTED, now), e["CERT_HOST"])
                self.assertEqual(self.verr(self.REVOKED, now), e["CERT_OTHER"])
                self.assertEqual(self.verr(self.NOT_TRUSTED, now), e["CERT_UNTRUSTED"])
                self.assertEqual(self.verr(self.CN_MISMATCH, now), e["CERT_HOST"])

    def test_error_text(self):
        for code in range(0, -20, -1):
            with self.subTest(code=code):
                text = self.run_exe("text", code)["text"]
                self.assertTrue(text and text != "unknown error", text)
        self.assertEqual(self.run_exe("text", -99)["text"], "unknown error")

    # ---- sigscan.c ----

    A = bytes([0x20, 0x07, 0x23, 0xA2])
    B = bytes([0x20, 0x07, 0x4B, 0x0B])

    def scan(self, data):
        path = pathlib.Path(self.tmp.name, "scan.bin")
        path.write_bytes(data)
        r = subprocess.run([str(self.exe), "sigscan", str(path)], check=True,
                           capture_output=True).stdout.decode().split()
        return int(r[0].split("=")[1]), [int(x.split("=")[1]) for x in r[1:]]

    def test_sigscan_finds_both_patterns(self):
        data = bytes(10) + self.A + bytes(6) + self.B + bytes(4)
        self.assertEqual(self.scan(data), (2, [10, 20]))

    def test_sigscan_even_offsets_only(self):
        # A match at an odd offset is not an instruction boundary: ignored.
        self.assertEqual(self.scan(bytes(3) + self.A + bytes(5)), (0, []))
        self.assertEqual(self.scan(bytes(4) + self.A), (1, [4]))
        # An odd-offset copy beside an even one counts once.
        self.assertEqual(self.scan(self.A + bytes(1) + self.A + bytes(1)), (1, [0]))

    def test_sigscan_edges(self):
        self.assertEqual(self.scan(b""), (0, []))
        self.assertEqual(self.scan(self.A[:3]), (0, []))
        self.assertEqual(self.scan(self.A), (1, [0]))             # at the very start and end
        self.assertEqual(self.scan(bytes([0x20, 0x07, 0x23, 0xA3])), (0, []))
        self.assertEqual(self.scan(bytes([0x20, 0x07, 0x4B, 0x0C])), (0, []))
        self.assertEqual(self.scan(bytes([0x21, 0x07, 0x23, 0xA2])), (0, []))

    def test_sigscan_limit(self):
        two = self.A + self.A
        self.assertEqual(self.scan(two), (2, [0, 4]))
        # A third match of one pattern: not the IOS this was made for, nothing to patch.
        self.assertEqual(self.scan(two + self.A)[0], -1)
        self.assertEqual(self.scan(two + self.B + self.B + self.B)[0], -1)
        # Two of each is the most there can be.
        self.assertEqual(self.scan(two + self.B + self.B), (4, [0, 4, 8, 12]))

    # The table of checked IOS builds (sigscan.c): IOS 58 v6175's one site,
    # 20 07 4B 0B at 0x93A75626, with the 16 bytes before and after it as the
    # dev Wii's probe read them (bench job 20261109-093314-9a8fe6).
    SITE = 0x93A75626
    AROUND = bytes.fromhex("20003101 2913d9f1 2800d001 2000e000 20074b0b 449dbc78 469846a1 46aa46b3")

    def known(self, data, base, ios=58, rev=6175):
        path = pathlib.Path(self.tmp.name, "known.bin")
        path.write_bytes(data)
        r = subprocess.run([str(self.exe), "known", str(ios), str(rev), hex(base), str(path)], check=True,
                           capture_output=True).stdout.decode().split()
        return int(r[0].split("=")[1]), int(r[1].split("=")[1])

    def ios58(self, at=0x400, around=None, size=0x1000):
        """A piece of memory at base with the site's 32 bytes at offset at, so
        the site is at base + at."""
        data = bytearray(size)
        data[at - 16:at + 16] = around or self.AROUND
        return bytes(data), self.SITE - at

    def test_known_build_is_taken(self):
        data, base = self.ios58()
        self.assertEqual(self.known(data, base), (1, 0))

    def test_other_revision_or_version_is_refused(self):
        data, base = self.ios58()
        self.assertEqual(self.known(data, base, rev=6176), (1, -1))
        self.assertEqual(self.known(data, base, ios=56, rev=6175), (1, -1))

    def test_site_at_another_address_is_refused(self):
        data, base = self.ios58()
        self.assertEqual(self.known(data, base + 2), (1, -1))

    def test_changed_byte_around_the_site_is_refused(self):
        for i in (0, 15, 20, 31):
            around = bytearray(self.AROUND)
            around[i] ^= 0x01
            data, base = self.ios58(around=bytes(around))
            with self.subTest(byte=i):
                self.assertEqual(self.known(data, base)[1], -1)

    def test_an_extra_site_is_refused(self):
        data, base = self.ios58()
        data = bytearray(data)
        data[0x800:0x804] = self.B
        self.assertEqual(self.known(bytes(data), base), (2, -1))

    def test_already_patched_site_is_not_found(self):
        # Another program's patch (7 -> 0) is not ours to touch: no site, nothing patched.
        around = bytearray(self.AROUND)
        around[17] = 0x00
        data, base = self.ios58(around=bytes(around))
        self.assertEqual(self.known(data, base), (0, -1))

    def test_site_at_the_edge_has_no_context(self):
        data, base = self.ios58(at=16)
        self.assertEqual(self.known(data[8:], base + 8), (1, -1))


class WiiUpdateCertsTest(unittest.TestCase):
    """certs.h, offline: the roots parse, are the ones named, are in date, and
    include one for each host the updater reaches. tools/check_certs_live.py
    checks the real chains, by hand."""

    # Which root issues each host, as tools/check_certs_live.py found it on
    # 2026-11-05. A host is covered when any one of its roots is present.
    HOST_ROOTS = {
        "api.github.com": ["USERTrust ECC Certification Authority",
                           "Sectigo Public Server Authentication Root E46"],
        "github.com": ["USERTrust ECC Certification Authority",
                       "Sectigo Public Server Authentication Root E46"],
        "release-assets.githubusercontent.com": ["ISRG Root X1"],
        "objects.githubusercontent.com": ["ISRG Root X1"],
    }

    @classmethod
    def setUpClass(cls):
        try:
            from cryptography import x509
        except ImportError:
            raise unittest.SkipTest("no cryptography module")
        import check_certs_live
        cls.x509 = x509
        cls.roots = check_certs_live.load_roots()
        cls.hosts = check_certs_live.HOSTS

    def test_the_four_hosts_are_the_ones_checked(self):
        self.assertEqual(sorted(self.hosts), sorted(self.HOST_ROOTS))

    def test_roots_parse_and_are_named_as_listed(self):
        self.assertGreaterEqual(len(self.roots), 4)
        for name, der in self.roots:
            with self.subTest(name):
                cert = self.x509.load_der_x509_certificate(der)
                cn = cert.subject.get_attributes_for_oid(self.x509.NameOID.COMMON_NAME)[0].value
                self.assertEqual(cn, name)
                # A root is its own issuer.
                self.assertEqual(cert.subject, cert.issuer)

    def test_roots_are_in_date_with_a_margin(self):
        import datetime
        now = datetime.datetime.now(datetime.timezone.utc)
        for name, der in self.roots:
            with self.subTest(name):
                cert = self.x509.load_der_x509_certificate(der)
                self.assertLessEqual(cert.not_valid_before_utc, now)
                # At least two years left: a root's end is a release's problem long before it hits.
                self.assertGreater(cert.not_valid_after_utc, now + datetime.timedelta(days=730))

    def test_every_host_has_its_root(self):
        names = {name for name, _ in self.roots}
        for host, wanted in self.HOST_ROOTS.items():
            with self.subTest(host):
                self.assertTrue(names & set(wanted), "%s: none of %s in certs.h" % (host, wanted))


if __name__ == "__main__":
    unittest.main()
