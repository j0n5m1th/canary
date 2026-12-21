#!/usr/bin/env python3
"""Tests for scripts/boot-trace-decode.py, and that its file table matches the sources."""

import importlib.util
import re
import tempfile
import unittest
from pathlib import Path


REPO_ROOT = Path(__file__).resolve().parents[2]
SPEC = importlib.util.spec_from_file_location("boot_trace_decode", REPO_ROOT / "scripts" / "boot-trace-decode.py")
assert SPEC is not None and SPEC.loader is not None
btd = importlib.util.module_from_spec(SPEC)
SPEC.loader.exec_module(btd)


class Decode(unittest.TestCase):
    def test_codes_are_found_in_a_dmesg_line(self):
        self.assertEqual(btd.find_codes("usb 3-1.2: Manufacturer: mk2:260"), [(2, 260)])
        self.assertEqual(btd.find_codes("mk1:5 then mk3:99"), [(1, 5), (3, 99)])
        self.assertEqual(btd.find_codes("Manufacturer: canary"), [])

    def test_a_line_is_shown_with_its_neighbors(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            (root / "src").mkdir()
            (root / "src" / "main.cpp").write_text(
                'one\ntwo\nboot_trace_mark("main loop entered");\nfour\nfive\nsix\n', encoding="utf-8"
            )
            text = btd.describe(3, 3, repo_root=root)
            self.assertIn("mk3:3 = src/main.cpp:3", text)
            self.assertIn('>     3  boot_trace_mark("main loop entered");', text)
            self.assertIn("      1  one", text)
            self.assertIn("      5  five", text)
            self.assertNotIn("six", text)

    def test_an_unknown_file_or_a_line_past_the_end_is_reported_not_raised(self):
        self.assertIn("unknown file number", btd.describe(99, 1))
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            (root / "src").mkdir()
            (root / "src" / "main.cpp").write_text("only one line\n", encoding="utf-8")
            self.assertIn("wrong revision", btd.describe(3, 50, repo_root=root))

    def test_file_3_falls_back_to_its_old_path_for_an_older_revision(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            (root / "canary.cpp").write_text("one\ntwo\nthree\n", encoding="utf-8")
            self.assertIn("mk3:2 = canary.cpp:2", btd.describe(3, 2, repo_root=root))

    def test_main_rejects_text_without_a_code(self):
        self.assertEqual(btd.main(["nothing here"]), 2)


class TableMatchesSources(unittest.TestCase):
    """Each board's file table, the numbers the sources define and the header comment agree."""

    def tables(self):
        return {board: btd.load_files(board) for board in btd.board_layout.known_boards()}

    def test_every_board_has_a_table_with_the_five_files(self):
        for board, files in self.tables().items():
            self.assertEqual([1, 2, 3, 4, 5], sorted(files), board)
            for path in files.values():
                self.assertTrue((REPO_ROOT / path).is_file(), f"{board}: {path} does not exist")

    def test_the_numbers_that_every_board_shares(self):
        for board, files in self.tables().items():
            self.assertEqual("src/main.cpp", files[3], board)
            self.assertEqual("src/boot_sequence.cpp", files[4], board)
            self.assertEqual("src/app_loop_ui.cpp", files[5], board)

    def test_every_file_that_marks_defines_its_number(self):
        for board, files in self.tables().items():
            for number, path in files.items():
                text = (REPO_ROOT / path).read_text(encoding="utf-8", errors="replace")
                if re.search(r"\bboot_trace_mark\(", text):
                    self.assertRegex(text, rf"#define BOOT_TRACE_FILE_ID {number}\b", f"{board}: {path}")

    def test_every_file_that_marks_is_in_a_table(self):
        listed = {path for files in self.tables().values() for path in files.values()}
        sources = []
        for tree in ("src",):
            sources += list((REPO_ROOT / tree).rglob("*.c")) + list((REPO_ROOT / tree).rglob("*.cpp"))
        for source in sources:
            relative = source.relative_to(REPO_ROOT).as_posix()
            if relative in ("src/boot_trace.c",):
                continue  # defines the function; makes no marks
            text = source.read_text(encoding="utf-8", errors="replace")
            if re.search(r"\bboot_trace_mark\(", text):
                self.assertIn(relative, listed, f"{relative} calls boot_trace_mark() but is in no boot_trace_files.txt")

    def test_the_header_comment_names_the_table_and_the_shared_files(self):
        header = (REPO_ROOT / "src" / "boot_trace.h").read_text(encoding="utf-8")
        self.assertIn("src/boards/<id>/boot_trace_files.txt", header)
        for number, path in ((3, "src/main.cpp"), (4, "src/boot_sequence.cpp"), (5, "src/app_loop_ui.cpp")):
            self.assertRegex(header, rf"//\s+{number} = {re.escape(path)}")

    def test_an_unknown_board_has_no_table(self):
        with self.assertRaises(OSError):
            btd.load_files("nosuch")


if __name__ == "__main__":
    unittest.main()
