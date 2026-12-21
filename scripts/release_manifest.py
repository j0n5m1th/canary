#!/usr/bin/env python3
"""Turn a release .uf2 into what the web flasher consumes: a raw .bin and a manifest.json.

    python scripts/release_manifest.py [--board amoled164] [--version 1.0.0] [--uf2 dist/release/canary.uf2]
                                       [--out dist/release] [--build-id HEX] [--release-epoch N]

Writes canary-<version>.bin (the image at flash offset 0) and manifest.json (fields in docs/releasing.md,
"The model") next to the UF2.
The file prefix is canary for the default board and canary-<id> for any other (scripts/board_layout.py).
Sign the manifest afterwards with scripts/release-sign.py.

The UF2 is parsed strictly: only RP2350_ARM_S blocks (family 0xe48bff59), contiguous from the
flash base. Anything else is an error, so a wrong-family or gappy image is never published.
"""

import argparse
import hashlib
import json
import struct
import subprocess
import sys
from pathlib import Path
from typing import Optional

sys.path.insert(0, str(Path(__file__).resolve().parent))
import board_layout

# The board a release is for: the web flasher only handles this one (site/src/lib/flasher/manifest.ts).
RELEASE_BOARD = "amoled164"

UF2_MAGIC0, UF2_MAGIC1, UF2_MAGIC_END = 0x0A324655, 0x9E5D5157, 0x0AB16F30
UF2_FLAG_FAMILY = 0x2000
FAMILY_RP2350_ARM_S = 0xE48BFF59
# The SDK prepends one 256-byte block of the "absolute" family at 0x10ffff00 (the RP2350-E10
# erratum workaround: it makes the boot ROM accept the ARM_S blocks that follow). It is not part
# of the flash image and is skipped; any other non-ARM_S block is an error.
FAMILY_ABSOLUTE = 0xE48BFF57
E10_MARKER_ADDR = 0x10FFFF00
XIP_BASE = 0x10000000
SECTOR = 4096
# The last 4 KB of a 4 MB flash is reserved (named "license" in the manifest's preserve list, which
# published manifests already carry): the image may not reach it and the flasher never erases it.
MIN_FLASH_BYTES = 4 * 1024 * 1024
LICENSE_OFFSET = MIN_FLASH_BYTES - SECTOR
# The saved-logs store (src/log_store/log_store_layout.h): everything from 4 MiB to the end of the
# board's flash (CANARY_BOARD_FLASH_BYTES in its board.cmake), up to the most sectors a FAT12 export
# volume can show. The release declares it so the flasher may erase it when the user asks;
# tests/scripts/test_release_manifest.py keeps these in step with the firmware.
LOG_REGION_OFFSET = 4 * 1024 * 1024
LOG_REGION_MAX_SECTORS = 4084


def log_region_bytes(flash_bytes: int) -> int:
    """Size of the saved-logs region of a flash of this size (0: none, a flash of 4 MiB or less)."""
    if flash_bytes <= LOG_REGION_OFFSET:
        return 0
    return min((flash_bytes - LOG_REGION_OFFSET) // SECTOR, LOG_REGION_MAX_SECTORS) * SECTOR


def board_flash_bytes(board: str) -> int:
    """The board's real flash size, from its board.cmake (the same value the build records in canary-board.json)."""
    value = board_layout.board_cmake_value(board, "FLASH_BYTES")
    if value is None:
        raise ValueError(f"src/boards/{board}/board.cmake has no CANARY_BOARD_FLASH_BYTES")
    return int(value)


def uf2_to_bin(data: bytes) -> bytes:
    """Flat image from XIP_BASE; raises ValueError on anything but one contiguous flash image."""
    if len(data) == 0 or len(data) % 512:
        raise ValueError("UF2 size is not a multiple of 512 bytes")
    chunks = {}
    for i in range(0, len(data), 512):
        m0, m1, flags, addr, size, _num, _total, family = struct.unpack_from("<8I", data, i)
        if m0 != UF2_MAGIC0 or m1 != UF2_MAGIC1 or struct.unpack_from("<I", data, i + 508)[0] != UF2_MAGIC_END:
            raise ValueError(f"block {i // 512}: bad UF2 magic")
        if flags & UF2_FLAG_FAMILY and family == FAMILY_ABSOLUTE and addr == E10_MARKER_ADDR and size == 256:
            continue
        if not flags & UF2_FLAG_FAMILY or family != FAMILY_RP2350_ARM_S:
            raise ValueError(f"block {i // 512}: not family RP2350_ARM_S (0x{family:08x})")
        if size > 476 or addr < XIP_BASE:
            raise ValueError(f"block {i // 512}: payload outside flash (addr 0x{addr:08x}, size {size})")
        chunks[addr - XIP_BASE] = data[i + 32 : i + 32 + size]
    image = bytearray()
    for offset in sorted(chunks):
        if offset != len(image):
            raise ValueError(f"image is not contiguous from the flash base (gap at 0x{len(image):x})")
        image += chunks[offset]
    return bytes(image)


def git_sha(repo_root: Path) -> str:
    try:
        return subprocess.check_output(["git", "rev-parse", "HEAD"], cwd=repo_root, text=True).strip()
    except Exception:
        return "unknown"


def read_version(repo_root: Path) -> str:
    """The firmware version: the repo-root VERSION file (CMake reads the same one)."""
    return (repo_root / "VERSION").read_text().strip()


def make_manifest(
    image: bytes,
    version: str,
    git: str,
    build_id,
    release_epoch,
    board: str = RELEASE_BOARD,
    flash_bytes: Optional[int] = None,
) -> dict:
    region = log_region_bytes(flash_bytes if flash_bytes is not None else board_flash_bytes(board))
    return {
        "schema": 1,
        "product": "display",
        "board_target": board,
        "version": version,
        "release_epoch": release_epoch,
        "git_sha": git,
        "build_id": build_id,
        "file": f"{board_layout.output_name(board)}-{version}.bin",
        "size": len(image),
        "sha256": hashlib.sha256(image).hexdigest(),
        "flash_offset": 0,
        "preserve": [{"name": "license", "offset": LICENSE_OFFSET, "length": SECTOR}],
        "erasable": [{"name": "saved-logs", "offset": LOG_REGION_OFFSET, "length": region}] if region else [],
        "min_flash_bytes": MIN_FLASH_BYTES,
        "uf2_family": "RP2350_ARM_S",
    }


def main():
    repo = Path(__file__).resolve().parent.parent
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--board", default=RELEASE_BOARD, choices=board_layout.known_boards())
    ap.add_argument("--version", default=None, help="default: the repo-root VERSION file")
    ap.add_argument("--uf2", type=Path, default=None, help="default: dist/release/<canary or canary-<id>>.uf2")
    ap.add_argument("--out", type=Path, default=None, help="default: the UF2's directory")
    ap.add_argument("--build-id", default=None, help="hex GNU build-id (null when not given)")
    ap.add_argument("--release-epoch", type=int, default=None, help="monotonic release number (RELEASE_EPOCH)")
    args = ap.parse_args()
    version = args.version or read_version(repo)
    uf2 = args.uf2 or repo / "dist" / "release" / f"{board_layout.output_name(args.board)}.uf2"
    out = args.out or uf2.parent
    image = uf2_to_bin(uf2.read_bytes())
    if len(image) > LICENSE_OFFSET:
        sys.exit(f"image ({len(image)} B) reaches the license sector at 0x{LICENSE_OFFSET:x}")
    manifest = make_manifest(image, version, git_sha(repo), args.build_id, args.release_epoch, args.board)
    out.mkdir(parents=True, exist_ok=True)
    (out / manifest["file"]).write_bytes(image)
    # Compact, sorted, no trailing newline: the signature covers exactly these bytes.
    (out / "manifest.json").write_bytes(json.dumps(manifest, sort_keys=True, separators=(",", ":")).encode())
    print(f"wrote {out / manifest['file']} ({len(image)} B) and manifest.json")


if __name__ == "__main__":
    main()
