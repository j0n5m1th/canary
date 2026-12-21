#!/usr/bin/env python3
"""Audit the docs/internals/behavior.md <-> test linkage (see docs/internals/behavior.md's conventions).

The link lives in ``// BEHAVIOR: ID, ID`` tags in the test sources, in two
scopes:

  * file scope  -- a tag in a file's leading comment block (above the
                   includes) applies to every case in the file. Right for a
                   file that covers one behavior, e.g.
                   tests/camera/test_camera_jpeg.c.
  * case scope  -- a tag on the comment line(s) directly above a ``static
                   void test_...`` applies to that case only. Right when one
                   file covers many behaviors, e.g.
                   tests/pages/test_camera_pages.cpp.

Each docs/internals/behavior.md row's Tests cell states what covers that ID. The tags must
agree with it exactly (checks below; exit 1 on any finding so this can gate
a test run -- run-tests.py calls it before ctest):

  unknown-id             a tag names an ID that is not a row in docs/internals/behavior.md
  orphan                 the Tests cell names test file(s) but no tag covers
                         the ID -- the document claims coverage that is gone
  stale-gap              the Tests cell declares the ID manual / review-only
                         but a tag now covers it -- promote it in the table
  tests-column-mismatch  the files the cell names differ from the files the
                         tags derive -- update the cell or the tags

A Tests cell naming no test file ("manual", "review convention",
"compile-time", ...) is a declared gap: no tag is required, and one is a
finding. The "Known gaps" prose section is for humans (what to close first);
this script does not parse it -- the per-row Tests cell is the machine-
checkable statement of coverage.

``--coverage`` prints the derived ID -> [file::case] table.

Usage:
    python scripts/check-behavior-links.py [--coverage] [--root DIR]
"""

from __future__ import annotations

import argparse
import re
import sys
from collections import defaultdict
from pathlib import Path

# A tag line: "// BEHAVIOR: CAM-DISC-008" or "// BEHAVIOR: A, B, C". Also
# accepts /* */ and # so a .c file or a future script test can carry one.
TAG_RE = re.compile(r"(?://|#|/\*)\s*BEHAVIOR:\s*([A-Z0-9-]+(?:\s*,\s*[A-Z0-9-]+)*)")
ID_RE = re.compile(r"\b[A-Z][A-Z0-9]*(?:-[A-Z0-9]+)+\b")
# A Unity test case declaration, as this repo writes them.
# The parameter list may be wrapped onto the next line by the formatter, so only the name is matched.
CASE_RE = re.compile(r"^\s*(?:static\s+)?void\s+(test_\w+)\s*\(")
# docs/internals/behavior.md's table rows: "| CAM-DISC-008 | ... |".
ROW_RE = re.compile(r"^\|\s*([A-Z][A-Z0-9]*(?:-[A-Z0-9]+)+)\s*\|")
# Test names named inside a row's Tests cell (this repo writes them without
# extensions there; compared stem-to-stem against the tagged files' stems).
TEST_FILE_RE = re.compile(r"test_\w+")
# A Tests cell that names no test file but declares the coverage kind
# ("manual", "review convention", "compile-time", ...): a declared gap.
DECLARED_MANUAL_RE = re.compile(r"manual|review|compile-time", re.IGNORECASE)

TEST_SUFFIXES = {".c", ".cpp", ".cc", ".cxx"}


def parse_doc(doc_path: Path) -> tuple[list[str], dict[str, set[str]], dict[str, str]]:
    """Return (documented IDs in document order, each ID's Tests cell as a
    set of test-file names, each ID's raw Tests cell text)."""
    order: list[str] = []
    doc_tests: dict[str, set[str]] = {}
    doc_cells: dict[str, str] = {}
    for line in doc_path.read_text(encoding="utf-8").splitlines():
        row = ROW_RE.match(line)
        if not row:
            continue
        ident = row.group(1)
        order.append(ident)
        cells = line.split("|")
        # "| ID | spec | tests |" -> the Tests cell is cells[-2].
        cell = cells[-2] if len(cells) >= 4 else ""
        found = set(TEST_FILE_RE.findall(cell))
        # A cell that names no test file but says manual/review/compile-time
        # is a declared gap: no tag required, and one is a finding.
        doc_tests[ident] = set() if (not found and DECLARED_MANUAL_RE.search(cell)) else found
        doc_cells[ident] = cell.strip()
    return order, doc_tests, doc_cells


def parse_tags(tests_dir: Path) -> dict[str, list[str]]:
    """Return ID -> ["rel/path.cpp::case_or_<file>", ...] for every tag."""
    coverage: dict[str, list[str]] = defaultdict(list)
    for path in sorted(tests_dir.rglob("*")):
        if path.suffix not in TEST_SUFFIXES or not path.is_file():
            continue
        # Never scan the build tree: it holds Fetched LVGL/JPEGDEC/Unity
        # sources (LVGL ships its own test_cases/*.c), which are not ours to
        # tag and would only ever produce false findings.
        if "build" in path.relative_to(tests_dir).parts:
            continue
        rel = path.relative_to(tests_dir.parent).as_posix()
        lines = path.read_text(encoding="utf-8", errors="replace").splitlines()

        # File scope: a tag in the leading comment block, above the includes.
        for line in lines:
            stripped = line.strip()
            if not stripped.startswith(("//", "/*", "*")):
                break
            tag = TAG_RE.search(line)
            if tag:
                for ident in ID_RE.findall(tag.group(1)):
                    coverage[ident].append(f"{rel}::<file>")

        # Case scope: a tag in the comment block directly above a case.
        pending: list[str] = []
        for line in lines:
            case = CASE_RE.match(line)
            if case:
                for tagged in pending:
                    tag = TAG_RE.search(tagged)
                    if tag:
                        for ident in ID_RE.findall(tag.group(1)):
                            coverage[ident].append(f"{rel}::{case.group(1)}")
                pending = []
                continue
            if line.strip() and not line.lstrip().startswith(("//", "/*", "*")):
                pending = []
                continue
            pending.append(line)
            del pending[:-6]  # only the immediately-preceding comment block
    return coverage


# Test directories whose targets are defined in their own CMakeLists.txt (a CTest property can only
# be set from the directory that defined the test), each with its own generated labels file.
LABEL_SUBDIRS = ("netglue",)


def render_labels(tests_dir: Path, coverage: dict[str, list[str]]) -> dict[Path, str]:
    """Return {labels file: text}: tests/behavior_labels.cmake for the tests defined in
    tests/CMakeLists.txt (and the tests.cmake files it includes), and one file per LABEL_SUBDIRS
    entry for the tests that subdirectory defines. Per ctest target, LABELS from the tags in that
    target's test file; a target is named after its test file's stem."""
    groups: dict[Path, dict[str, set[str]]] = {tests_dir / "behavior_labels.cmake": defaultdict(set)}
    for sub in LABEL_SUBDIRS:
        groups[tests_dir / sub / "behavior_labels.cmake"] = defaultdict(set)
    for ident, holders in coverage.items():
        for holder in holders:
            path = holder.split("::")[0]
            stem = path.rsplit("/", 1)[-1].split(".")[0]
            parts = path.split("/")  # tests/<dir>/<file>
            sub = parts[1] if len(parts) > 2 and parts[1] in LABEL_SUBDIRS else None
            groups[tests_dir / sub / "behavior_labels.cmake" if sub else tests_dir / "behavior_labels.cmake"][stem].add(
                ident
            )
    texts: dict[Path, str] = {}
    for out, labels in groups.items():
        lines = [
            "# GENERATED by scripts/check-behavior-links.py --write-labels -- do not edit.",
            "# CTest LABELS per test target, derived from the // BEHAVIOR: tags in",
            "# the test sources. Run `ctest -L <ID>` to run every test proving a",
            "# behavior, or `ctest -N -L <ID>` to list them.",
        ]
        if out.parent != tests_dir:
            lines.append(f"# Only the tests defined in tests/{out.parent.name}/CMakeLists.txt: CTest properties are")
            lines.append("# directory-scoped, so the parent directory's file cannot label them.")
        for target in sorted(labels):
            joined = ";".join(sorted(labels[target]))
            lines.append(f'set_tests_properties({target} PROPERTIES LABELS "{joined}")')
        texts[out] = "\n".join(lines) + "\n"
    return texts


def write_labels(tests_dir: Path, coverage: dict[str, list[str]]) -> int:
    """Write the generated labels files (tests/CMakeLists.txt and tests/netglue/CMakeLists.txt
    include theirs). Regenerate before configuring -- run-tests.py does."""
    for out, text in render_labels(tests_dir, coverage).items():
        # newline="\n": the labels files are checked in with LF, and Path.write_text would
        # otherwise write CRLF on Windows, so every test run would dirty them.
        out.write_text(text, encoding="utf-8", newline="\n")
        count = sum(1 for line in text.splitlines() if line.startswith("set_tests_properties"))
        print(f"wrote {out.relative_to(tests_dir.parent).as_posix()} ({count} labeled target(s))")
    return 0


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--root", type=Path, default=Path(__file__).resolve().parent.parent)
    parser.add_argument("--coverage", action="store_true", help="print the ID -> tests table")
    parser.add_argument(
        "--write-labels", action="store_true", help="write tests/behavior_labels.cmake from the tags and exit"
    )
    args = parser.parse_args()

    doc_path = args.root / "docs/internals/behavior.md"
    tests_dir = args.root / "tests"
    if not doc_path.is_file():
        print(f"ERROR: {doc_path} not found", file=sys.stderr)
        return 2
    if not tests_dir.is_dir():
        print(f"ERROR: {tests_dir} not found", file=sys.stderr)
        return 2

    order, doc_tests, doc_cells = parse_doc(doc_path)
    documented = set(order)
    coverage = parse_tags(tests_dir)
    tested = set(coverage)

    if args.write_labels:
        return write_labels(tests_dir, coverage)

    if args.coverage:
        for ident in sorted(documented):
            holders = sorted(set(coverage.get(ident, [])))
            print(f"{ident}: {', '.join(holders) if holders else '(no automated test)'}")
        return 0

    failures = 0
    for ident in sorted(tested - documented):
        print(
            f"unknown-id: {ident} tagged in {', '.join(sorted(set(coverage[ident])))} but is not a row in docs/internals/behavior.md"
        )
        failures += 1
    for ident in sorted(documented - tested):
        if doc_tests[ident]:
            print(f"orphan: {ident}'s Tests cell names {sorted(doc_tests[ident])} but no // BEHAVIOR: tag covers it")
            failures += 1
    for ident in sorted(tested & documented):
        tagged_files = {holder.split("::")[0].rsplit("/", 1)[-1].split(".")[0] for holder in coverage[ident]}
        if not doc_tests[ident]:
            print(
                f"stale-gap: {ident}'s Tests cell declares it '{doc_cells[ident]}' but "
                f"it is now tagged by {', '.join(sorted(tagged_files))} -- "
                f"promote it in docs/internals/behavior.md"
            )
            failures += 1
        elif tagged_files != doc_tests[ident]:
            print(
                f"tests-column-mismatch: {ident} -- docs/internals/behavior.md lists "
                f"{sorted(doc_tests[ident])}, tags give {sorted(tagged_files)}"
            )
            failures += 1

    covered = len(tested & documented)
    declared = sum(1 for ident in documented if not doc_tests[ident])
    print(
        f"behaviors: {len(documented)} documented, {covered} with automated tests, "
        f"{declared} declared manual/review-only"
    )
    if failures:
        print(f"FAILED: {failures} linkage problem(s)")
        return 1
    print("OK: every documented behavior is either tagged by a test or declared manual")
    return 0


if __name__ == "__main__":
    sys.exit(main())
