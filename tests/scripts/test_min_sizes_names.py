#!/usr/bin/env python3
"""A wire name in src/pages/widget_min_sizes.h must be the name src/pages/page_kinds.def gives that widget kind.

widget_min_sizes.h repeats each custom-page kind's wire name next to its minimum size (the one-entry-per-line shape
test_min_sizes_doc.py parses), so a rename in page_kinds.def that missed it would leave a size table the docs and the
page builder show under a name no page can use. A widget that several page kinds share carries the name of one of
them, except the channel-status and readout presets, whose size entries carry a generic name listed below.
"""

import re
import unittest
from pathlib import Path

REPO_ROOT = Path(__file__).resolve().parents[2]
MIN_SIZES = REPO_ROOT / "src" / "pages" / "widget_min_sizes.h"
PAGE_KINDS = REPO_ROOT / "src" / "pages" / "page_kinds.def"

# {WidgetType::kXxx, "wire name", min_w, min_h, min_long, alt_w, alt_h}
SIZE_ENTRY = re.compile(r'\{WidgetType::(\w+),\s*"([^"]+)",')
# PAGE_KIND(ID, "name", default_label, required, optional,\n          kWidgetType, wire)
KIND_ENTRY = re.compile(r'PAGE_KIND\(\s*\w+,\s*"([^"]+)",[^;]*?\n?\s*(k\w+),', re.DOTALL)


# Widgets that many page kinds share (the hardware-group and readout presets): their size entry is named for
# the widget, not for any one preset, and the docs table shows that name.
GENERIC_NAMES = {"kLocalChannelStatus": "channel_status", "kLocalReadout": "readout"}


def without_comments(text):
    # The files' header comments show the entry shapes with placeholders.
    return "\n".join(line for line in text.splitlines() if not line.lstrip().startswith("//"))


def min_size_entries():
    return SIZE_ENTRY.findall(without_comments(MIN_SIZES.read_text(encoding="utf-8")))


def kind_names_by_widget():
    names = {}
    for name, widget in KIND_ENTRY.findall(without_comments(PAGE_KINDS.read_text(encoding="utf-8"))):
        names.setdefault(widget, set()).add(name)
    return names


class MinSizesNamesTest(unittest.TestCase):
    def test_both_tables_are_read(self):
        self.assertGreaterEqual(len(min_size_entries()), 10)
        self.assertGreaterEqual(len(kind_names_by_widget()), 10)

    def test_every_min_size_wire_name_is_the_one_page_kinds_gives_that_widget(self):
        kinds = kind_names_by_widget()
        wrong = []
        for widget, name in min_size_entries():
            names = kinds.get(widget, set())
            if GENERIC_NAMES.get(widget) == name:
                self.assertTrue(len(names) > 1, f"{widget} is listed as generic but has one wire name")
                continue
            if name not in names:
                wrong.append(f"{widget}: widget_min_sizes.h says {name!r}, page_kinds.def says {sorted(names)}")
        self.assertEqual(
            wrong, [], "wire names differ between widget_min_sizes.h and page_kinds.def:\n" + "\n".join(wrong)
        )


if __name__ == "__main__":
    unittest.main()
