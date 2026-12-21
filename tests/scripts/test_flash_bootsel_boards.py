#!/usr/bin/env python3
"""Tests for scripts/flash-bootsel.py's choice of image, on fake directory layouts (nothing is flashed)."""

import importlib.util
import json
import sys
import tempfile
import unittest
from pathlib import Path


REPO_ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(REPO_ROOT / "scripts"))
SPEC = importlib.util.spec_from_file_location("flash_bootsel_boards", REPO_ROOT / "scripts" / "flash-bootsel.py")
assert SPEC is not None and SPEC.loader is not None
fb = importlib.util.module_from_spec(SPEC)
SPEC.loader.exec_module(fb)

DEFAULT = fb.board_layout.default_board()
OTHER = next(b for b in fb.board_layout.known_boards() if b != DEFAULT)


class ImageChoice(unittest.TestCase):
    def setUp(self):
        self._tmp = tempfile.TemporaryDirectory()
        self.addCleanup(self._tmp.cleanup)
        self.root = Path(self._tmp.name)

    def build(self, directory, name, board_id=None, with_json=True):
        path = self.root / directory
        path.mkdir(parents=True, exist_ok=True)
        (path / f"{name}.uf2").write_bytes(b"uf2")
        if with_json:
            (path / "canary-board.json").write_text(json.dumps({"id": board_id, "output_name": name}), encoding="utf-8")
        return path / f"{name}.uf2"

    def test_a_single_uf2_is_used_without_asking(self):
        uf2 = self.build("build-" + OTHER, "canary-" + OTHER, OTHER)
        self.assertEqual(uf2, fb.resolve_uf2(self.root, None))

    def test_two_boards_with_a_uf2_need_an_explicit_board(self):
        self.build("build", "canary", DEFAULT)
        self.build("build-" + OTHER, "canary-" + OTHER, OTHER)
        with self.assertRaisesRegex(RuntimeError, "pass --board"):
            fb.resolve_uf2(self.root, None)

    def test_the_board_asked_for_picks_its_own_directory(self):
        first = self.build("build", "canary", DEFAULT)
        second = self.build("build-" + OTHER, "canary-" + OTHER, OTHER)
        self.assertEqual(first, fb.resolve_uf2(self.root, DEFAULT))
        self.assertEqual(second, fb.resolve_uf2(self.root, OTHER))

    def test_a_missing_image_names_the_build_command(self):
        with self.assertRaisesRegex(RuntimeError, f"build.py --board {OTHER}"):
            fb.resolve_uf2(self.root, OTHER)

    def test_a_directory_built_for_another_board_is_refused(self):
        self.build("build-" + OTHER, "canary-" + OTHER, board_id=DEFAULT)
        with self.assertRaisesRegex(RuntimeError, f"built for board {DEFAULT} .*you asked for {OTHER}"):
            fb.resolve_uf2(self.root, OTHER)

    def test_the_release_image_is_taken_from_the_staged_directory(self):
        staged = self.build("dist/release", "canary", with_json=False)
        self.build("build-release", "canary", DEFAULT)
        self.assertEqual(staged, fb.resolve_uf2(self.root, DEFAULT, release=True))


if __name__ == "__main__":
    unittest.main()
