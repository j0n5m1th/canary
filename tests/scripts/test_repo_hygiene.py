#!/usr/bin/env python3
"""Hygiene test: no personal paths or team identifiers in tracked files."""

import re
import subprocess
import unittest
from pathlib import Path

REPO_ROOT = Path(__file__).resolve().parents[2]

# Skipped wholesale: generated or third-party content, and the files that hold these patterns on
# purpose (the release-image path-leak scanner and its test samples, and this test).
# hardware/ holds CAD exports (STEP): numbered geometry entities, where a team number is just an id.
SKIP_PREFIXES = ("vendor/", "hardware/")
SKIP_FILES = {
    "site/package-lock.json",
    "scripts/check-release-image.py",
    "tests/scripts/test_release_image.py",
    "tests/scripts/test_repo_hygiene.py",
}

RULES = [
    (
        "a Windows user-profile path",
        re.compile(r"[A-Za-z]:[\\/]+Users[\\/]+(?!Public\b)[^\\/\s\"']+", re.IGNORECASE),
    ),
    ("a macOS home path", re.compile(r"/Users/(?!Shared/)[A-Za-z0-9_.\-]+/")),
    ("a Linux home path", re.compile(r"/home/(?!runner/|systemcore/)[A-Za-z0-9_.\-]+/")),
    ("a team identifier", re.compile(r"10\.19\.87|FRC-1987|(?<![0-9A-Za-z])5427(?![0-9A-Za-z])")),
]


def tracked_files():
    out = subprocess.run(["git", "ls-files", "-z"], cwd=REPO_ROOT, capture_output=True, check=True).stdout.decode(
        "utf-8", errors="replace"
    )
    return [name for name in out.split("\0") if name]


def is_skipped(rel):
    return rel in SKIP_FILES or rel.startswith(SKIP_PREFIXES)


def read_text(path):
    """The file's text, or None for a missing (deleted in the working tree) or binary file."""
    try:
        data = path.read_bytes()
    except OSError:
        return None
    if b"\0" in data[:8192]:
        return None
    return data.decode("utf-8", errors="replace")


class RepoHygieneTest(unittest.TestCase):
    def test_no_personal_paths_or_team_identifiers(self):
        hits = []
        for rel in tracked_files():
            if is_skipped(rel):
                continue
            text = read_text(REPO_ROOT / rel)
            if text is None:
                continue
            for line_no, line in enumerate(text.splitlines(), 1):
                for label, pattern in RULES:
                    if pattern.search(line):
                        hits.append(f"  {rel}:{line_no}: {label}")
        if hits:
            self.fail(
                "Personal paths or team identifiers in tracked files (use ~/..., $HOME, 10.TE.AM.x, "
                "FRC-TEAM-test):\n" + "\n".join(hits)
            )


if __name__ == "__main__":
    unittest.main()
