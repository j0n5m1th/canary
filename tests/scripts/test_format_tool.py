#!/usr/bin/env python3
"""scripts/format.py must format with the clang-format and ruff pinned in requirements-dev.txt.

A different clang-format (a Visual Studio or LLVM one earlier on PATH) formats differently and fails a
clean tree in CI, so a tool of the wrong version is an error, never a fallback.
"""

import importlib.util
import unittest
from pathlib import Path
from unittest import mock

REPO_ROOT = Path(__file__).resolve().parents[2]
SPEC = importlib.util.spec_from_file_location("format_script", REPO_ROOT / "scripts" / "format.py")
assert SPEC is not None and SPEC.loader is not None
fmt = importlib.util.module_from_spec(SPEC)
SPEC.loader.exec_module(fmt)


class PinnedTools(unittest.TestCase):
    def test_both_tools_are_pinned(self):
        pins = fmt.pinned_versions()
        self.assertRegex(pins.get("clang-format", ""), r"^\d+\.\d+\.\d+$")
        self.assertRegex(pins.get("ruff", ""), r"^\d+\.\d+\.\d+$")

    def test_a_tool_of_another_version_is_refused(self):
        with mock.patch.object(fmt, "candidates", return_value=[["wrong"]]):
            with mock.patch.object(fmt, "tool_version", return_value="12.0.0"):
                with self.assertRaises(SystemExit) as raised:
                    fmt.find_tool("clang-format", "clang_format")
        self.assertIn("clang-format==" + fmt.pinned_versions()["clang-format"], str(raised.exception))
        self.assertIn("12.0.0", str(raised.exception))

    def test_the_pinned_candidate_wins_over_an_earlier_wrong_one(self):
        want = fmt.pinned_versions()["clang-format"]
        versions = {"vs": "12.0.0", "pip": want}
        with mock.patch.object(fmt, "candidates", return_value=[["vs"], ["pip"]]):
            with mock.patch.object(fmt, "tool_version", side_effect=lambda cmd: versions[cmd[0]]):
                self.assertEqual(["pip"], fmt.find_tool("clang-format", "clang_format"))

    def test_the_pip_package_is_tried_before_path(self):
        """Source guard: PATH must come after this interpreter's own pip package."""
        text = (REPO_ROOT / "scripts" / "format.py").read_text(encoding="utf-8")
        body = text.split("def candidates(", 1)[1].split("def find_tool(", 1)[0]
        self.assertLess(body.index("import clang_format"), body.index("shutil.which"))


if __name__ == "__main__":
    unittest.main()
