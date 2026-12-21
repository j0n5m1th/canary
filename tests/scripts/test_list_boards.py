#!/usr/bin/env python3
"""Tests for scripts/list-boards.py, which feeds CI's board matrix."""

import importlib.util
import json
import os
import tempfile
import unittest
from pathlib import Path


REPO_ROOT = Path(__file__).resolve().parents[2]
SPEC = importlib.util.spec_from_file_location("list_boards", REPO_ROOT / "scripts" / "list-boards.py")
assert SPEC is not None and SPEC.loader is not None
lb = importlib.util.module_from_spec(SPEC)
SPEC.loader.exec_module(lb)


class BoardList(unittest.TestCase):
    def test_every_board_is_listed_with_a_valid_status(self):
        boards = lb.board_list()
        self.assertEqual(lb.board_layout.known_boards(), [b["id"] for b in boards])
        for board in boards:
            self.assertIn(board["status"], lb.STATUSES)

    def test_the_default_board_is_supported(self):
        by_id = {b["id"]: b["status"] for b in lb.board_list()}
        self.assertEqual("supported", by_id[lb.board_layout.default_board()])

    def test_a_board_with_no_status_is_refused(self):
        with tempfile.TemporaryDirectory() as directory:
            board = Path(directory) / "x"
            board.mkdir()
            (board / "board.cmake").write_text("set(CANARY_BOARD_FLASH_BYTES 1)\n", encoding="utf-8")
            with self.assertRaisesRegex(ValueError, "CANARY_BOARD_STATUS"):
                lb.board_list(Path(directory))

    def test_github_output_appends_both_lists(self):
        with tempfile.TemporaryDirectory() as directory:
            out = Path(directory) / "out.txt"
            out.write_bytes(b"earlier=1\n")
            old = os.environ.get("GITHUB_OUTPUT")
            os.environ["GITHUB_OUTPUT"] = str(out)
            try:
                self.assertEqual(0, lb.main(["--github-output"]))
            finally:
                if old is None:
                    del os.environ["GITHUB_OUTPUT"]
                else:
                    os.environ["GITHUB_OUTPUT"] = old
            lines = out.read_bytes().decode("utf-8").split("\n")
        self.assertEqual("earlier=1", lines[0])
        self.assertEqual(["", 4], [lines[-1], len(lines)])
        for status in lb.STATUSES:
            line = next(l for l in lines if l.startswith(status + "="))
            self.assertEqual(
                [b["id"] for b in lb.board_list() if b["status"] == status], json.loads(line.split("=", 1)[1])
            )


if __name__ == "__main__":
    unittest.main()
