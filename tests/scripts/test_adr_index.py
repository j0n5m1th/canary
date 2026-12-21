#!/usr/bin/env python3
"""docs/adr/README.md lists every decision record, in order, and the paths the records cite exist."""

import re
import subprocess
import unittest
from pathlib import Path

REPO_ROOT = Path(__file__).resolve().parents[2]
ADR_DIR = REPO_ROOT / "docs" / "adr"
ROW = re.compile(r"^\|\s*\[(\d{4})\]\(([^)]+)\)\s*\|\s*([^|]+?)\s*\|", re.M)


class AdrIndex(unittest.TestCase):
    def test_index_lists_every_record_in_order(self):
        records = sorted(p.name for p in ADR_DIR.glob("[0-9][0-9][0-9][0-9]-*.md"))
        rows = ROW.findall((ADR_DIR / "README.md").read_text(encoding="utf-8"))
        self.assertEqual(records, [target for _number, target, _title in rows])
        numbers = [int(number) for number, _target, _title in rows]
        self.assertEqual(list(range(1, len(numbers) + 1)), numbers, "numbers must be 1, 2, 3, ...")
        for number, target, _title in rows:
            self.assertTrue(target.startswith(number + "-"), f"{target} is listed as {number}")

    def test_index_titles_match_the_records(self):
        rows = ROW.findall((ADR_DIR / "README.md").read_text(encoding="utf-8"))
        for _number, target, title in rows:
            first = (ADR_DIR / target).read_text(encoding="utf-8").splitlines()[0]
            self.assertEqual("# " + title, first, f"{target}: the index title differs")


PATH_TOKEN = re.compile(r"`([^`\n]+)`")
REPO_DIRS = ("src/", "docs/", "tests/", "scripts/", "tools/", "site/", "ld/", "cmake/")
FILE_EXTENSIONS = (".c", ".cpp", ".h", ".py", ".md", ".json", ".txt", ".cmake")


class AdrPaths(unittest.TestCase):
    def test_paths_the_records_cite_exist(self):
        tracked = subprocess.check_output(["git", "ls-files"], cwd=REPO_ROOT, text=True).split("\n")
        names = {path.rsplit("/", 1)[-1] for path in tracked}
        missing = []
        for record in sorted(ADR_DIR.glob("[0-9][0-9][0-9][0-9]-*.md")):
            for token in PATH_TOKEN.findall(record.read_text(encoding="utf-8")):
                if token.startswith(REPO_DIRS):
                    # Up to a placeholder or glob, and without a trailing sentence mark.
                    prefix = re.split(r"[<*{]", token)[0].split()[0].rstrip(".,;:)")
                    if not any(path.startswith(prefix) for path in tracked):
                        missing.append(f"{record.name}: {token}")
                elif token.endswith(FILE_EXTENSIONS) and "/" not in token and " " not in token:
                    if token not in names:
                        missing.append(f"{record.name}: {token}")
        self.assertEqual([], missing, "an ADR cites a file the repo does not have")


if __name__ == "__main__":
    unittest.main()
