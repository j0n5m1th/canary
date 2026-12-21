#!/usr/bin/env python3
"""Sign a release manifest with the Ed25519 release key (writes manifest.sig, 64 raw bytes).

    python scripts/release-sign.py --generate-key PATH     # once; PATH must be OUTSIDE the repo
    python scripts/release-sign.py [--manifest dist/release/manifest.json] [--key PATH]

The private key is read from --key or the CANARY_RELEASE_KEY environment variable (a path to a
PEM file), never from the repository. The public half is printed as hex: paste it into
site/public/release-config.json. --verify checks an existing manifest.sig instead of signing.
"""

import argparse
import os
import sys
from pathlib import Path

from cryptography.exceptions import InvalidSignature
from cryptography.hazmat.primitives import serialization
from cryptography.hazmat.primitives.asymmetric.ed25519 import Ed25519PrivateKey

REPO = Path(__file__).resolve().parent.parent


def public_hex(key: Ed25519PrivateKey) -> str:
    return key.public_key().public_bytes(serialization.Encoding.Raw, serialization.PublicFormat.Raw).hex()


def generate(path: Path) -> None:
    if REPO in path.resolve().parents:
        sys.exit("refusing to put the private key inside the repository")
    if path.exists():
        sys.exit(f"{path} exists; not overwriting")
    key = Ed25519PrivateKey.generate()
    path.write_bytes(
        key.private_bytes(serialization.Encoding.PEM, serialization.PrivateFormat.PKCS8, serialization.NoEncryption())
    )
    print(f"private key written to {path}\npublic key (hex): {public_hex(key)}")


def load(path: Path) -> Ed25519PrivateKey:
    key = serialization.load_pem_private_key(path.read_bytes(), password=None)
    if not isinstance(key, Ed25519PrivateKey):
        sys.exit("not an Ed25519 key")
    return key


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--generate-key", type=Path, metavar="PATH")
    ap.add_argument("--manifest", type=Path, default=REPO / "dist" / "release" / "manifest.json")
    ap.add_argument("--key", type=Path, default=None)
    ap.add_argument("--verify", action="store_true")
    args = ap.parse_args()
    if args.generate_key:
        return generate(args.generate_key)
    env_key = os.environ.get("CANARY_RELEASE_KEY")
    key_path = args.key or (Path(env_key) if env_key else None)
    if key_path is None:
        sys.exit("give --key or set CANARY_RELEASE_KEY")
    key = load(key_path)
    sig_path = args.manifest.with_name("manifest.sig")
    data = args.manifest.read_bytes()
    if args.verify:
        try:
            key.public_key().verify(sig_path.read_bytes(), data)
        except InvalidSignature:
            sys.exit("signature does NOT match")
        return print("signature ok")
    sig_path.write_bytes(key.sign(data))
    print(f"signed {args.manifest} -> {sig_path}\npublic key (hex): {public_hex(key)}")


if __name__ == "__main__":
    main()
