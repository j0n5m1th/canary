#!/usr/bin/env python3
"""Board and chip names stay in src/boards/ and src/drivers/.

Shared code asks canary_board_info() (src/board/board_info.h) and calls canary_board_*; it never names
a board or a chip. This scans src/ (not src/boards/ or src/drivers/), lv_conf.h, the CMake files, ld/, tools/ and
scripts/ for the names below:

* In code (anything that is not a comment) a hit fails, with file and line. Files whose job is to know
  boards are in ALLOWED_FILES, each with its reason; ALLOWED_LINES exempts single lines by pattern.
* In comments it is a ratchet: tests/scripts/board_leak_comment_baseline.txt records the number of
  matches per file, and a count that rises, or a file that is not listed, fails. Say "the panel" or
  "the OLED" instead of the name. Lowering a count is always fine; record it with
  `python tests/scripts/test_board_leaks.py --write-baseline`.

Not scanned: src/boards/, src/drivers/, tests/, site/, docs, notes and CHANGELOG.md (they are about
boards by nature).
"""

import re
import sys
import unittest
from pathlib import Path

import test_comment_references as refs  # the comment-aware C/C++ and Python scanners

REPO_ROOT = refs.REPO_ROOT
BASELINE = Path(__file__).with_name("board_leak_comment_baseline.txt")

NAMES = re.compile(r"amoled|lcd_?1?47|co5300|ft3168|qmi8658|st7789|waveshare", re.IGNORECASE)

SCAN_ROOTS = ("src/", "tools/", "scripts/", "cmake/", "ld/")
SCAN_FILES = ("lv_conf.h", "CMakeLists.txt")
NOT_SCANNED_ROOTS = ("src/boards/", "src/drivers/")
C_LIKE = {".c", ".cc", ".cpp", ".h", ".hpp", ".def", ".in", ".incl"}

# Files that are board-aware by purpose: no code or comment in them is checked.
ALLOWED_FILES = {
    "scripts/board_layout.py": "reads src/boards/<id>/ and the build output names",
    "scripts/build.py": "builds a board; its help names the boards",
    "scripts/list-boards.py": "lists boards; its usage examples name one",
    "scripts/report-memory.py": "per-board memory report",
    "scripts/memory-map.py": "groups display buffers by board and driver object names",
    "scripts/flash-bootsel.py": "flashes a board's UF2 and guards against the wrong board's image",
    "scripts/boot-trace-decode.py": "decodes boot-trace file ids through src/boards/<id>/boot_trace_files.txt",
    "scripts/release.py": "builds and signs a release for one board",
    "scripts/release_manifest.py": "the release manifest names the board it is for",
    "scripts/convert-field-image.py": "converts the field map for the shipped page size",
}

# Code lines exempted by pattern, per file: (pattern the line must match, reason).
PRESET_NAME = re.compile(r"\"[^\"]*(?:amoled164|lcd147)[^\"]*\"")
ALLOWED_LINES = {
    "lv_conf.h": (re.compile(r"LV_USE_ST77\d\d"), "LVGL's own config switches name its display drivers"),
    "scripts/render-preview.py": (PRESET_NAME, "scene names are the golden-image key"),
    "tools/lv_preview/main.cpp": (PRESET_NAME, "scene names are the golden-image key"),
}


def cmake_comments(text):
    """Yield (line_number, comment_text) for each # comment, skipping quoted arguments."""
    for number, line in enumerate(text.split("\n"), 1):
        quoted = False
        for i, ch in enumerate(line):
            if ch == '"' and (i == 0 or line[i - 1] != "\\"):
                quoted = not quoted
            elif ch == "#" and not quoted:
                yield number, line[i + 1 :]
                break


def scanned_files():
    for rel in refs.repo_files():
        if not (rel.startswith(SCAN_ROOTS) or rel in SCAN_FILES):
            continue
        if rel.startswith(NOT_SCANNED_ROOTS) or refs.SKIP_PARTS & set(rel.split("/")):
            continue
        yield rel


def comments_of(rel, text):
    """The file's comments as (line, text), or None when it is not a language this scans."""
    suffix = Path(rel).suffix
    if suffix in C_LIKE:
        return refs.c_comments(text)
    if suffix == ".py":
        return refs.py_comments(text)
    if suffix == ".cmake" or Path(rel).name == "CMakeLists.txt":
        return cmake_comments(text)
    return None


def scan_text(rel, text):
    """(code_hits, comment_count) for one file: code_hits is a list of (line, text)."""
    comments = comments_of(rel, text)
    if comments is None:
        return [], 0
    in_comments = {}
    for number, comment in comments:
        in_comments[number] = in_comments.get(number, 0) + len(NAMES.findall(comment))
    code_hits = []
    allowed = ALLOWED_LINES.get(rel)
    for number, line in enumerate(text.split("\n"), 1):
        if len(NAMES.findall(line)) - in_comments.get(number, 0) > 0:
            if allowed is None or not allowed[0].search(line):
                code_hits.append((number, line.strip()))
    return code_hits, sum(in_comments.values())


def scan_repo():
    code, comment_counts = {}, {}
    for rel in scanned_files():
        if rel in ALLOWED_FILES:
            continue
        text = (REPO_ROOT / rel).read_text(encoding="utf-8", errors="replace")
        hits, count = scan_text(rel, text)
        if hits:
            code[rel] = hits
        if count:
            comment_counts[rel] = count
    return code, comment_counts


def read_baseline():
    counts = {}
    for line in BASELINE.read_text(encoding="utf-8").splitlines():
        line = line.strip()
        if line and not line.startswith("#"):
            count, path = line.split(" ", 1)
            counts[path] = int(count)
    return counts


def write_baseline():
    _, counts = scan_repo()
    lines = [
        "# Matches of a board or chip name in COMMENTS, per file (tests/scripts/test_board_leaks.py).",
        "# A count may only go down. Say 'the panel' or 'the OLED' in new comments.",
        "# Regenerate after lowering one: python tests/scripts/test_board_leaks.py --write-baseline",
    ]
    lines += [f"{count} {path}" for path, count in sorted(counts.items())]
    BASELINE.write_text("\n".join(lines) + "\n", encoding="utf-8", newline="\n")
    print(f"wrote {BASELINE.name}: {len(counts)} file(s), {sum(counts.values())} match(es)")


class BoardLeaks(unittest.TestCase):
    def test_no_board_or_chip_name_in_shared_code(self):
        code, _ = scan_repo()
        report = [f"{rel}:{n}: {text}" for rel, hits in sorted(code.items()) for n, text in hits]
        self.assertEqual(
            report,
            [],
            "a board or chip name in shared code: ask canary_board_info() (src/board/board_info.h) "
            "or call a canary_board_* function instead. A file whose job is to know boards goes in "
            "ALLOWED_FILES with its reason:\n" + "\n".join(report),
        )

    def test_comments_naming_a_board_do_not_grow(self):
        _, counts = scan_repo()
        baseline = read_baseline()
        problems = []
        for rel, count in sorted(counts.items()):
            if rel not in baseline:
                problems.append(f"{rel}: {count} comment match(es) in a file the baseline does not list")
            elif count > baseline[rel]:
                problems.append(f"{rel}: {count} comment match(es), the baseline allows {baseline[rel]}")
        self.assertEqual(
            problems,
            [],
            "a comment names a board or chip: say 'the panel' or 'the OLED' instead:\n" + "\n".join(problems),
        )

    def test_baseline_lists_only_files_that_exist(self):
        paths = set(refs.repo_files())
        stale = [rel for rel in read_baseline() if rel not in paths]
        self.assertEqual(stale, [], "files in board_leak_comment_baseline.txt that are gone: remove them")

    def test_allow_lists_name_files_that_exist(self):
        paths = set(refs.repo_files())
        stale = [rel for rel in list(ALLOWED_FILES) + list(ALLOWED_LINES) if rel not in paths]
        self.assertEqual(stale, [], "allow-listed files that are gone: remove them from the lists")
        for rel, reason in ALLOWED_FILES.items():
            self.assertTrue(reason, rel)

    def test_scanner_tells_code_from_comments(self):
        sample = (
            '// the AMOLED panel\nint x = 0; /* st7789 */\nconst char *s = "co5300";\n'
            '#include "drivers/amoled164/ft3168_touch.h"\n'
        )
        hits, comments = scan_text("src/x.cpp", sample)
        self.assertEqual([n for n, _ in hits], [3, 4])
        self.assertEqual(comments, 2)

        hits, comments = scan_text("scripts/x.py", '# waveshare\nx = "lcd147"  # lcd147 too\n')
        self.assertEqual([n for n, _ in hits], [2])
        self.assertEqual(comments, 2)

        hits, comments = scan_text("CMakeLists.txt", '# amoled\nset(X amoled164)\nmessage("#amoled") # ft3168\n')
        self.assertEqual([n for n, _ in hits], [2, 3])
        self.assertEqual(comments, 2)

        self.assertEqual(scan_text("src/pages/builtin/x.json", '{"a": "amoled"}'), ([], 0))


if __name__ == "__main__":
    if "--write-baseline" in sys.argv:
        write_baseline()
    else:
        unittest.main(verbosity=1)
