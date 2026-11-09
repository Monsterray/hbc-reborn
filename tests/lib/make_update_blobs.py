#!/usr/bin/env python3
"""Makes the blobs for the update install test (tests/apps/wiiupdate_install_app).

From the channel built here (channel/title: retail/cetk, retail/tmd, the
contents), WADs of other title versions, signed with a THROWAWAY test key
(keys/pr16-test.pem, git-ignored: tools/wadsign.py keygen), never the
project's. Each WAD has a .sig beside it. What each is for:

  up            version UP_VERSION (higher than the build's), good signature
  down          a lower version, good signature: refused as a downgrade
  same          the build's own version, good signature: not newer
  tampered      `up` with one content byte changed, `up`'s signature: refused
  wrongkey      `up`, signed by another key: refused
  shortsig      `up` with a 63-byte signature: refused

usage: make_update_blobs.py OUTDIR [--key KEY.pem] [--up 1.15.31] [--have X.Y.Z]
"""

import argparse
import pathlib
import re
import shutil
import subprocess
import sys
import tempfile

root = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(root / "tools"))
import wadsign  # noqa: E402
from cryptography.hazmat.primitives.asymmetric import ec  # noqa: E402

TITLE = root / "channel" / "title"
TOOLS = root / "pywii" / "pywii-tools"


def build_version():
    return re.search(r"^CHANNEL_VERSION = (\S+)", (TITLE / "Makefile").read_text(), re.M)[1]


def make_wad(out, version):
    """A WAD of the built channel with the TMD's version set (tmdvers.py
    fakesigns the TMD again, as the real build does)."""
    with tempfile.TemporaryDirectory() as tmp:
        tmp = pathlib.Path(tmp)
        for name in ("cetk", "tmd", "certs"):
            shutil.copy(TITLE / "retail" / name, tmp / name)
        subprocess.run([sys.executable, str(TOOLS / "tmdvers.py"), str(tmp / "tmd"), version],
                       check=True, stdout=subprocess.DEVNULL)
        subprocess.run([sys.executable, str(TOOLS / "wadpack.py"), str(out), str(tmp), str(TITLE)],
                       check=True)
    return pathlib.Path(out).read_bytes()


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("outdir")
    ap.add_argument("--key", default=str(root / "keys" / "pr16-test.pem"))
    ap.add_argument("--up", default="1.15.31")
    ap.add_argument("--have", help="the version installed on the Wii, for `same` and `down` "
                                   "(the build's version by default)")
    args = ap.parse_args()
    out = pathlib.Path(args.outdir)
    out.mkdir(parents=True, exist_ok=True)
    key = wadsign.load(args.key)
    other = ec.generate_private_key(ec.SECP256R1())
    have = args.have or build_version()
    major, minor, patch = (int(x) for x in have.split("."))
    if patch == 0:
        sys.exit("the build's patch is 0: no lower version for the downgrade blob")
    lower = f"{major}.{minor}.{patch - 1}"

    wads = {"up": args.up, "down": lower, "same": have}
    data = {}
    for name, version in wads.items():
        data[name] = make_wad(out / f"{name}.wad", version)
        (out / f"{name}.wad.sig").write_bytes(wadsign.sign(key, data[name]))
        print(f"{name}.wad: version {version}, {len(data[name])} bytes")

    tampered = bytearray(data["up"])
    tampered[len(tampered) // 2] ^= 0x01
    (out / "tampered.wad").write_bytes(tampered)
    shutil.copy(out / "up.wad.sig", out / "tampered.wad.sig")
    (out / "wrongkey.wad").write_bytes(data["up"])
    (out / "wrongkey.wad.sig").write_bytes(wadsign.sign(other, data["up"]))
    (out / "shortsig.wad").write_bytes(data["up"])
    (out / "shortsig.wad.sig").write_bytes((out / "up.wad.sig").read_bytes()[:63])
    print("tampered, wrongkey, shortsig written")


if __name__ == "__main__":
    main()
