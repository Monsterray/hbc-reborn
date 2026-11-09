#!/usr/bin/env python3
"""Check, by hand and online, that the roots in sdk/wiiupdate/certs.h still
verify the hosts the updater talks to.

    python tools/check_certs_live.py

For each host it opens a TLS connection with Python's ssl, trusting ONE root
of certs.h at a time (hostname checked, certificate dates checked), and prints
which roots verify it. A host with no root marked OK needs certs.h
regenerated (tools/gen_certs.py). Exit status 0 when every host has one.

Not part of the test suite: it needs the network. tests/host/test_wiiupdate.py
checks certs.h offline.

exit status: 0 every host verifies with a root of certs.h, 1 one does not.
"""
import argparse
import re
import socket
import ssl
import sys
from pathlib import Path

CERTS_H = Path(__file__).resolve().parents[1] / "sdk/wiiupdate/certs.h"

# The hosts HBC's updater reaches: the API, the release page, and the two
# hosts a download is redirected to (see sdk/wiiupdate/url.c).
HOSTS = [
    "api.github.com",
    "github.com",
    "release-assets.githubusercontent.com",
    "objects.githubusercontent.com",
]


def load_roots(path=CERTS_H):
    """The DER certificates of certs.h, as a list of (name, der)."""
    text = Path(path).read_text(encoding="utf-8")
    sizes_src = re.search(r"WIIUPDATE_CA_SIZES\[\]\s*=\s*\{(.*?)\};", text, re.S).group(1)
    names = re.findall(r"/\*\s*(.*?)\s*\*/", sizes_src)
    sizes = [int(n) for n in re.findall(r"^\s*(\d+),", sizes_src, re.M)]
    der_src = re.search(r"WIIUPDATE_CA_DER\[\]\s*=\s*\{(.*?)\n\};", text, re.S).group(1)
    der = bytes(int(b, 16) for b in re.findall(r"0x([0-9a-fA-F]{2})", der_src))
    if len(names) != len(sizes) or sum(sizes) != len(der):
        raise ValueError("certs.h: sizes do not add up to the data")
    roots, at = [], 0
    for name, size in zip(names, sizes):
        roots.append((name, der[at:at + size]))
        at += size
    return roots


def verifies(host, der, timeout=10):
    ctx = ssl.SSLContext(ssl.PROTOCOL_TLS_CLIENT)
    ctx.check_hostname = True
    ctx.verify_mode = ssl.CERT_REQUIRED
    ctx.load_verify_locations(cadata=der)
    try:
        with socket.create_connection((host, 443), timeout=timeout) as raw:
            with ctx.wrap_socket(raw, server_hostname=host):
                return True, ""
    except (ssl.SSLError, OSError) as e:
        return False, str(e)


def main(argv=None):
    argparse.ArgumentParser(description=__doc__.split("\n\n")[0],
                            epilog=__doc__.split("\n\n", 1)[1],
                            formatter_class=argparse.RawDescriptionHelpFormatter).parse_args(argv)
    roots = load_roots()
    bad = 0
    for host in HOSTS:
        ok = []
        for name, der in roots:
            good, why = verifies(host, der)
            if good:
                ok.append(name)
        print(f"{host}: " + (", ".join(ok) if ok else "NO ROOT VERIFIES IT"))
        bad += not ok
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main())
