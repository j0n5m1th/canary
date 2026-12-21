#!/usr/bin/env python3
"""List the boards (src/boards/*/board.cmake) as JSON, for CI to build a matrix from.

    python scripts/list-boards.py                      # [{"id": ..., "status": ...}, ...]
    python scripts/list-boards.py --status supported   # ["amoled164"]: just the ids with that status
    python scripts/list-boards.py --github-output      # append supported=[...] and experimental=[...] to $GITHUB_OUTPUT

A board's status is CANARY_BOARD_STATUS in its board.cmake: supported (built, release-built and
checked on every change) or experimental (only build-checked, allowed to fail). Nothing here touches
the network or a build directory.
"""

import argparse
import json
import os
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import board_layout

STATUSES = ("supported", "experimental")


def board_list(boards_dir=board_layout.BOARDS_DIR):
    """[{"id", "status"}] for every board, sorted by id. A missing or unknown status is an error."""
    boards = []
    for board in board_layout.known_boards(boards_dir):
        status = board_layout.board_status(board, boards_dir)
        if status not in STATUSES:
            raise ValueError(
                f"src/boards/{board}/board.cmake: CANARY_BOARD_STATUS must be one of {STATUSES}, not {status!r}"
            )
        boards.append({"id": board, "status": status})
    return boards


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--status", choices=STATUSES, help="print only the ids of boards with this status")
    parser.add_argument(
        "--github-output",
        action="store_true",
        help="append supported=<json> and experimental=<json> to the file $GITHUB_OUTPUT names (a CI step "
        "without a shell script)",
    )
    args = parser.parse_args(argv)
    try:
        boards = board_list()
    except (OSError, ValueError) as error:
        print(f"list-boards: {error}", file=sys.stderr)
        return 1
    if args.github_output:
        path = os.environ.get("GITHUB_OUTPUT")
        if not path:
            print("list-boards: --github-output needs the GITHUB_OUTPUT environment variable", file=sys.stderr)
            return 1
        with open(path, "a", encoding="utf-8", newline="\n") as out:
            for status in STATUSES:
                ids = [b["id"] for b in boards if b["status"] == status]
                out.write(f"{status}={json.dumps(ids, separators=(',', ':'))}\n")
        return 0
    result = [b["id"] for b in boards if b["status"] == args.status] if args.status else boards
    print(json.dumps(result, separators=(",", ":")))
    return 0


if __name__ == "__main__":
    sys.exit(main())
