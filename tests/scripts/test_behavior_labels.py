#!/usr/bin/env python3
"""The generated CTest label files stay in step with the // BEHAVIOR: tags.

CTest properties are directory-scoped, so a test defined in tests/netglue/CMakeLists.txt can only
be labeled from that directory: scripts/check-behavior-links.py writes tests/netglue/behavior_labels.cmake
for those tests and tests/behavior_labels.cmake for the rest. A label set from the wrong directory
makes the CMake configure fail ("Can not find test to add properties to").
"""

import importlib.util
import re
import unittest
from pathlib import Path

REPO_ROOT = Path(__file__).resolve().parents[2]
TESTS = REPO_ROOT / "tests"
LABEL_RE = re.compile(r"^set_tests_properties\((\w+) PROPERTIES LABELS \"([^\"]*)\"\)$", re.M)


def _load_checker():
    spec = importlib.util.spec_from_file_location(
        "check_behavior_links", REPO_ROOT / "scripts" / "check-behavior-links.py"
    )
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


def _read(path: Path) -> str:
    return path.read_text(encoding="utf-8")


class BehaviorLabelFiles(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.checker = _load_checker()
        cls.coverage = cls.checker.parse_tags(TESTS)
        cls.rendered = cls.checker.render_labels(TESTS, cls.coverage)

    def test_committed_label_files_match_the_tags(self):
        for path, text in self.rendered.items():
            self.assertTrue(
                path.is_file(),
                f"{path.relative_to(REPO_ROOT)} is missing: run scripts/check-behavior-links.py --write-labels",
            )
            self.assertEqual(
                _read(path).replace("\r\n", "\n"),
                text,
                f"{path.relative_to(REPO_ROOT)} is stale: run scripts/check-behavior-links.py --write-labels",
            )

    def test_netglue_tests_are_labeled_only_from_the_netglue_directory(self):
        netglue_targets = {p.stem for p in (TESTS / "netglue").glob("test_*") if p.suffix in {".c", ".cpp"}}
        parent = {m.group(1) for m in LABEL_RE.finditer(_read(TESTS / "behavior_labels.cmake"))}
        child = {m.group(1) for m in LABEL_RE.finditer(_read(TESTS / "netglue" / "behavior_labels.cmake"))}
        self.assertEqual(parent & netglue_targets, set(), "a netglue test is labeled from tests/behavior_labels.cmake")
        self.assertTrue(child, "no netglue test carries a // BEHAVIOR: tag")
        self.assertTrue(child <= netglue_targets, f"not netglue tests: {sorted(child - netglue_targets)}")

    def test_every_tagged_netglue_test_has_its_labels(self):
        want: dict = {}
        for ident, holders in self.coverage.items():
            for holder in holders:
                path = holder.split("::")[0]
                if path.startswith("tests/netglue/"):
                    want.setdefault(Path(path).stem, set()).add(ident)
        got = {
            m.group(1): set(m.group(2).split(";"))
            for m in LABEL_RE.finditer(_read(TESTS / "netglue" / "behavior_labels.cmake"))
        }
        self.assertEqual(want, got)

    def test_each_directory_includes_its_own_label_file(self):
        self.assertIn("behavior_labels.cmake", _read(TESTS / "CMakeLists.txt"))
        self.assertIn("behavior_labels.cmake", _read(TESTS / "netglue" / "CMakeLists.txt"))


if __name__ == "__main__":
    unittest.main()
