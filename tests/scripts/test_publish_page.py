#!/usr/bin/env python3
"""scripts/publish-page.py's offline checks: it must accept exactly the pages the board accepts
(the shared corpus in tests/data/pages) and every example page, and name the problem otherwise."""

import importlib.util
import json
import subprocess
import sys
import unittest
from pathlib import Path

REPO_ROOT = Path(__file__).resolve().parents[2]
SCRIPT = REPO_ROOT / "scripts" / "publish-page.py"
CORPUS = REPO_ROOT / "tests" / "data" / "pages"
EXAMPLES = REPO_ROOT / "examples" / "pages"

SPEC = importlib.util.spec_from_file_location("publish_page", SCRIPT)
assert SPEC is not None and SPEC.loader is not None
publish = importlib.util.module_from_spec(SPEC)
SPEC.loader.exec_module(publish)


class CorpusTests(unittest.TestCase):
    def test_every_valid_page_is_accepted(self):
        for path in sorted((CORPUS / "valid").glob("*.json")):
            with self.subTest(path.name):
                self.assertEqual(publish.check_page_bytes(path.read_bytes()), [])

    def test_every_invalid_page_is_rejected(self):
        for path in sorted((CORPUS / "invalid").glob("*.json")):
            with self.subTest(path.name):
                self.assertTrue(publish.check_page_bytes(path.read_bytes()), "accepted")

    def test_the_example_pages_are_valid(self):
        pages = sorted(EXAMPLES.glob("*.json"))
        self.assertTrue(pages)
        for path in pages:
            with self.subTest(path.name):
                self.assertEqual(publish.check_file(path, path.stem), [])


class KeyTests(unittest.TestCase):
    def test_keys_the_board_refuses(self):
        for key in ["", "a/b", "Cam:front", "Pre-Match", "diagnostics", "x" * 32, 'a"b']:
            with self.subTest(key=key):
                self.assertTrue(publish.check_key(key))

    def test_keys_the_board_takes(self):
        for key in ["Shot", "my page", "x" * 31, "Auto-2"]:
            with self.subTest(key=key):
                self.assertEqual(publish.check_key(key), [])


class ReportTests(unittest.TestCase):
    def test_a_problem_names_its_path(self):
        page = json.loads((EXAMPLES / "CanDemo.json").read_text(encoding="utf-8"))
        page["widgets"][0]["landscape"]["size"][0] = 9
        problems = publish.check_page_bytes(json.dumps(page).encode("utf-8"))
        self.assertTrue(any("size" in path for path, _ in problems), problems)

    def test_a_page_over_the_size_limit_is_refused(self):
        problems = publish.check_page_bytes(b" " * (publish.MAX_BYTES + 1))
        self.assertEqual(problems[0][0], "(root)")

    def test_check_runs_offline_and_sets_the_exit_code(self):
        good = subprocess.run(
            [sys.executable, str(SCRIPT), "--check", str(EXAMPLES / "CanDemo.json")], capture_output=True, text=True
        )
        self.assertEqual(good.returncode, 0, good.stdout + good.stderr)
        bad = next((CORPUS / "invalid").glob("*.json"))
        result = subprocess.run([sys.executable, str(SCRIPT), "--check", str(bad)], capture_output=True, text=True)
        self.assertNotEqual(result.returncode, 0)
        self.assertIn(bad.name, result.stdout + result.stderr)


if __name__ == "__main__":
    unittest.main()
