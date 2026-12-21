#!/usr/bin/env python3
"""Every script listed in scripts/README.md has a section in docs/internals/scripts-reference.md.

CLAUDE.md sends readers to the reference for per-script usage, so a script in the README table with no
section there is a hole. The README table itself must list every top-level script that people run.
"""

import re
import subprocess
import unittest
from pathlib import Path

REPO_ROOT = Path(__file__).resolve().parents[2]
README = REPO_ROOT / "scripts" / "README.md"
REFERENCE = REPO_ROOT / "docs" / "internals" / "scripts-reference.md"

# Importable helpers and one-purpose files that are not scripts a person runs by name.
HELPERS = {
    "board_layout.py",
    "bootsel_drive.py",
    "log_capture.py",
    "fs_util.py",
    "ntcore_import.py",
    "toolchain_doctor.py",
    "toolchain_fetch.py",
    "usb_adapter.py",
    "pins.py",
    "quiet_subprocess.py",
    "release_manifest.py",
}
ROW = re.compile(r"^\| ((?:`[A-Za-z0-9_.-]+\.py`(?:, )?)+) \|", re.M)
NAME = re.compile(r"`([A-Za-z0-9_.-]+\.py)`")


def listed_scripts():
    """Every script named in the first cell of a README table row."""
    names = []
    for cell in ROW.findall(README.read_text(encoding="utf-8")):
        names += NAME.findall(cell)
    return names


class ScriptsDocumented(unittest.TestCase):
    def test_readme_scripts_have_a_reference_section(self):
        headings = re.findall(r"^## (.+)$", REFERENCE.read_text(encoding="utf-8"), re.M)
        missing = [
            name
            for name in listed_scripts()
            if name not in HELPERS
            if not any(f"scripts/{name}" in heading or f"/{name}" in heading for heading in headings)
        ]
        self.assertEqual([], missing, "scripts in scripts/README.md with no scripts-reference.md section")

    def test_readme_lists_every_top_level_script(self):
        tracked = subprocess.check_output(["git", "ls-files", "scripts/*.py"], cwd=REPO_ROOT, text=True).split()
        top_level = {p.split("/", 1)[1] for p in tracked if p.count("/") == 1}
        listed = set(listed_scripts())
        unlisted = sorted(top_level - listed - HELPERS)
        self.assertEqual([], unlisted, "top-level scripts missing from the scripts/README.md table")


if __name__ == "__main__":
    unittest.main()
