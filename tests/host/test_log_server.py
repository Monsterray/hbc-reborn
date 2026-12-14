"""hbc.LogServer.serve (`hbc.py log`): a crashed or hung app's connection never
closes (IOS reboots without a FIN or RST), so a later app's log must still be
printed, and two connections' lines must not mix (#65)."""

import contextlib
import io
import pathlib
import socket
import sys
import threading
import time
import unittest

root = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(root / "tests" / "lib"))
import testenv  # noqa: E402,F401  tools/ and every test layer on sys.path
import hbc  # noqa: E402


class LogServerTest(unittest.TestCase):
    def setUp(self):
        self.server = hbc.LogServer(0)
        self.out = []
        self.server.write = self.out.append  # what would go to stdout
        self.addCleanup(self.server.close)
        quiet = contextlib.redirect_stderr(io.StringIO())  # "[hbc log] ... connected"
        quiet.__enter__()
        self.addCleanup(quiet.__exit__, None, None, None)
        threading.Thread(target=self.server.serve, daemon=True).start()

    def connect(self):
        conn = socket.create_connection(("127.0.0.1", self.server.port))
        self.addCleanup(conn.close)
        return conn

    def printed(self):
        return b"".join(self.out)

    def wait_for(self, text, seconds=5):
        deadline = time.monotonic() + seconds
        while time.monotonic() < deadline:
            if text in self.printed():
                return
            time.sleep(0.02)
        self.fail(f"{text!r} was not printed; got {self.printed()!r}")

    def test_an_open_connection_does_not_hold_back_the_next(self):
        hung = self.connect()
        hung.sendall(b"hung app: running\n")
        self.wait_for(b"hung app: running\n")
        nxt = self.connect()  # the hung app's connection stays open
        nxt.sendall(b"next app: running\n")
        self.wait_for(b"next app: running\n")

    def test_lines_do_not_mix(self):
        first = self.connect()
        first.sendall(b"first: half")
        second = self.connect()
        second.sendall(b"second: whole line\n")
        self.wait_for(b"second: whole line\n")
        first.sendall(b" and the rest\n")
        self.wait_for(b" and the rest\n")
        # The half line waits for its end, or goes out alone after 0.5 s of
        # quiet (a slow machine); either way each text starts its own line.
        lines = self.printed().split(b"\n")
        self.assertIn(b"second: whole line", lines)
        self.assertTrue(any(line.startswith(b"first: half") for line in lines), lines)

    def test_an_unfinished_line_is_printed(self):
        conn = self.connect()
        conn.sendall(b"crashed app: last words")
        self.wait_for(b"crashed app: last words")  # after 0.5 s of quiet


if __name__ == "__main__":
    unittest.main()
