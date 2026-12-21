#!/usr/bin/env python3
"""src/boards/_template/ stays in step with the board interface and is never mistaken for a board.

A new field in BoardInfo, a new canary_board_* function or a new variable in the board.cmake
contract has to reach the skeleton, or the page that tells people to copy it lies.
"""

import re
import sys
import tempfile
import unittest
from pathlib import Path

REPO_ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(REPO_ROOT / "scripts"))
import board_layout  # noqa: E402

TEMPLATE = REPO_ROOT / "src" / "boards" / board_layout.TEMPLATE_BOARD
OPTIONAL_VARIABLES = ["PIO_HEADERS", "LIBRARIES", "DEFINITIONS", "INCLUDE_DIRS"]


def read(path):
    return path.read_text(encoding="utf-8")


def without_line_comments(text):
    return re.sub(r"//[^\n]*", "", text)


class BoardTemplate(unittest.TestCase):
    def test_it_is_not_a_board(self):
        self.assertTrue((TEMPLATE / "board.cmake").is_file())
        self.assertNotIn(board_layout.TEMPLATE_BOARD, board_layout.known_boards())

    def test_a_directory_starting_with_an_underscore_is_skipped(self):
        with tempfile.TemporaryDirectory() as directory:
            for name in ("real", "_skeleton"):
                (Path(directory) / name).mkdir()
                (Path(directory) / name / "board.cmake").write_text("", encoding="utf-8")
            self.assertEqual(["real"], board_layout.known_boards(Path(directory)))

    def test_building_it_stops_with_copy_me(self):
        code = [line for line in read(TEMPLATE / "board.cmake").splitlines() if line and not line.startswith("#")]
        self.assertRegex(code[0], r'^message\(FATAL_ERROR ".*copy me')

    def test_board_config_describes_every_boardinfo_field(self):
        struct = without_line_comments(read(REPO_ROOT / "src" / "board" / "board_info_types.h"))
        body = re.search(r"struct BoardInfo \{(.*?)\n\};", struct, re.S).group(1)
        names = []
        for declaration in body.split(";"):
            if declaration.strip():
                names += [re.findall(r"\w+", part)[-1] for part in declaration.split(",")]
        self.assertGreaterEqual(len(names), 10)
        config = read(TEMPLATE / "board_config.h")
        for name in names:
            self.assertRegex(config, rf"//[^\n]*\b{name}\b", f"board_config.h does not describe {name}")
        initializers = re.search(r"kBoardInfo = \{(.*?)\n\};", config, re.S).group(1)
        values = [v for v in without_line_comments(initializers).split(",") if v.strip()]
        self.assertEqual(len(names), len(values), "one initializer per BoardInfo field, in order")

    def test_board_cpp_defines_every_board_function(self):
        declared = set(re.findall(r"\bcanary_board_\w+(?=\()", read(REPO_ROOT / "src" / "board" / "board.h")))
        self.assertGreaterEqual(len(declared), 10)
        template = read(TEMPLATE / "board_template.cpp")
        missing = [n for n in sorted(declared) if not re.search(rf"(?m)^[^\n/]*\b{n}\([^;]*\{{", template)]
        self.assertEqual([], missing, "src/boards/_template/board_template.cpp lacks these board.h functions")

    def test_board_cmake_sets_every_variable_the_root_file_uses(self):
        root = read(REPO_ROOT / "CMakeLists.txt")
        required = re.search(r"foreach\(required ([^)]*)\)", root).group(1).split()
        template = read(TEMPLATE / "board.cmake")
        for name in required + OPTIONAL_VARIABLES:
            self.assertRegex(template, rf"(?m)^set\(CANARY_BOARD_{name}\b", f"board.cmake does not set {name}")
        for name in re.findall(r"if \(CANARY_BOARD_([A-Z_]+)\)", root):
            self.assertIn(name, OPTIONAL_VARIABLES + required)

    def test_every_board_has_the_files_the_template_has(self):
        for board in board_layout.known_boards():
            directory = REPO_ROOT / "src" / "boards" / board
            for item in TEMPLATE.iterdir():
                if item.suffix == ".cpp":
                    self.assertTrue(list(directory.glob("board_*.cpp")), board)
                else:
                    self.assertTrue((directory / item.name).is_file(), f"{board}/{item.name}")


if __name__ == "__main__":
    unittest.main()
