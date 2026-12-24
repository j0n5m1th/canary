#!/usr/bin/env python3
"""Builds the Systemcore package (IPK) that serves the web page builder and the docs.

The package is ipk/ (control files, systemd units, serve.py) plus the Systemcore build of the site (site/dist/,
made by `node build.mjs --systemcore --require-pagebuilder`): the page builder as the root page, the docs under
/docs/ with their search index (so the references work with no internet), and the policy that lets the builder
reach the hub. The flasher does not ship: it needs WebUSB, which a page served over the robot's plain http address
cannot use.
It also installs radio-forward.sh and its unit, the firewall rules that let USB and WiFi devices reach the radio.
Install it by dragging the .ipk onto the Systemcore web UI; it then serves http://<robot>:5804/.

    python scripts/build-ipk.py [--dist site/dist] [--out dist/ipk] [--version X.Y.Z]

The version defaults to VERSION. The IPK is an `ar` archive of debian-binary, control.tar.gz and
data.tar.gz, written here directly so no ar, yq or opkg-build is needed (Windows included). Output is
reproducible: root ownership and a fixed timestamp (SOURCE_DATE_EPOCH, else 2026-01-01).

It also writes <ipk>.sha256 and, when given the release key (--key or CANARY_RELEASE_KEY, the variable the
release build uses), <ipk>.sha256.sig: an Ed25519 signature over the .sha256 file, checkable against the public
key in site/public/release-config.json.
"""

import argparse
import gzip
import hashlib
import importlib.util
import io
import json
import os
import re
import sys
import tarfile
from pathlib import Path

REPO = Path(__file__).resolve().parent.parent
IPK_DIR = REPO / "ipk"
PACKAGE = "canary"
SITE_ROOT = f"usr/local/bin/{PACKAGE}/site"
# The package is the whole --systemcore build: the page builder at the root (index.html, _astro/, examples/,
# pagebuilder/) and the docs with their search index (docs/, pagefind/), nothing else of the site.
REQUIRED = [
    "index.html",
    "pagebuilder/pagebuilder.js",
    "pagebuilder/pagebuilder.wasm",
    "systemcore-package.json",
    "docs/getting-started/index.html",
    "pagefind/pagefind.js",
]
# What the Systemcore build's policy says (site/src/csp.mjs: CSP_SYSTEMCORE).
CSP_CONNECT_PACKAGE = "connect-src 'self' ws://*:6810;"
SCRIPTS = {"postinst", "prerm", "postrm", "serve.py", "radio-forward.sh"}
DEFAULT_EPOCH = 1767225600  # 2026-01-01


def tar_gz(entries, epoch):
    """entries: [(archive name, bytes or None for a directory, mode)] -> deterministic .tar.gz bytes."""
    raw = io.BytesIO()
    with tarfile.open(fileobj=raw, mode="w", format=tarfile.GNU_FORMAT) as tar:
        for name, data, mode in sorted(entries, key=lambda e: e[0]):
            info = tarfile.TarInfo(name)
            info.uid = info.gid = 0
            info.uname = info.gname = "root"
            info.mtime = epoch
            info.mode = mode
            if data is None:
                info.type = tarfile.DIRTYPE
                tar.addfile(info)
            else:
                info.size = len(data)
                tar.addfile(info, io.BytesIO(data))
    out = io.BytesIO()
    with gzip.GzipFile(fileobj=out, mode="wb", mtime=0) as gz:
        gz.write(raw.getvalue())
    return out.getvalue()


def ar_archive(members, epoch):
    """members: [(name, bytes)] -> a common-format ar archive (what opkg and ar read)."""
    out = bytearray(b"!<arch>\n")
    for name, data in members:
        header = f"{name + '/':<16}{epoch:<12}{0:<6}{0:<6}{'100644':<8}{len(data):<10}`\n"
        assert len(header) == 60
        out += header.encode("ascii") + data
        if len(data) % 2:
            out += b"\n"
    return bytes(out)


def parent_dirs(names):
    dirs = set()
    for name in names:
        parts = name.split("/")[:-1]
        for i in range(1, len(parts) + 1):
            dirs.add("/".join(parts[:i]))
    return dirs


def build(dist, out_dir, version, epoch=None):
    epoch = epoch if epoch is not None else int(os.environ.get("SOURCE_DATE_EPOCH", DEFAULT_EPOCH))
    dist = Path(dist)
    missing = [f for f in REQUIRED if not (dist / f).is_file()]
    if missing:
        raise SystemExit(
            f"{dist}: missing {', '.join(missing)}. Build the module with `python scripts/build-pagebuilder-wasm.py`, "
            "then the page builder with `cd site && node build.mjs --systemcore --require-pagebuilder`."
        )
    if not re.fullmatch(r"\d+\.\d+\.\d+([-+.][0-9A-Za-z.-]+)?", version):
        raise SystemExit(f"bad version {version!r}")

    files = {}  # archive path (relative to /) -> (bytes, mode)
    for path in sorted((IPK_DIR / "overlay").rglob("*")):
        if path.is_file() and "__pycache__" not in path.parts:
            rel = path.relative_to(IPK_DIR / "overlay").as_posix()
            files[rel] = (path.read_bytes(), 0o755 if path.name in SCRIPTS else 0o644)
    # The tile image in the Systemcore web UI: the Canary logo on a 16:9 card (site/tools/make-ipk-icon.mjs draws it).
    files[f"usr/share/{PACKAGE}.png"] = ((IPK_DIR / "canary.png").read_bytes(), 0o644)
    # The licence and third-party notices ship inside the package, where installed packages keep theirs.
    for name in ("LICENSE", "THIRD_PARTY_NOTICES.md"):
        files[f"usr/share/doc/{PACKAGE}/{name}"] = ((REPO / name).read_bytes(), 0o644)
    # The package is the page builder (the root page) and the docs: the --systemcore build already is that (see
    # site/build.mjs), so its files are copied as they are. The hosted build has the default policy (no
    # hub), so a page without the package's policy means the wrong build was passed in.
    page = (dist / "index.html").read_text(encoding="utf-8")
    if CSP_CONNECT_PACKAGE not in page:
        raise SystemExit(
            f"{dist}: this is not the Systemcore build of the page builder. "
            "Build it with `cd site && node build.mjs --systemcore --require-pagebuilder`."
        )
    for path in sorted(dist.rglob("*")):
        if path.is_file():
            files[f"{SITE_ROOT}/{path.relative_to(dist).as_posix()}"] = (path.read_bytes(), 0o644)

    # What the package says about itself. version.json at the site root is a contract with the board's firmware
    # (src/pkg_version/): it fetches http://<systemcore>:<X-Port>/version.json and compares "version" with its own.
    # The marker the page builder reads says this copy runs on a Systemcore (the hosted copy says available/true,
    # every other copy {"available": false}), so only it looks for the board's version-mismatch alert.
    version_json = {"package": PACKAGE, "version": version}
    marker_json = {"available": False, "onSystemcore": True, "version": version}
    files[f"{SITE_ROOT}/version.json"] = ((json.dumps(version_json) + "\n").encode(), 0o644)
    files[f"{SITE_ROOT}/systemcore-package.json"] = ((json.dumps(marker_json) + "\n").encode(), 0o644)

    data_entries = [(f"./{d}", None, 0o755) for d in parent_dirs(files)]
    data_entries += [(f"./{n}", b, m) for n, (b, m) in files.items()]

    control_entries = []
    for path in sorted((IPK_DIR / "control").iterdir()):
        data = path.read_bytes()
        if path.name == "control":
            text = re.sub(r"(?m)^Version:.*$", f"Version: {version}", data.decode("utf-8"))
            data = text.encode("utf-8")
        control_entries.append((f"./{path.name}", data, 0o755 if path.name in SCRIPTS else 0o644))

    out_dir = Path(out_dir)
    out_dir.mkdir(parents=True, exist_ok=True)
    target = out_dir / f"{PACKAGE}_{version}.ipk"
    target.write_bytes(
        ar_archive(
            [
                ("debian-binary", b"2.0\n"),
                ("control.tar.gz", tar_gz(control_entries, epoch)),
                ("data.tar.gz", tar_gz(data_entries, epoch)),
            ],
            epoch,
        )
    )
    return target


def write_checksum(ipk, key_path=None):
    """Writes <ipk>.sha256 (sha256sum format) and, with a release key, <ipk>.sha256.sig: the Ed25519 signature over
    exactly the .sha256 file's bytes (64 raw bytes), by the same key that signs the firmware manifest. Returns the paths."""
    ipk = Path(ipk)
    sums = ipk.with_name(ipk.name + ".sha256")
    sums.write_text(f"{hashlib.sha256(ipk.read_bytes()).hexdigest()}  {ipk.name}\n", encoding="utf-8", newline="\n")
    written = [sums]
    if key_path:
        spec = importlib.util.spec_from_file_location("release_sign", REPO / "scripts" / "release-sign.py")
        signer = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(signer)
        sig = sums.with_name(sums.name + ".sig")
        sig.write_bytes(signer.load(Path(key_path)).sign(sums.read_bytes()))
        written.append(sig)
    return written


def main():
    parser = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    parser.add_argument("--dist", default=str(REPO / "site" / "dist"))
    parser.add_argument("--out", default=str(REPO / "dist" / "ipk"))
    parser.add_argument("--version", default=(REPO / "VERSION").read_text(encoding="utf-8").strip())
    parser.add_argument("--key", help="Ed25519 PEM release key to sign the checksum with (or CANARY_RELEASE_KEY)")
    args = parser.parse_args()
    target = build(args.dist, args.out, args.version)
    print(f"built {target} ({target.stat().st_size} bytes)")
    for path in write_checksum(target, args.key or os.environ.get("CANARY_RELEASE_KEY")):
        print(f"wrote {path}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
