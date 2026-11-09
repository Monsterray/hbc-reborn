"""Host tests for the parsing in tests/wii/wii_wiiupdate.py's --install: the WAD's
TMD version (what the restore WADs must read), the install app's report and
nandget's backup report. No Wii is involved."""

import pathlib
import sys
import unittest

root = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(root / "tests" / "lib"))
import testenv  # noqa: E402,F401  tools/ and every test layer on sys.path
import wii_wiiupdate as w  # noqa: E402


def make_wad(title_id, version, sig_type=0x10001, tik_len=0x2A4, cert_len=0xA00):
    body = {0x10000: 0x240, 0x10001: 0x140, 0x10002: 0x80}[sig_type]
    tmd = bytearray(body + 0x1E4 - 0x140 + 0x40)
    tmd[0:4] = sig_type.to_bytes(4, "big")
    tmd[body + 0x4C:body + 0x54] = title_id.to_bytes(8, "big")
    tmd[body + 0x9C:body + 0x9E] = version.to_bytes(2, "big")
    pad = lambda n: -n % 64  # noqa: E731
    head = bytearray(0x20)
    head[0:4] = (0x20).to_bytes(4, "big")
    head[4:6] = b"Is"
    for off, n in ((8, cert_len), (16, tik_len), (20, len(tmd))):
        head[off:off + 4] = n.to_bytes(4, "big")
    return bytes(head) + bytes(pad(0x20) + cert_len + pad(cert_len) + tik_len + pad(tik_len)) + bytes(tmd) + bytes(64)


GOOD = ("RESULT {n} {name} PASS expect={expect} outcome={out} ({why}) sites_lifted={lift} wad_version={wad} "
        "version {a} -> {b}\n")


def report(ohbc_end=2559, lulz=2543, fails=0, mutate=None):
    rows = [
        dict(n=1, name="tampered", expect="refused", out=1, why="signature", lift=-1, wad=2559, a=2543, b=2543),
        dict(n=2, name="wrongkey", expect="refused", out=1, why="signature", lift=-1, wad=2559, a=2543, b=2543),
        dict(n=3, name="shortsig", expect="refused", out=1, why="signature", lift=-1, wad=2559, a=2543, b=2543),
        dict(n=4, name="down", expect="refused", out=4, why="precheck: the WAD is not newer than the installed "
             "version 2543", lift=-1, wad=2542, a=2543, b=2543),
        dict(n=5, name="same", expect="refused", out=4, why="precheck: the WAD is not newer than the installed "
             "version 2543", lift=-1, wad=2543, a=2543, b=2543),
        dict(n=6, name="up", expect="installed", out=0, why="ok", lift=2, wad=2559, a=2543, b=ohbc_end),
    ]
    if mutate:
        mutate(rows)
    text = "wiiupdate_install_app: IOS 58, AHBPROT open, key set 1\n"
    text += "INFO OHBC version at start 2543 (0x09ef)\n"
    text += f"INFO LULZ version at start {lulz} (0x09ef)\n"
    text += "INFO mode wii (an install needs IOS patched)\n"
    text += "".join(GOOD.format(**r) for r in rows)
    text += "RESULT lift_restored PASS sites_found_again=2\n"
    text += f"INFO OHBC version at end {ohbc_end} (0x09ff)\n"
    text += f"INFO LULZ version at end {lulz} (0x09ef)\n"
    return text + f"fails: {fails}\ndone\n"


def failed(checks):
    return [n for n, ok, _ in checks if not ok]


class WadTitleTest(unittest.TestCase):
    def test_reads_title_and_version(self):
        for sig in (0x10000, 0x10001, 0x10002):
            self.assertEqual(w.wad_title(make_wad(w.OHBC_ID, 2543, sig)), (w.OHBC_ID, 2543))
        self.assertEqual(w.wad_title(make_wad(w.LULZ_ID, 2559)), (w.LULZ_ID, 2559))

    def test_not_a_wad(self):
        self.assertIsNone(w.wad_title(b""))
        self.assertIsNone(w.wad_title(b"\0" * 0x400))
        self.assertIsNone(w.wad_title(make_wad(w.OHBC_ID, 1)[:0x300]))

    def test_packed_version(self):
        self.assertEqual(w.packed("1.15.15"), 2543)
        self.assertEqual(w.packed("1.15.31"), 2559)
        for v in ("1.15.15", "1.15.20", "1.16.0", "1.15.31"):
            self.assertEqual(w.unpacked(w.packed(v)), v)

    def test_restore_wad_version(self):
        import tempfile
        with tempfile.TemporaryDirectory() as d:
            ohbc = pathlib.Path(d) / "ohbc.wad"
            ohbc.write_bytes(make_wad(w.OHBC_ID, 2548))
            self.assertEqual(w.restore_wad_version(ohbc), 2548)
            lulz = pathlib.Path(d) / "lulz.wad"
            lulz.write_bytes(make_wad(w.LULZ_ID, 2548))
            for bad in (lulz, pathlib.Path(d) / "missing.wad"):
                with self.assertRaises(SystemExit) as cm:
                    w.restore_wad_version(bad)
                self.assertIn("refusing", str(cm.exception))


class InstallReportTest(unittest.TestCase):
    def test_good_report_passes_every_check(self):
        checks = w.check_install_report(report(), 2543, 2543)
        self.assertEqual(failed(checks), [])
        self.assertEqual(len(checks), 13)

    def test_each_kind_of_failure_is_named(self):
        cases = {
            "no install": dict(ohbc_end=2543, mutate=lambda r: r[5].update(out=3, why="install: x", b=2543)),
            "ios not lifted": dict(mutate=lambda r: r[5].update(lift=0)),
            "refusal after the lift": dict(mutate=lambda r: r[0].update(lift=2)),
            "downgrade lifted IOS first": dict(mutate=lambda r: r[3].update(lift=2)),
            "downgrade not refused for age": dict(mutate=lambda r: r[3].update(why="install: other")),
            "version moved on refusal": dict(mutate=lambda r: r[4].update(b=2559)),
            "lulz changed": dict(lulz=2559, mutate=None),
            "app fails": dict(fails=1),
        }
        for label, kw in cases.items():
            self.assertTrue(failed(w.check_install_report(report(**kw), 2543, 2543)), label)

    def test_missing_lift_restored_line(self):
        text = report().replace("RESULT lift_restored PASS sites_found_again=2\n", "")
        self.assertTrue(any("lift was put back" in n for n in failed(w.check_install_report(text, 2543, 2543))))

    def test_lift_not_restored(self):
        text = report().replace("lift_restored PASS sites_found_again=2", "lift_restored FAIL sites_found_again=0")
        self.assertTrue(any("lift was put back" in n for n in failed(w.check_install_report(text, 2543, 2543))))

    def test_truncated_report(self):
        text = report().rsplit("done", 1)[0]
        self.assertIn("the report ends in done", failed(w.check_install_report(text, 2543, 2543)))

    def test_cases_file_order(self):
        lines = w.cases_text().splitlines()
        self.assertEqual(lines[0], "mode wii")
        self.assertEqual([x.split()[1] for x in lines[1:]],
                         ["tampered", "wrongkey", "shortsig", "down", "same", "up"])
        self.assertTrue(lines[-1].endswith(" installed"))
        self.assertTrue(all(x.endswith(" refused") for x in lines[1:-1]))


class BackupReportTest(unittest.TestCase):
    CONTENT = ("nandget /title/00010001/4f484243/content -> sd:/x\npermission check lifted at 2 site(s)\n"
               "/title/00010001/4f484243/content/title.tmd: 520 of 520 bytes\n  (12 ms)\n"
               "permission check restored at 2 site(s)\ndone\n")

    def test_good(self):
        self.assertTrue(w.check_backup_report("ohbc_content", self.CONTENT))

    def test_short_copy_fails(self):
        self.assertFalse(w.check_backup_report("ohbc_content", self.CONTENT.replace("520 of 520", "260 of 520")))

    def test_read_error_fails(self):
        self.assertFalse(w.check_backup_report("ohbc_content", self.CONTENT + "/x/y: read -4 at 0\n"))

    def test_not_lifted_fails(self):
        self.assertFalse(w.check_backup_report("ohbc_content", self.CONTENT.replace("lifted at 2", "lifted at 0")))

    def test_empty_folder_fails(self):
        text = "permission check lifted at 2 site(s)\npermission check restored at 2 site(s)\ndone\n"
        self.assertFalse(w.check_backup_report("ohbc_content", text))

    def test_missing_data_folder_is_fine_only_when_optional(self):
        text = "permission check lifted at 2 site(s)\n/title/x/data: readdir -105 (count 0)\n" \
               "permission check restored at 2 site(s)\ndone\n"
        self.assertTrue(w.check_backup_report("ohbc_data", text))
        self.assertFalse(w.check_backup_report("ohbc_content", text))

    def test_no_done(self):
        self.assertFalse(w.check_backup_report("ohbc_content", self.CONTENT.replace("done\n", "")))


class RefusalTest(unittest.TestCase):
    def test_install_refuses_outside_the_bench_job(self):
        import os
        for env in ({}, {"WII_BENCH_IP": "192.168.8.243", "WII_BENCH_JOB_START": "1"},
                    {"WII_BENCH_IP": w.BENCH_WII}):
            saved = {k: os.environ.pop(k, None) for k in ("WII_BENCH_IP", "WII_BENCH_JOB_START")}
            try:
                os.environ.update(env)
                with self.assertRaises(SystemExit) as cm:
                    w.install_test("sd:/wad/x.wad")
                self.assertIn("refusing", str(cm.exception))
            finally:
                for k in ("WII_BENCH_IP", "WII_BENCH_JOB_START"):
                    os.environ.pop(k, None)
                os.environ.update({k: v for k, v in saved.items() if v is not None})


if __name__ == "__main__":
    unittest.main()
