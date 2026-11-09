#!/usr/bin/env python3
"""Signs the channel's release WAD, so that an installed HBC will take it as
an update (sdk/wiiupdate/verify.c checks the signature this makes).

The signature is ECDSA on P-256 over the SHA-256 of "HBC-WAD-SIGNATURE-1", a
0 byte, then the WAD's bytes, r and s as 32 big-endian bytes each.

The private key is a PEM file kept outside every repository, encrypted with
a passphrase: keygen asks for one, and every command that reads the key asks
for it again (never on the command line or in the environment, where other
programs could read it). `encrypt` puts a passphrase on a key made without
one. A key with no passphrase still loads, for throwaway test keys.

examples:
  wadsign.py keygen ~/hbc-signing/hbc-update.pem
  wadsign.py pubkey ~/hbc-signing/hbc-update.pem
  wadsign.py sign ~/hbc-signing/hbc-update.pem hbc-reborn-1.16.0-OHBC.wad
  wadsign.py verify ~/hbc-signing/hbc-update.pem hbc-reborn-1.16.0-OHBC.wad
  wadsign.py encrypt ~/hbc-signing/hbc-update.pem

exit status: 0 done (verify: the signature is good), 1 a bad signature,
2 a usage error or a key that does not load.
Needs `pip install cryptography`.
"""

import argparse
import getpass
import os
import pathlib
import sys

from cryptography.exceptions import InvalidSignature
from cryptography.hazmat.primitives import hashes, serialization
from cryptography.hazmat.primitives.asymmetric import ec
from cryptography.hazmat.primitives.asymmetric.utils import decode_dss_signature, encode_dss_signature

DOMAIN = b"HBC-WAD-SIGNATURE-1\0"
MIN_PASSPHRASE = 12


def is_encrypted(path):
    """True when the PEM at path needs a passphrase."""
    return b"ENCRYPTED" in pathlib.Path(path).read_bytes().split(b"\n", 1)[0]


def ask_passphrase(prompt="Passphrase for the signing key: "):
    return getpass.getpass(prompt).encode()


def new_passphrase():
    """A passphrase asked twice, at least MIN_PASSPHRASE characters."""
    first = getpass.getpass(f"New passphrase for the key (at least {MIN_PASSPHRASE} characters): ")
    if len(first) < MIN_PASSPHRASE:
        sys.exit(f"the passphrase is shorter than {MIN_PASSPHRASE} characters; nothing written")
    if getpass.getpass("The same passphrase again: ") != first:
        sys.exit("the two passphrases differ; nothing written")
    return first.encode()


def load(path, passphrase=None):
    """The P-256 private key at path. An encrypted key needs passphrase,
    which is asked for when it is None. Exits, without printing the key,
    when the file does not load."""
    data = pathlib.Path(path).read_bytes()
    if passphrase is None and is_encrypted(path):
        passphrase = ask_passphrase()
    try:
        key = serialization.load_pem_private_key(data, passphrase)
    except (ValueError, TypeError):
        sys.exit("%s does not load: a wrong passphrase, or not a PEM private key" % path)
    if not isinstance(key, ec.EllipticCurvePrivateKey) or key.curve.name != "secp256r1":
        sys.exit("%s is not a P-256 private key" % path)
    return key


def pem(key, passphrase):
    """The key as PKCS#8 PEM, encrypted when passphrase is given."""
    enc = serialization.BestAvailableEncryption(passphrase) if passphrase else serialization.NoEncryption()
    return key.private_bytes(serialization.Encoding.PEM, serialization.PrivateFormat.PKCS8, enc)


def write_private(path, data):
    """Writes a new key file that only its owner can read (on Windows the
    user profile's own permissions apply; keep it in your profile)."""
    fd = os.open(path, os.O_WRONLY | os.O_CREAT | os.O_EXCL, 0o600)
    with os.fdopen(fd, "wb") as f:
        f.write(data)


def public_point(key):
    return key.public_key().public_bytes(serialization.Encoding.X962,
                                         serialization.PublicFormat.UncompressedPoint)


def sign(key, wad):
    r, s = decode_dss_signature(key.sign(DOMAIN + wad, ec.ECDSA(hashes.SHA256())))
    return r.to_bytes(32, "big") + s.to_bytes(32, "big")


def verify(public, sig, wad):
    if len(sig) != 64:
        return False
    der = encode_dss_signature(int.from_bytes(sig[:32], "big"), int.from_bytes(sig[32:], "big"))
    try:
        public.verify(der, DOMAIN + wad, ec.ECDSA(hashes.SHA256()))
    except InvalidSignature:
        return False
    return True


def c_initializer(point):
    rows = ["\t0x%02x, \\" % point[0]]
    for i in range(1, 65, 16):
        rows.append("\t" + ", ".join("0x%02x" % b for b in point[i:i + 16]) + (", \\" if i < 49 else " }"))
    return "#define UPDATE_PUBLIC_KEY { \\\n" + "\n".join(rows)


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__.split("\n\n")[0],
                                 epilog=__doc__.split("\n\n", 1)[1],
                                 formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = ap.add_subparsers(dest="cmd", required=True)
    p = sub.add_parser("keygen", help="make a P-256 private key, encrypted (once; keep it safe)")
    p.add_argument("key")
    p.add_argument("--no-passphrase", action="store_true",
                   help="a throwaway test key with no passphrase (never the project's key)")
    sub.add_parser("pubkey", help="the key as the C initializer for UPDATE_PUBLIC_KEY in "
                                  "channel/channelapp/config.h").add_argument("key")
    p = sub.add_parser("sign", help="write WAD.sig, 64 bytes, to attach to the release beside the WAD")
    p.add_argument("key")
    p.add_argument("wad")
    p = sub.add_parser("verify", help="check WAD.sig against the key")
    p.add_argument("key")
    p.add_argument("wad")
    sub.add_parser("encrypt", help="put a passphrase on a key that has none (rewrites the file)"
                   ).add_argument("key")
    args = ap.parse_args(argv)

    if args.cmd == "keygen":
        path = pathlib.Path(args.key)
        if path.exists():
            sys.exit("%s exists" % path)
        passphrase = None if args.no_passphrase else new_passphrase()
        key = ec.generate_private_key(ec.SECP256R1())
        write_private(path, pem(key, passphrase))
        print(c_initializer(public_point(key)))
    elif args.cmd == "pubkey":
        print(c_initializer(public_point(load(args.key))))
    elif args.cmd == "sign":
        wad = pathlib.Path(args.wad)
        sig = pathlib.Path(str(wad) + ".sig")
        sig.write_bytes(sign(load(args.key), wad.read_bytes()))
        print("wrote", sig)
    elif args.cmd == "verify":
        wad = pathlib.Path(args.wad)
        ok = verify(load(args.key).public_key(), pathlib.Path(str(wad) + ".sig").read_bytes(),
                    wad.read_bytes())
        print("good" if ok else "BAD")
        return 0 if ok else 1
    elif args.cmd == "encrypt":
        path = pathlib.Path(args.key)
        if is_encrypted(path):
            sys.exit("%s already has a passphrase" % path)
        key = load(path)
        point = public_point(key)
        tmp = path.with_name(path.name + ".new")
        write_private(tmp, pem(key, new_passphrase()))
        # Check the new file before it replaces the old one.
        if public_point(load(tmp)) != point:
            tmp.unlink()
            sys.exit("the encrypted copy does not load to the same key; the old file is unchanged")
        os.replace(tmp, path)
        print("%s now has a passphrase (the public key is unchanged)" % path)
    return 0


if __name__ == "__main__":
    sys.exit(main())
