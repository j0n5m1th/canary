#!/usr/bin/env python3
"""The docs use the glossary's words, not the ones CONTEXT.md retires.

CONTEXT.md names each concept once and lists the words to avoid. A few of those words crept back
into the docs after a sweep, so this test fails on them. It checks only the terms the project has
already swept (the RULES below), not every `_Avoid_` entry, and each rule's retired word must still
be listed under `_Avoid_` in CONTEXT.md so the glossary and the test cannot disagree.

Scanned: every tracked Markdown file except CONTEXT.md (it lists the retired words), notes/ and
CHANGELOG.md (history is not rewritten). Fenced code blocks are skipped.
"""

import re
import subprocess
import unittest
from pathlib import Path

REPO_ROOT = Path(__file__).resolve().parents[2]

SKIP_FILES = {"CONTEXT.md", "CHANGELOG.md"}
SKIP_PREFIXES = ("notes/", "site/node_modules/")

# A paragraph about a storage card, the theme's card style or the promo video's title cards may say
# "card".
CARD_OK = re.compile(r"micro\s?sd|\bsd\b|flash|\blogs?\b|exfat|fat32|usb drive|promo|video|card style", re.I)

# The firmware's own message, quoted in the user guide as the board shows it.
QUOTED_UI_TEXT = ("Close the camera view first",)


def card_allowed(rel, paragraph, _line):
    return rel.startswith("tools/promo/") or bool(CARD_OK.search(paragraph))


def quoted_ui_text(_rel, _paragraph, line):
    return any(text in line for text in QUOTED_UI_TEXT)


# "the device" means the Board in the docs. These stay: other devices and the USB device stack.
DEVICE_OK_FILES = (
    ".claude/skills/systemcore-remote/",  # a block device letter
    "docs/nt4-api.md",  # the CANivore and other devices on the bus
)
DEVICE_OK_PHRASES = ("device stack",)


def device_allowed(rel, _paragraph, line):
    return rel.startswith(DEVICE_OK_FILES) or any(p in line for p in DEVICE_OK_PHRASES)


# (name, retired word as written under _Avoid_ in CONTEXT.md, pattern, flags, allow(rel, paragraph, line))
RULES = [
    ("card", "Card", r"\bcards?\b", re.I, card_allowed),
    ("write lock", "Write lock", r"\bwrite[ -]lock(?:ed)?\b|\brobot-contact gate\b", re.I, None),
    ("camera view", "Camera view", r"\bcamera views?\b", re.I, quoted_ui_text),
    ("board topic", "Board topic", r"\bboard topics?\b", re.I, None),
    (
        "hold for orientation",
        "Hold",
        r"\b(?:both|every|all four) holds?\b|\b(?:portrait|landscape) holds?\b",
        re.I,
        None,
    ),
    ("the device", "Device", r"\b(?:the|this) device\b", re.I, device_allowed),
    ("SystemCore", "SystemCore", r"\bSystemCore\b", 0, None),
]


def tracked_markdown():
    out = subprocess.check_output(["git", "ls-files", "*.md"], cwd=REPO_ROOT, text=True)
    files = []
    for rel in out.splitlines():
        if rel in SKIP_FILES or rel.startswith(SKIP_PREFIXES):
            continue
        if (REPO_ROOT / rel).is_file():
            files.append(rel)
    return files


def paragraphs(text):
    """(paragraph text, [(line number, line)]) for each blank-line or bullet-delimited block."""
    block, lines, in_fence = [], [], False

    def flush():
        if lines:
            yield "\n".join(block), list(lines)
        block.clear()
        lines.clear()

    for number, line in enumerate(text.splitlines(), 1):
        if re.match(r"^\s*(```|~~~)", line):
            in_fence = not in_fence
            yield from flush()
            continue
        if in_fence:
            continue
        starts_item = re.match(r"^\s*(?:[-*]\s|\d+\.\s|\||#)", line)
        if not line.strip() or starts_item:
            yield from flush()
        if line.strip():
            block.append(line)
            lines.append((number, line))
    yield from flush()


class GlossaryTerms(unittest.TestCase):
    def test_retired_words_are_listed_in_the_glossary(self):
        avoid = "\n".join(
            line
            for line in (REPO_ROOT / "CONTEXT.md").read_text(encoding="utf-8").splitlines()
            if line.startswith("_Avoid_:")
        )
        for name, retired, _pattern, _flags, _allow in RULES:
            with self.subTest(rule=name):
                self.assertIn(retired, avoid, f"CONTEXT.md no longer lists {retired!r} under _Avoid_")

    def test_docs_do_not_use_retired_words(self):
        found = []
        for rel in tracked_markdown():
            text = (REPO_ROOT / rel).read_text(encoding="utf-8")
            for paragraph, numbered in paragraphs(text):
                for name, _retired, pattern, flags, allow in RULES:
                    regex = re.compile(pattern, flags)
                    for number, line in numbered:
                        if regex.search(line) and not (allow and allow(rel, paragraph, line)):
                            found.append(f"{rel}:{number}: {name}: {line.strip()[:90]}")
        self.assertEqual([], found, "retired words (see CONTEXT.md _Avoid_):\n" + "\n".join(found))


if __name__ == "__main__":
    unittest.main()
