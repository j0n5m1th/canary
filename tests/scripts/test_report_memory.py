#!/usr/bin/env python3
"""Tests for scripts/report-memory.py: which missing ELFs are skipped and which are errors."""

import importlib.util
import tempfile
import unittest
from pathlib import Path


REPO_ROOT = Path(__file__).resolve().parents[2]
SPEC = importlib.util.spec_from_file_location("report_memory", REPO_ROOT / "scripts" / "report-memory.py")
assert SPEC is not None and SPEC.loader is not None
rm = importlib.util.module_from_spec(SPEC)
SPEC.loader.exec_module(rm)


class ShouldSkipTest(unittest.TestCase):
    def setUp(self):
        self._tmp = tempfile.TemporaryDirectory()
        self.addCleanup(self._tmp.cleanup)
        self.dir = Path(self._tmp.name)
        self.default = rm.board_layout.default_board()
        self.other = next(b for b in rm.board_layout.known_boards() if b != self.default)

    def test_a_missing_other_board_is_skipped_for_all(self):
        self.assertTrue(rm.should_skip(self.other, self.dir / "x.elf", True))

    def test_a_missing_default_board_is_never_skipped(self):
        self.assertFalse(rm.should_skip(self.default, self.dir / "canary.elf", True))
        self.assertFalse(rm.should_skip(self.default, self.dir / "canary.elf", False))

    def test_another_board_requested_by_name_still_fails(self):
        self.assertFalse(rm.should_skip(self.other, self.dir / "x.elf", False))

    def test_a_present_other_board_is_reported(self):
        elf = self.dir / "x.elf"
        elf.write_bytes(b"")
        self.assertFalse(rm.should_skip(self.other, elf, True))


class ElfFor(unittest.TestCase):
    def test_the_default_board_is_in_the_given_directory(self):
        default = rm.board_layout.default_board()
        self.assertEqual(Path("nosuch-build") / "canary.elf", rm.elf_for(Path("nosuch-build"), default))

    def test_another_board_has_its_own_directory_and_name(self):
        self.assertEqual(Path("nosuch-build-lcd147") / "canary-lcd147.elf", rm.elf_for(Path("nosuch-build"), "lcd147"))

    def test_the_build_s_own_answer_names_the_file(self):
        with tempfile.TemporaryDirectory() as directory:
            (Path(directory) / "canary-board.json").write_text('{"output_name": "fw"}', encoding="utf-8")
            self.assertEqual(Path(directory) / "fw.elf", rm.elf_for(Path(directory), rm.board_layout.default_board()))


if __name__ == "__main__":
    unittest.main()
