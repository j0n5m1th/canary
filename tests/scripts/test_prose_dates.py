#!/usr/bin/env python3
"""Docs describe what is true now; dated stories go in the changelog or the savings log.

A sentence like "on 2026-11-20 we measured ..." is history, and prose that keeps history gets long
and goes stale (a headroom bullet in CLAUDE.md once held a whole dated changelog). This test counts
ISO dates (YYYY-MM-DD) in tracked Markdown and fails when a file has more than it had when the check
was added. It is a ratchet: write the fact without the date, or put the dated entry where history
belongs, and the count goes down. If a date is genuinely needed, raise that file's number in BASELINE
in the same change and say why in the commit.

Exempt: CHANGELOG.md, notes/ (investigation notes are dated by nature) and the savings log in
docs/internals/memory.md.
"""

import re
import subprocess
import unittest
from pathlib import Path

REPO_ROOT = Path(__file__).resolve().parents[2]
DATE = re.compile(r"\b20\d\d-[01]\d-[0-3]\d\b")
EXEMPT_FILES = {"CHANGELOG.md", "docs/internals/memory.md"}
EXEMPT_PREFIXES = ("notes/", "site/node_modules/")

# Dated lines per file when this check was added. A file not listed may have none.
BASELINE = {
    "ROADMAP.md": 7,
    "docs/releasing.md": 5,
    "docs/internals/gotchas.md": 3,
    "docs/nt4-api.md": 0,
    "docs/internals/scripts-reference.md": 1,
    "docs/internals/adding-a-board.md": 1,
    "docs/architecture.md": 1,
    "CLAUDE.md": 1,
    ".claude/skills/canary-scripts/SKILL.md": 1,
    ".claude/skills/canary-release/SKILL.md": 1,
}


def tracked_markdown():
    out = subprocess.check_output(["git", "ls-files", "*.md"], cwd=REPO_ROOT, text=True)
    for rel in out.splitlines():
        if rel in EXEMPT_FILES or rel.startswith(EXEMPT_PREFIXES):
            continue
        if (REPO_ROOT / rel).is_file():
            yield rel


class ProseDates(unittest.TestCase):
    def test_dated_lines_do_not_grow(self):
        grown = []
        for rel in tracked_markdown():
            text = (REPO_ROOT / rel).read_text(encoding="utf-8")
            count = sum(1 for line in text.splitlines() if DATE.search(line))
            allowed = BASELINE.get(rel, 0)
            if count > allowed:
                grown.append(f"{rel}: {count} dated lines, baseline {allowed}")
        self.assertEqual(
            [],
            grown,
            "dated sentences crept into prose; drop the date or put the entry in "
            "CHANGELOG.md / the savings log in docs/internals/memory.md",
        )


if __name__ == "__main__":
    unittest.main()
