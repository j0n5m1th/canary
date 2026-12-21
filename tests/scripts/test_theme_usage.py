#!/usr/bin/env python3
"""Enforcement test: widgets must not copy accent colors; they use shared theme styles."""

import re
import unittest
from pathlib import Path


REPO_ROOT = Path(__file__).resolve().parents[2]
SRC_ROOT = REPO_ROOT / "src"

# Patterns that match forbidden accent getter calls.
# These match qualified calls (lv_theme_canary::accent()) and unqualified calls in some contexts.
ACCENT_GETTER_PATTERN = re.compile(r"\b(?:lv_theme_canary|theme)::accent(?:_dark|_light)?\(\)", re.IGNORECASE)

# Patterns that match forbidden lv_obj_set_style_*color calls containing 'accent'.
COLOR_SET_PATTERN = re.compile(r"lv_obj_set_style_[a-z_]*color\s*\([^)]*accent[^)]*\)", re.IGNORECASE)

# Allow-list of files where accent getters are allowed with reasons.
ALLOW_LIST = {
    "src/widgets/lv_theme_canary.h": "defines the theme and accent-dependent shared styles",
    "src/accent/accent_color_apply.cpp": "applies the accent color to the theme",
    "src/accent/accent_color_feed.cpp": "reads and applies the accent color from NT4",
    "src/nt4_widgets/nt4_swerve_chassis.cpp": "custom draw: reads the color every frame",
    "src/widgets/lv_boolean_box.cpp": "lv_led color is not a style property; re-resolved when theme generation moves",
    "src/nt4_widgets/nt4_color_view.cpp": "resolves color from palette slots; re-resolved when theme generation moves",
}


class ThemeUsageTest(unittest.TestCase):
    """Enforce that widgets use shared theme styles instead of copying accent colors."""

    def test_no_forbidden_accent_getters(self):
        """Scan source files for forbidden accent getter calls."""
        forbidden_files = []

        for cpp_file in SRC_ROOT.rglob("*.cpp"):
            if cpp_file.match("**/build/**"):
                continue

            rel_path = cpp_file.relative_to(REPO_ROOT)
            rel_path_str = str(rel_path).replace("\\", "/")

            # Allow-listed files can call accent getters.
            if rel_path_str in ALLOW_LIST:
                continue

            content = cpp_file.read_text(errors="ignore")

            # Check for forbidden accent getter calls.
            matches = list(ACCENT_GETTER_PATTERN.finditer(content))
            if matches:
                forbidden_files.append((rel_path_str, "accent getter", matches))

        if forbidden_files:
            msg = self._format_violations(forbidden_files)
            self.fail(msg)

    def test_no_accent_color_sets(self):
        """Scan source files for lv_obj_set_style_*color calls with accent arguments."""
        forbidden_files = []

        for cpp_file in SRC_ROOT.rglob("*.cpp"):
            if cpp_file.match("**/build/**"):
                continue

            rel_path = cpp_file.relative_to(REPO_ROOT)
            rel_path_str = str(rel_path).replace("\\", "/")

            # Allow-listed files can call color setters with accent.
            if rel_path_str in ALLOW_LIST:
                continue

            content = cpp_file.read_text(errors="ignore")

            # Check for forbidden color setter calls.
            matches = list(COLOR_SET_PATTERN.finditer(content))
            if matches:
                forbidden_files.append((rel_path_str, "lv_obj_set_style_*color with accent", matches))

        if forbidden_files:
            msg = self._format_violations(forbidden_files)
            self.fail(msg)

    def _format_violations(self, violations):
        """Format a list of violations into a readable error message."""
        rule_message = (
            "Widgets attach shared theme styles (src/widgets/lv_theme_canary.h) "
            "instead of copying a theme color onto their own object; "
            "see the comment block in that header."
        )

        lines = [
            rule_message,
            "",
            f"Found {len(violations)} file(s) with forbidden calls:",
            "",
        ]

        for rel_path, violation_type, matches in violations:
            lines.append(f"  {rel_path}: {violation_type}")
            for match in matches[:3]:  # Show first 3 matches per file
                line_no = matches[0].string[: match.start()].count("\n") + 1
                lines.append(f"    line {line_no}: {match.group()}")
            if len(matches) > 3:
                lines.append(f"    ... and {len(matches) - 3} more")

        return "\n".join(lines)


if __name__ == "__main__":
    unittest.main()
