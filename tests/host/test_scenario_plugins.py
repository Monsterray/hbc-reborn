"""HBC's scenario steps (tests/scenarios/plugins/hbc_agent.py) on the wii-bench kit's Fake target: no Dolphin, no Wii.

Fake has no agent, guest memory or crash report of its own, so the tests give it stand-ins with
run_fake's `methods=` (agent_link, peek, fetch_crash) and declare the matching features.
"""
import pathlib
import struct
import sys
import unittest
from unittest import mock

HERE = pathlib.Path(__file__).resolve().parent              # tests/host/
sys.path[:0] = [str(HERE.parent / "scenarios"), str(HERE.parents[1] / "tools")]
from plugins import hbc_agent  # noqa: E402                 registers the steps
from wiikit import testing  # noqa: E402

GOOD_STOP = ["stop 0", "again 0", "exit_requested 0", "home_pending 0", "home -19", "listen 0",
             "reload 58 net -116 -116"]


class Link:
    """A stand-in for wiikit.agent_steps.AgentLink: records requests, answers HBCS and HBCV
    (VERSIONS in turn, the last one repeated)."""

    def __init__(self, status=None, versions=("1.16.1",)):
        self.host, self.port, self.sent, self._status = "192.0.2.5", 4299, [], status or {}
        self.versions = list(versions)

    def version(self):
        return self.versions.pop(0) if len(self.versions) > 1 else self.versions[0]

    def request(self, code, payload=b"", timeout=None):
        self.sent.append((code, payload))
        return b""

    def status(self):
        return self._status


def run(fn, features=(), lines=("boot",), **methods):
    return testing.run_fake(fn, lines=list(lines), features=list(features), methods=methods)


def crash_block(app=b"agent_app", exc=3, dar=0x10, pc=0x80004000, break_sum=False, kind=0,
                reason=b""):
    words = [0] * hbc_agent.CRASH_WORDS
    words[0], words[2], words[3], words[8] = 0x48424343, exc, pc, dar
    raw = bytearray(struct.pack(f">{len(words)}I", *words))
    raw += app.ljust(20, b"\0")
    raw += struct.pack(">II", kind, 0) + reason.ljust(64, b"\0")
    raw += bytes(hbc_agent.CRASH_CHECK_WORDS * 4 - len(raw))
    w = struct.unpack(f">{hbc_agent.CRASH_CHECK_WORDS}I", raw)
    x = 0x5a17c0de
    for v in w:
        x = (((x << 5) | (x >> 27)) & 0xffffffff) ^ v
    raw += struct.pack(">I", x ^ (1 if break_sum else 0))
    return bytes(raw.ljust(hbc_agent.CRASH_SIZE, b"\0"))


class StopReport(unittest.TestCase):
    def check(self, lines):
        return testing.run_fake(lambda r: (r.boot("app.dol"), r.check_stop_report("\n".join(lines))),
                                lines=["boot"])

    def test_the_good_report_passes(self):
        data = self.check(GOOD_STOP)
        self.assertEqual(data["verdict"], "PASS", data["reason"])

    def test_a_missing_line_fails_and_names_it(self):
        data = self.check([l for l in GOOD_STOP if l != "listen 0"])
        self.assertEqual(data["verdict"], "FAIL")
        self.assertIn("listen 0", data["reason"])

    def test_a_network_that_started_fails(self):
        data = self.check(GOOD_STOP[:-1] + ["reload 58 net 0 -116"])
        self.assertEqual(data["verdict"], "FAIL")
        self.assertIn("network started", data["reason"])

    def test_a_reload_line_without_statuses_fails(self):
        data = self.check(GOOD_STOP[:-1] + ["reload 58"])
        self.assertEqual(data["verdict"], "FAIL", data["reason"])

    def test_a_failed_reload_fails(self):
        data = self.check(GOOD_STOP[:-1] + ["reload -1"])
        self.assertIn("IOS_ReloadIOS(58) failed", data["reason"])


class Mem2(unittest.TestCase):
    def check(self, st):
        return testing.run_fake(lambda r: (r.boot("app.dol"), r.check_agent_mem2(st)), lines=["boot"])

    def test_top_of_mem2_passes(self):
        st = {"agent_mem": {"from": "arena2_top", "addr": "933e0000"}, "arena2_free": 1}
        self.assertEqual(self.check(st)["verdict"], "PASS")

    def test_low_mem2_or_the_old_name_fails(self):
        low = {"agent_mem": {"from": "arena2_top", "addr": "90100000"}, "arena2_free": 1}
        old = {"agent_mem": {"from": "arena2_top", "addr": "933e0000"}, "mem2_free": 1}
        self.assertEqual([self.check(st)["verdict"] for st in (low, old)], ["FAIL", "FAIL"])


class AgentSteps(unittest.TestCase):
    def test_set_log_target_sends_hbcn_with_the_port(self):
        link = Link()
        data = run(lambda r: (r.boot("app.dol"), r.set_log_target(4406)), features=["agent"],
                   agent_link=lambda: link)
        self.assertEqual(data["verdict"], "PASS", data["reason"])
        self.assertEqual(link.sent, [(b"HBCN" + struct.pack(">H", 4406), b"")])   # in the header

    def test_set_log_target_refuses_a_bad_port(self):
        data = run(lambda r: r.set_log_target(70000), features=["agent"], agent_link=lambda: Link())
        self.assertEqual(data["verdict"], "ERROR")

    def test_agent_steps_skip_without_the_feature(self):
        data = testing.run_fake(lambda r: (r.boot("app.dol"), r.wait_agent()), lines=["boot"])
        self.assertEqual(data["verdict"], "SKIP")

    def test_wait_agent_returns_the_agents_version(self):
        link = Link(versions=["1.16.1", "1.16.1 agent"])   # HBC first, then the app's agent
        data = run(lambda r: (r.boot("app.dol"), r.note(r.wait_agent(within=5))),
                   features=["agent"], agent_link=lambda: link)
        self.assertEqual(data["verdict"], "PASS", data["reason"])

    def test_hbc_back_fails_while_only_the_agent_answers(self):
        data = run(lambda r: (r.boot("app.dol"), r.hbc_back(within=1.5)),
                   features=["agent"], agent_link=lambda: Link(versions=["1.16.1 agent"]))
        self.assertEqual(data["verdict"], "FAIL")
        self.assertIn("HBC did not answer", data["reason"])

    def test_no_crash_report(self):
        none = run(lambda r: (r.boot("app.dol"), r.no_crash_report()), features=["crash"],
                   fetch_crash=lambda: None)
        some = run(lambda r: (r.boot("app.dol"), r.no_crash_report()), features=["crash"],
                   fetch_crash=lambda: {"exception": "DSI"})
        self.assertEqual((none["verdict"], some["verdict"]), ("PASS", "FAIL"))


class CrashBlock(unittest.TestCase):
    def check(self, raw):
        return run(lambda r: (r.boot("app.dol"), r.crash_block(within=2)), features=["peek"],
                   peek=lambda addr, n: raw[:n])

    def test_agent_apps_dsi_passes(self):
        data = self.check(crash_block())
        self.assertEqual(data["verdict"], "PASS", data["reason"])

    def test_a_bad_check_sum_fails(self):
        self.assertIn("check", self.check(crash_block(break_sum=True))["reason"])

    def test_another_app_or_exception_fails(self):
        self.assertEqual(self.check(crash_block(app=b"other"))["verdict"], "FAIL")
        self.assertEqual(self.check(crash_block(exc=4))["verdict"], "FAIL")

    def test_an_assert_with_its_reason_passes(self):
        raw = crash_block(exc=0, dar=0, kind=3, reason=b"main.c:390: argc == 99")
        data = run(lambda r: (r.boot("app.dol"), r.crash_block(within=2, kind="assert",
                                                               reason=r"main\.c:\d+: argc == 99")),
                   features=["peek"], peek=lambda addr, n: raw[:n])
        self.assertEqual(data["verdict"], "PASS", data["reason"])

    def test_the_wrong_kind_or_reason_fails(self):
        raw = crash_block(exc=0, dar=0, kind=4, reason=b"abort() called")
        peek = lambda addr, n: raw[:n]
        wrong_kind = run(lambda r: (r.boot("app.dol"), r.crash_block(within=2, kind="assert")),
                         features=["peek"], peek=peek)
        wrong_reason = run(lambda r: (r.boot("app.dol"), r.crash_block(within=2, kind="abort",
                                                                       reason="^nope")),
                           features=["peek"], peek=peek)
        self.assertEqual((wrong_kind["verdict"], wrong_reason["verdict"]), ("FAIL", "FAIL"))

    def test_an_unknown_kind_is_an_error(self):
        data = run(lambda r: r.crash_block(kind="boom"), features=["peek"],
                   peek=lambda addr, n: bytes(n))
        self.assertEqual(data["verdict"], "ERROR")

    def test_no_block_in_time_fails(self):
        data = self.check(bytes(hbc_agent.CRASH_SIZE))
        self.assertIn("no crash block", data["reason"])

    def test_function_range_uses_the_symbols_size(self):
        syms = {"main": (0x80003000, 0x40), "agent_app_crash": (0x80004000, 0x24), "nosize": (0x80005000, 0)}
        self.assertEqual(hbc_agent._function_range(syms, "agent_app_crash"), (0x80004000, 0x80004024))
        self.assertIsNone(hbc_agent._function_range(syms, "missing"))
        self.assertIsNone(hbc_agent._function_range(syms, "nosize"))


class Strip(unittest.TestCase):
    def shots(self, top, strip_a, strip_b):
        from PIL import Image

        def scenario(r):
            r.boot("app.dol")
            for name, strip in (("a.png", strip_a), ("b.png", strip_b)):
                img = Image.new("L", (640, 480), top)
                img.paste(strip, (0, 432, 640, 480))
                img.save(r.record.dir / name)
                r.record.artifact(name, r.record.dir / name)
            r.strip_darker("a.png", "b.png")
            r.strip_same("a.png", "a.png")
        return testing.run_fake(scenario, lines=["boot"])

    def test_a_darker_strip_passes(self):
        data = self.shots(200, 200, 60)
        self.assertEqual(data["verdict"], "PASS", data["reason"])

    def test_no_strip_fails(self):
        data = self.shots(200, 200, 195)
        self.assertEqual(data["verdict"], "FAIL")
        self.assertIn("strip did not appear", data["reason"])


class ListAndServer(unittest.TestCase):
    def test_list_dir_returns_the_names(self):
        rows = ([("d", 0, "apps"), ("f", 12, "boot.dol")], False)
        with mock.patch.object(hbc_agent, "_call", lambda run, fn, *a: rows):
            data = run(lambda r: (r.boot("app.dol"), r.note(",".join(r.list_dir("sd:/")))),
                       features=["agent"], agent_link=lambda: Link())
        self.assertEqual(data["verdict"], "PASS", data["reason"])
        self.assertIn("apps,boot.dol", str(data["steps"]))

    def test_list_dir_refuses_another_device(self):
        data = run(lambda r: r.list_dir("nand:/"), features=["agent"], agent_link=lambda: Link())
        self.assertEqual(data["verdict"], "ERROR")

    def test_remote_mtime_refuses_a_non_sd_path(self):
        data = run(lambda r: r.remote_mtime("nand:/title"), features=["agent"],
                   agent_link=lambda: Link())
        self.assertEqual(data["verdict"], "ERROR")

    def serve(self, reply):
        import socket
        import threading
        srv = socket.create_server(("127.0.0.1", 0))
        self.addCleanup(srv.close)

        def answer():
            try:
                conn, _ = srv.accept()
                with conn:
                    conn.recv(16)
                    conn.sendall(reply)
            except OSError:
                pass
        threading.Thread(target=answer, daemon=True).start()
        link = Link()
        link.host, link.port = "127.0.0.1", srv.getsockname()[1]
        return link

    def test_app_server_answers_mine(self):
        link = self.serve(b"MINE")
        data = run(lambda r: (r.boot("app.dol"), r.app_server(within=5)), features=["agent"],
                   agent_link=lambda: link)
        self.assertEqual(data["verdict"], "PASS", data["reason"])

    def test_the_agent_answering_instead_fails(self):
        link = self.serve(b"HBC\0")
        data = run(lambda r: (r.boot("app.dol"), r.app_server(within=1.5)), features=["agent"],
                   agent_link=lambda: link)
        self.assertEqual(data["verdict"], "FAIL")
        self.assertIn("own server did not answer", data["reason"])


class KitRulesThePluginRelies(unittest.TestCase):
    """What the kit guarantees and hbc-reborn's plugin depends on (wii-bench 915e87c)."""

    def test_a_second_step_of_the_same_name_is_refused(self):
        from wiikit import step
        with self.assertRaises(ValueError):          # the kit's agent_status is taken
            @step()
            def agent_status(run):
                return {}

    def test_replace_true_is_the_only_way_to_take_a_kit_steps_name(self):
        from wiikit import registry, step
        kit = registry.STEPS["lastlog"]
        try:
            @step(replace=True)
            def lastlog(run):
                return "mine"
            self.assertTrue(registry.STEPS["lastlog"].replaced)
        finally:
            registry.STEPS["lastlog"] = kit

    def test_the_plugin_refuses_nand_and_usb_on_a_real_wii(self):
        from wiikit import registry
        self.assertEqual(set(registry.refused_writes(("sd", "usb", "nand"), "wii")), {"usb", "nand"})
        self.assertFalse(registry.refused_writes(("sd", "usb", "nand"), "dolphin"))


if __name__ == "__main__":
    unittest.main()
