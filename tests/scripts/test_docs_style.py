#!/usr/bin/env python3
"""Doc structure rules from docs/README.md ("Writing a doc") that a program can check.

1. Every Markdown page under docs/ is listed in docs/README.md (the ADRs through docs/adr/).
2. Every page under docs/ opens with a title and a one-sentence purpose before its first heading.
3. Prose lines stay within 100 columns. Tables, links-only lines, headings, code blocks and HTML
   comments are exempt. This is a ratchet like test_prose_dates: a file may not get worse than its
   BASELINE; shorten a line and lower the number.
4. No doubled words ("the the") and no entries from the misspelling list below.
"""

import re
import subprocess
import unittest
from pathlib import Path

REPO_ROOT = Path(__file__).resolve().parents[2]
MAX_COLUMNS = 100

# Files that get no purpose-line / index check (generated or not prose).
NOT_PAGES = {"docs/README.md"}

# Overlong prose lines per file when this check was added. A file not listed may have none.
BASELINE = {
    ".claude/skills/canary-custom-pages/SKILL.md": 23,
    ".claude/skills/canary-format/SKILL.md": 10,
    ".claude/skills/canary-hang-forensics/SKILL.md": 28,
    ".claude/skills/canary-promo/SKILL.md": 15,
    ".claude/skills/canary-release/SKILL.md": 22,
    ".claude/skills/canary-scripts/SKILL.md": 23,
    ".claude/skills/nt4-client/SKILL.md": 26,
    ".claude/skills/systemcore-remote/SKILL.md": 29,
    "CLAUDE.md": 37,
    "CONTEXT.md": 49,
    "ROADMAP.md": 10,
    "SECURITY.md": 5,
    "docker/README.md": 10,
    "docs/README.md": 2,
    "docs/adr/0001-generation-checks-stay-per-widget.md": 3,
    "docs/adr/0002-tcp-open-sequence-stays-per-client.md": 3,
    "docs/adr/0003-the-board-is-stateless.md": 3,
    "docs/adr/0004-custom-pages-are-strict-json-from-the-robot-program.md": 3,
    "docs/adr/0005-one-board-per-build-behind-one-interface.md": 3,
    "docs/adr/0006-never-connect-to-the-driver-stations-port.md": 3,
    "docs/adr/0007-the-robot-contact-lock-is-a-safety-rule.md": 11,
    "docs/adr/0008-only-one-page-is-alive-at-a-time.md": 2,
    "docs/adr/0009-the-src-root-is-a-shared-kernel.md": 2,
    "docs/adr/0010-the-board-is-a-usb-ethernet-adapter.md": 3,
    "docs/adr/0011-one-cooperative-loop-no-rtos.md": 3,
    "docs/adr/0012-camera-video-is-mjpeg-decoded-on-core1.md": 3,
    "docs/adr/0013-the-page-builder-runs-the-firmware-as-webassembly.md": 3,
    "docs/adr/0014-release-images-are-silent.md": 3,
    "docs/adr/0015-pages-are-a-small-grid-of-widgets.md": 3,
    "docs/adr/0016-hub-data-is-demand-driven.md": 3,
    "docs/adr/0017-one-websocket-session-under-both-nt4-clients.md": 14,
    "docs/adr/0018-systemcore-readings-belong-to-one-session.md": 5,
    "docs/adr/0019-providers-claim-wanted-not-the-getters.md": 6,
    "docs/adr/README.md": 2,
    "docs/architecture.md": 83,
    "docs/custom-pages.md": 1,
    "docs/developing.md": 28,
    "docs/internals/adding-a-board.md": 5,
    "docs/internals/behavior-detail.md": 44,
    "docs/internals/behavior.md": 3,
    "docs/internals/debug-log.md": 4,
    "docs/internals/drivers.md": 2,
    "docs/internals/gesture-tuning.md": 43,
    "docs/internals/gotchas.md": 13,
    "docs/internals/memory.md": 54,
    "docs/internals/pages.md": 33,
    "docs/internals/saved-logs.md": 1,
    "docs/internals/scripts-reference.md": 43,
    "docs/internals/style-guide.md": 13,
    "docs/internals/testing.md": 29,
    "docs/internals/what-gets-polled.md": 29,
    "docs/internals/widgets.md": 4,
    "docs/nt4-api.md": 4,
    "docs/releasing.md": 59,
    "docs/user-guide.md": 5,
    "examples/pages/README.md": 1,
    "scripts/README.md": 2,
    "site/README.md": 50,
    "site/src/content/docs/custom-pages.md": 7,
    "site/src/content/docs/getting-started.md": 6,
    "site/src/content/docs/troubleshooting.md": 7,
    "tools/promo/README.md": 53,
}

# Common misspellings seen in technical writing. Add to it when a typo slips through.
MISSPELLINGS = {
    "teh": "the",
    "recieve": "receive",
    "recieved": "received",
    "seperate": "separate",
    "seperately": "separately",
    "occured": "occurred",
    "occurence": "occurrence",
    "succesful": "successful",
    "succesfully": "successfully",
    "sucessful": "successful",
    "sucessfully": "successfully",
    "accross": "across",
    "adress": "address",
    "begining": "beginning",
    "calender": "calendar",
    "definately": "definitely",
    "dependancy": "dependency",
    "dependancies": "dependencies",
    "enviroment": "environment",
    "existance": "existence",
    "hierachy": "hierarchy",
    "implmentation": "implementation",
    "independant": "independent",
    "interupt": "interrupt",
    "neccessary": "necessary",
    "necessery": "necessary",
    "paramter": "parameter",
    "paramters": "parameters",
    "persistant": "persistent",
    "preceeding": "preceding",
    "refered": "referred",
    "relevent": "relevant",
    "resouce": "resource",
    "retrun": "return",
    "singel": "single",
    "suppport": "support",
    "threshhold": "threshold",
    "transfered": "transferred",
    "unneccessary": "unnecessary",
    "wich": "which",
    "writting": "writing",
}

FENCE = re.compile(r"^\s*(```|~~~)")
WORD = re.compile(r"[A-Za-z']+")
DOUBLED = re.compile(r"\b([A-Za-z]{2,})\s+\1\b", re.I)
# Doubled words that are fine in English or in this project's vocabulary.
DOUBLED_OK = {"that", "had", "very", "code"}


def tracked_markdown():
    out = subprocess.check_output(["git", "ls-files", "*.md"], cwd=REPO_ROOT, text=True)
    return [p for p in out.splitlines() if (REPO_ROOT / p).is_file()]


def prose_lines(text):
    """Yield (line_number, line) for lines outside code fences and HTML comments."""
    in_fence = False
    in_comment = False
    for number, line in enumerate(text.splitlines(), 1):
        if FENCE.match(line):
            in_fence = not in_fence
            continue
        if in_fence:
            continue
        if in_comment:
            in_comment = "-->" not in line
            continue
        if line.lstrip().startswith("<!--"):
            in_comment = "-->" not in line
            continue
        yield number, line


def too_long(line):
    stripped = line.lstrip()
    if stripped.startswith(("|", "#", "[", "<", "!")):
        return False
    # Link targets and inline code cannot be wrapped, so they do not count toward the width.
    visible = re.sub(r"\]\([^)]*\)", "]", line)
    visible = re.sub(r"`[^`]*`", "C", visible)
    return len(visible) > MAX_COLUMNS and len(stripped.split()) > 1


def doc_pages():
    return [
        p for p in tracked_markdown() if p.startswith("docs/") and not p.startswith("docs/adr/") and p not in NOT_PAGES
    ]


class DocsStyleTest(unittest.TestCase):
    def test_every_doc_page_is_in_the_map(self):
        readme = (REPO_ROOT / "docs/README.md").read_text(encoding="utf-8")
        missing = [p for p in doc_pages() if Path(p).relative_to("docs").as_posix() not in readme]
        self.assertEqual(missing, [], "add these pages to docs/README.md")
        self.assertIn("adr/README.md", readme)

    def test_every_page_opens_with_a_purpose_sentence(self):
        bad = []
        for path in doc_pages() + ["docs/README.md"]:
            lines = (REPO_ROOT / path).read_text(encoding="utf-8").splitlines()
            if not lines or not lines[0].startswith("# "):
                bad.append(f"{path}: first line must be a '# Title'")
                continue
            body = [ln for ln in lines[1:] if ln.strip()]
            if not body or body[0].startswith(("#", "|", "-", "*", "```", "1.")):
                bad.append(f"{path}: a sentence saying what the page is for must follow the title")
        self.assertEqual(bad, [])

    def test_prose_stays_within_100_columns(self):
        worse = []
        for path in tracked_markdown():
            if path == "CHANGELOG.md" or path.startswith(("notes/", "site/node_modules/")):
                continue
            text = (REPO_ROOT / path).read_text(encoding="utf-8")
            count = sum(1 for _, line in prose_lines(text) if too_long(line))
            if count > BASELINE.get(path, 0):
                worse.append(f"{path}: {count} overlong prose lines (allowed {BASELINE.get(path, 0)})")
        self.assertEqual(worse, [], "wrap prose at 100 columns, or lower BASELINE after fixing")

    def test_no_typos_or_doubled_words(self):
        problems = []
        for path in tracked_markdown():
            if path == "CHANGELOG.md" or path.startswith(("notes/", "site/node_modules/")):
                continue
            text = (REPO_ROOT / path).read_text(encoding="utf-8")
            for number, line in prose_lines(text):
                prose = re.sub(r"`[^`\n]*`", "CODE", line)
                for word in WORD.findall(prose):
                    fix = MISSPELLINGS.get(word.lower())
                    if fix:
                        problems.append(f"{path}:{number}: '{word}' -> '{fix}'")
                for match in DOUBLED.finditer(prose):
                    if match.group(1).lower() not in DOUBLED_OK:
                        problems.append(f"{path}:{number}: doubled word '{match.group(0)}'")
        self.assertEqual(problems, [])


if __name__ == "__main__":
    unittest.main()
