#!/usr/bin/env python3
"""Enforcement test: only the log store may write flash at runtime.

The owner allows exactly one thing to persist: saved logs (CLAUDE.md, "Stateless by owner
decision"). Everything else stays stateless, so any flash erase/program call outside
src/log_store/ fails this test.
"""

import re
import unittest
from pathlib import Path

REPO_ROOT = Path(__file__).resolve().parents[2]
SRC_ROOT = REPO_ROOT / "src"

FLASH_WRITE = re.compile(r"\b(?:flash_range_erase|flash_range_program|flash_safe_execute|flash_erase_blocks)\b")

ALLOWED_DIR = "src/log_store/"


class FlashWriteTest(unittest.TestCase):
    def test_only_the_log_store_writes_flash(self):
        offenders = []
        files = []
        for pattern in ("*.c", "*.cpp", "*.h", "*.hpp"):
            files.extend(SRC_ROOT.rglob(pattern))
        for path in files:
            rel = str(path.relative_to(REPO_ROOT)).replace("\\", "/")
            if rel.startswith(ALLOWED_DIR):
                continue
            if FLASH_WRITE.search(path.read_text(errors="ignore")):
                offenders.append(rel)
        self.assertEqual(
            offenders,
            [],
            "only src/log_store/ may write flash at runtime (CLAUDE.md); found flash writes in: "
            + ", ".join(offenders),
        )


if __name__ == "__main__":
    unittest.main()
