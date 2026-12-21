#!/usr/bin/env python3
"""Load the latest firmware into a board already in USB BOOTSEL mode.

Looks for a mounted BOOTSEL mass-storage
drive first (Windows: volume label via GetVolumeInformationW; Linux: mount
point named the same; macOS: /Volumes/<label>) -- see bootsel_drive.py's BOOTSEL_VOLUME_LABELS for
why this checks more than one label ("RPI-RP2" for RP2040, "RP2350" for
RP2350 -- this project's pico2 target uses the latter) -- and falls back
to picotool (on PATH, else the pinned version under ~/.pico-sdk) if no drive is mounted.

Board selection: this project builds one firmware image per board, each in its own build
directory (scripts/build.py: build/ for the default board, build-<id>/ for the others), and
`--board <id>` says which one to flash. Without it, a single UF2 on disk is used; if more than one
board has a UF2 the script refuses to guess and asks for --board. Picking "whichever .uf2 has the
newest mtime" once flashed the WRONG board's firmware onto the hardware with no error at all: the
screen stayed blank under an otherwise flawless boot log, since writes to pins the board does not
use fail invisibly. So the UF2's own build directory is also checked: its canary-board.json says
which board it was built for, and a mismatch with --board is refused.
"""

import argparse
import platform
import shutil
import subprocess
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
from bootsel_drive import find_rpi_rp2_drive
from pins import load_pins

import board_layout

RELEASE_DIST_DIR = Path("dist") / "release"


def newest_matching(build_dir, pattern):
    matches = sorted(build_dir.rglob(pattern), key=lambda p: p.stat().st_mtime, reverse=True)
    return matches[0] if matches else None


def build_dir_of(repo_root, board, release):
    base = board_layout.RELEASE_BUILD_DIR if release else board_layout.DEV_BUILD_DIR
    return repo_root / board_layout.board_build_dir(base, board)


def board_uf2(repo_root, board, release):
    """Where a board's UF2 is: its build directory (named by the build's canary-board.json), or the
    staged release directory, which holds every board's side by side."""
    build_dir = build_dir_of(repo_root, board, release)
    info = board_layout.read_board_json(build_dir)
    name = info["output_name"] if info else board_layout.output_name(board)
    return (repo_root / RELEASE_DIST_DIR if release else build_dir) / f"{name}.uf2"


def check_built_for(board, repo_root, release):
    """Refuses a board whose build directory says it was built for another board."""
    info = board_layout.read_board_json(build_dir_of(repo_root, board, release))
    if info is not None and info["id"] != board:
        raise RuntimeError(
            f"this UF2 was built for board {info['id']} (from {board_layout.BOARD_JSON}), you asked for {board}"
        )


def resolve_uf2(repo_root, board, release=False):
    """The UF2 to flash: the asked-for board's, or the only one there is. Raises when there is none,
    or when several boards have one and none was asked for."""
    if board is not None:
        uf2 = board_uf2(repo_root, board, release)
        if not uf2.exists():
            raise RuntimeError(
                f"No {uf2.name} in {uf2.parent.name}/ -- build it first: python scripts/build.py --board {board}"
            )
        check_built_for(board, repo_root, release)
        return uf2

    found = {b: board_uf2(repo_root, b, release) for b in board_layout.known_boards()}
    found = {b: uf2 for b, uf2 in found.items() if uf2.exists()}
    if len(found) > 1:
        listing = ", ".join(f"{b} ({uf2.parent.name}/{uf2.name})" for b, uf2 in sorted(found.items()))
        raise RuntimeError(f"More than one board has a UF2: {listing} -- pass --board to choose one explicitly.")
    return next(iter(found.values()), None)


def find_picotool(home=None, which=shutil.which, system=platform.system, pins=load_pins):
    """picotool on PATH first, then the pinned version's folder under ~/.pico-sdk/picotool/."""
    on_path = which("picotool")
    if on_path:
        return Path(on_path)
    name = "picotool.exe" if system() == "Windows" else "picotool"
    # The version is pinned in versions.env. A missing or unreadable file is not fatal:
    # fall back to whichever version folder the Pico VS Code extension installed (newest name).
    try:
        version = pins().get("PICOTOOL_VERSION")
    except (OSError, ValueError):
        version = None
    root = Path(home or Path.home()) / ".pico-sdk" / "picotool"
    if not version and root.is_dir():
        installed = sorted(p.name for p in root.iterdir() if p.is_dir())
        version = installed[-1] if installed else None
    candidate = root / (version or "unknown") / "picotool" / name
    return candidate if candidate.exists() else None


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    board_layout.add_board_argument(parser)
    parser.add_argument(
        "--release",
        action="store_true",
        help=(
            "Flash the staged release image from dist/release/ (what `build.py --release` "
            "produced) instead of the development build in build/."
        ),
    )
    args = parser.parse_args()

    repo_root = Path(__file__).resolve().parent.parent
    board = args.board

    uf2 = resolve_uf2(repo_root, board, args.release)
    if not uf2:
        where = RELEASE_DIST_DIR if args.release else Path(board_layout.DEV_BUILD_DIR)
        elf = newest_matching(repo_root / where, "*.elf") if (repo_root / where).is_dir() else None
        if not elf:
            raise RuntimeError(f"No firmware artifact found in {where}/. Run the build script first.")
        print(f"No UF2 found; using ELF for debug output: {elf}")
        raise RuntimeError("UF2 not present. Build the project and make sure UF2 generation is enabled.")

    print(f"Flashing {uf2.name}")

    drive = find_rpi_rp2_drive()
    if drive:
        print(f"Detected BOOTSEL mount at {drive}")
        dest = Path(drive) / uf2.name
        shutil.copy(uf2, dest)
        print(f"Firmware copied to {drive}")
        return 0

    picotool = find_picotool()
    if picotool is None:
        raise RuntimeError(
            "picotool not found: put it on PATH or install the pinned version under ~/.pico-sdk/picotool/"
        )

    print("No BOOTSEL drive found; attempting picotool load fallback.", flush=True)
    # -x reboots the board to actually run what was just loaded; without it,
    # picotool writes the flash and leaves the board sitting in BOOTSEL.
    result = subprocess.run([str(picotool), "load", str(uf2), "-f", "-x"])
    return result.returncode


if __name__ == "__main__":
    try:
        sys.exit(main())
    except Exception as exc:  # pragma: no cover - CLI utility
        print(f"ERROR: {exc}", file=sys.stderr)
        sys.exit(1)
