#!/usr/bin/env python3
"""Tests for scripts/build.py's board selection: ids and directories."""

import importlib.util
import sys
import unittest
from pathlib import Path


REPO_ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(REPO_ROOT / "scripts"))
SPEC = importlib.util.spec_from_file_location("canary_build", REPO_ROOT / "scripts" / "build.py")
assert SPEC is not None and SPEC.loader is not None
build = importlib.util.module_from_spec(SPEC)
SPEC.loader.exec_module(build)


def boards_for(*flags):
    parser = build.build_parser()
    return build.selected_boards(parser.parse_args(list(flags)))


class BoardSelection(unittest.TestCase):
    def test_boards_are_the_directories_with_a_board_cmake(self):
        self.assertEqual(
            sorted(
                p.parent.name
                for p in (REPO_ROOT / "src" / "boards").glob("*/board.cmake")
                if not p.parent.name.startswith("_")
            ),
            build.known_boards(),
        )

    def test_the_template_is_accepted_so_cmake_can_say_copy_me(self):
        self.assertEqual(["_template"], boards_for("--board", "_template"))
        self.assertNotIn("_template", build.known_boards())

    def test_the_default_board_exists(self):
        self.assertIn(build.default_board(), build.known_boards())

    def test_default_board_builds_in_the_plain_directories(self):
        default = build.default_board()
        self.assertEqual("build", build.build_dir_name(default, False))
        self.assertEqual("build-release", build.build_dir_name(default, True))

    def test_other_boards_get_their_own_directories(self):
        self.assertEqual("build-lcd147", build.build_dir_name("lcd147", False, default="amoled164"))
        self.assertEqual("build-release-lcd147", build.build_dir_name("lcd147", True, default="amoled164"))

    def test_no_flags_builds_the_default_board(self):
        self.assertEqual([build.default_board()], boards_for())

    def test_board_all_builds_every_board(self):
        self.assertEqual(build.known_boards(), boards_for("--board", "all"))

    def test_the_old_target_spelling_is_gone(self):
        with self.assertRaises(SystemExit):
            boards_for("--target", "canary")

    def test_an_unknown_board_is_refused(self):
        with self.assertRaises(SystemExit):
            boards_for("--board", "nosuch")


if __name__ == "__main__":
    unittest.main()
