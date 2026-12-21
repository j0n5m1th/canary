#!/usr/bin/env python3
"""Stages the REAL web flasher + page builder site for the promo recordings.

    python tools/promo/web/stage_site.py            # -> build/promo/site/

What it makes (nothing here is a mock-up of the pages themselves):

* the site as shipped: `node site/build.mjs` (the page, the page builder and its WebAssembly module),
* a release for the flasher page to download: the newest release image in dist/release/ turned into a
  `.bin` + `manifest.json` (scripts/release_manifest.py) and signed (scripts/release-sign.py) with a
  THROWAWAY Ed25519 key made here, outside the repository, and thrown away with the temp directory; the
  site's release-config.json is pointed at that key's public half. The page therefore does its real work:
  download, signature check, size check, erase, write, verify. The real release key is never touched.

The only stand-in is the USB device the recording script gives the page (record.mjs), because a headless
browser cannot see a board.
"""

import json
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path

REPO = Path(__file__).resolve().parents[3]
OUT = REPO / "build" / "promo" / "site"


def run(*cmd, **kw):
    print("  $", " ".join(str(c) for c in cmd))
    return subprocess.run([str(c) for c in cmd], check=True, text=True, capture_output=True, **kw).stdout


def main():
    uf2 = REPO / "dist" / "release" / "canary.uf2"
    if not uf2.is_file():
        sys.exit(f"no release image at {uf2}: run `python scripts/build.py --release` first")
    version = (REPO / "VERSION").read_text().strip()

    if OUT.exists():
        shutil.rmtree(OUT)
    run("node", REPO / "site" / "build.mjs", "--out", OUT, cwd=REPO / "site")
    # The flasher's own PICOBOOT simulator, which usb_mock.js imports as /transport_mock.js (not part of the site).
    esbuild = REPO / "site" / "node_modules" / ".bin" / ("esbuild.cmd" if sys.platform == "win32" else "esbuild")
    run(
        esbuild,
        REPO / "site" / "src" / "lib" / "flasher" / "transport_mock.ts",
        "--bundle",
        "--format=esm",
        f"--outfile={OUT / 'transport_mock.js'}",
    )

    with tempfile.TemporaryDirectory(prefix="promo-release-") as tmp:
        tmp = Path(tmp)
        key = tmp / "throwaway-release-key.pem"
        printed = run(sys.executable, REPO / "scripts" / "release-sign.py", "--generate-key", key)
        release = OUT / "releases" / "latest"
        release.mkdir(parents=True)
        run(
            sys.executable,
            REPO / "scripts" / "release_manifest.py",
            "--version",
            version,
            "--uf2",
            uf2,
            "--out",
            release,
        )
        out = run(
            sys.executable, REPO / "scripts" / "release-sign.py", "--manifest", release / "manifest.json", "--key", key
        )
        public = None
        for text in (printed, out):
            for token in text.split():
                if len(token) == 64 and all(c in "0123456789abcdef" for c in token.lower()):
                    public = token
        if public is None:
            sys.exit("could not read the throwaway public key from release-sign.py's output:\n" + printed + out)
    # release_manifest.py also leaves a copy of the UF2 name nowhere; keep only what the page fetches.
    config = {"publicKey": public, "releaseBase": "releases/latest/"}
    (OUT / "release-config.json").write_text(json.dumps(config, indent=2) + "\n")
    print(f"staged {OUT} (release {version}, throwaway key {public[:12]}...)")


if __name__ == "__main__":
    main()
