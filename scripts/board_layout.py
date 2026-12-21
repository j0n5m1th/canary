"""Where each board's files and build outputs are: the one place the scripts get that from.

A board is a directory src/boards/<id>/ with a board.cmake. src/boards/default_board.txt names the one an
unqualified command is for. Each board builds in its own directory, build/ (build-release/) for the
default and build-<id>/ (build-release-<id>/) for the others, and the build writes
canary-board.json there (the root CMakeLists.txt), so a script asks the build what it produced
instead of knowing board names.
"""

import json
import re
from pathlib import Path

REPO_ROOT = Path(__file__).resolve().parent.parent
BOARDS_DIR = REPO_ROOT / "src" / "boards"
BOARD_JSON = "canary-board.json"
DEV_BUILD_DIR = "build"
RELEASE_BUILD_DIR = "build-release"


TEMPLATE_BOARD = "_template"  # the skeleton for a new board: never built, never listed


def known_boards(boards_dir=BOARDS_DIR):
    """The board ids: every directory under src/boards/ that has a board.cmake, except those starting with _."""
    return sorted(p.parent.name for p in boards_dir.glob("*/board.cmake") if not p.parent.name.startswith("_"))


def default_board(boards_dir=BOARDS_DIR):
    """The board an unqualified command is for (src/boards/default_board.txt)."""
    return (boards_dir / "default_board.txt").read_text(encoding="utf-8").strip()


def board_build_dir(base, board, default=None):
    """`base` itself for the default board, `<base>-<id>` for every other."""
    return Path(base) if board == (default or default_board()) else Path(f"{base}-{board}")


def build_dir_name(board, release, default=None):
    """build/ and build-release/ for the default board, build-<id>/ and build-release-<id>/ for the others."""
    base = RELEASE_BUILD_DIR if release else DEV_BUILD_DIR
    return str(board_build_dir(base, board, default))


def output_name(board, default=None):
    """The firmware's file stem: canary for the default board, canary-<id> for the others."""
    return "canary" if board == (default or default_board()) else f"canary-{board}"


def read_board_json(build_dir):
    """What the build wrote about its board (canary-board.json), or None when there is no build there."""
    path = Path(build_dir) / BOARD_JSON
    try:
        return json.loads(path.read_text(encoding="utf-8"))
    except (OSError, ValueError):
        return None


def board_cmake_value(board, name, boards_dir=BOARDS_DIR):
    """A `set(CANARY_BOARD_<NAME> value)` from src/boards/<id>/board.cmake, as text; None if absent."""
    text = (boards_dir / board / "board.cmake").read_text(encoding="utf-8")
    match = re.search(rf"^set\(CANARY_BOARD_{name}\s+([^\s)]+)\s*\)", text, re.M)
    return match.group(1) if match else None


def board_status(board, boards_dir=BOARDS_DIR):
    """supported or experimental, from board.cmake."""
    return board_cmake_value(board, "STATUS", boards_dir)


def add_board_argument(parser, allow_all=False):
    """--board <id> (default: the default board), shared by the scripts that read a build."""
    boards = known_boards()
    parser.add_argument(
        "--board",
        choices=boards + (["all"] if allow_all else []),
        default=None,
        help=f"Board whose build to use (default: {default_board()}, from src/boards/default_board.txt)."
        + (" 'all' reports every board that is built." if allow_all else ""),
    )
