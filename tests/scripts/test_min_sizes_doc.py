#!/usr/bin/env python3
"""docs/nt4-api.md's "Minimum sizes" table must match src/pages/widget_min_sizes.h (the table the firmware uses)."""

import re
import unittest
from pathlib import Path

REPO_ROOT = Path(__file__).resolve().parents[2]
HEADER = REPO_ROOT / "src" / "pages" / "widget_min_sizes.h"
DOC = REPO_ROOT / "docs/nt4-api.md"

ENTRY = re.compile(r'\{WidgetType::\w+,\s*"([^"]+)",\s*(\d+),\s*(\d+),\s*(\d+),\s*(\d+),\s*(\d+)\}')
ROW = re.compile(
    r"^\|\s*`([^`]+)`\s*\|\s*(\d+)\s*\|\s*(\d+)\s*\|\s*(\d+|-)\s*\|\s*(?:(\d+) x (\d+)|-)\s*\|", re.MULTILINE
)


def header_table():
    text = HEADER.read_text(encoding="utf-8")
    return {
        name: (int(w), int(h), int(long_side), int(aw), int(ah))
        for name, w, h, long_side, aw, ah in ENTRY.findall(text)
    }


def doc_table():
    text = DOC.read_text(encoding="utf-8")
    start = text.index("<!-- min-sizes:begin -->")
    end = text.index("<!-- min-sizes:end -->")
    rows = {}
    for name, w, h, long_side, aw, ah in ROW.findall(text[start:end]):
        rows[name] = (int(w), int(h), 0 if long_side == "-" else int(long_side), int(aw or 0), int(ah or 0))
    return rows


class MinSizesDocTest(unittest.TestCase):
    def test_the_header_table_is_not_empty(self):
        self.assertGreaterEqual(len(header_table()), 10)

    def test_the_doc_table_matches_the_firmware_table(self):
        self.assertEqual(
            header_table(),
            doc_table(),
            "docs/nt4-api.md's Minimum sizes table differs from src/pages/widget_min_sizes.h",
        )


if __name__ == "__main__":
    unittest.main()
