#!/usr/bin/env python3
"""Turns a release board's boot-trace code back into the source line it came from.

A release image (scripts/build.py --release) carries no boot-trace label text. When the board
hangs and the watchdog reboots it, the last checkpoint it reached is reported through the USB
manufacturer string -- in the host's own `dmesg` -- as "mk<file>:<line>" (src/boot_trace.h). The
file number says which source file the mark is in, and the line is the line of the
boot_trace_mark("...") call, whose label text is the label a dev build would have shown.

The line numbers belong to the revision the release was built from, so decode against that
revision: pass --rev (a git tag or commit) to read the files as of that revision, or omit it
to read the working tree.

The file numbers are listed per board in src/boards/<id>/boot_trace_files.txt; --board picks the
board the release was built for (default: src/boards/default_board.txt).

Usage:
    boot-trace-decode.py mk2:260
    boot-trace-decode.py "usb 3-1.2: Manufacturer: mk2:260" --rev v1.4.0
"""

import argparse
import re
import subprocess
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import board_layout

REPO_ROOT = Path(__file__).resolve().parent.parent
TABLE_FILE = "boot_trace_files.txt"

# Where a file number lived in releases built before it moved, so an old image still decodes.
LEGACY_FILES = {1: "src/board/board_amoled164.cpp", 3: "canary.cpp"}

CODE = re.compile(r"mk(\d+):(\d+)")


def load_files(board=None, boards_dir=board_layout.BOARDS_DIR):
    """{file number: source path} from src/boards/<id>/boot_trace_files.txt ("<number>=<path>" lines)."""
    path = boards_dir / (board or board_layout.default_board(boards_dir)) / TABLE_FILE
    files = {}
    for line in path.read_text(encoding="utf-8").splitlines():
        line = line.strip()
        if line and not line.startswith("#"):
            number, _, source = line.partition("=")
            files[int(number)] = source.strip()
    return files


def find_codes(text):
    """Every (file_number, line) pair named in text, in order."""
    return [(int(file_number), int(line)) for file_number, line in CODE.findall(text)]


def read_source(path, rev=None, repo_root=REPO_ROOT):
    """The lines of a repo file in the working tree, or as of git revision `rev`."""
    if rev is None:
        return (repo_root / path).read_text(encoding="utf-8", errors="replace").splitlines()
    result = subprocess.run(
        ["git", "-C", str(repo_root), "show", f"{rev}:{path}"],
        capture_output=True,
        text=True,
        encoding="utf-8",
        errors="replace",
    )
    if result.returncode != 0:
        raise RuntimeError(f"cannot read {path} at {rev}: {result.stderr.strip()}")
    return result.stdout.splitlines()


def describe(file_number, line, rev=None, repo_root=REPO_ROOT, context=2, board=None):
    """A readable description of one code: the file, the line, and the lines around it."""
    files = load_files(board)
    path = files.get(file_number)
    if path is None:
        return f"mk{file_number}:{line}: unknown file number {file_number} (known: {sorted(files)})"
    try:
        lines = read_source(path, rev, repo_root)
    except (OSError, RuntimeError):
        if file_number not in LEGACY_FILES:
            raise
        path = LEGACY_FILES[file_number]
        lines = read_source(path, rev, repo_root)
    if not 1 <= line <= len(lines):
        return f"mk{file_number}:{line}: {path} has only {len(lines)} lines -- wrong revision?"
    first = max(1, line - context)
    last = min(len(lines), line + context)
    shown = [f"{'>' if number == line else ' '} {number:5d}  {lines[number - 1]}" for number in range(first, last + 1)]
    return "\n".join([f"mk{file_number}:{line} = {path}:{line}"] + shown)


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("text", help='a code such as "mk2:260", or any text containing one (a dmesg line)')
    board_layout.add_board_argument(parser)
    parser.add_argument("--rev", help="git revision the release was built from (default: the working tree)")
    args = parser.parse_args(argv)
    codes = find_codes(args.text)
    if not codes:
        print("no boot-trace code (mk<file>:<line>) in the text", file=sys.stderr)
        return 2
    try:
        for file_number, line in codes:
            print(describe(file_number, line, args.rev, board=args.board))
    except (OSError, RuntimeError) as error:
        print(f"boot-trace-decode: {error}", file=sys.stderr)
        return 2
    return 0


if __name__ == "__main__":
    sys.exit(main())
