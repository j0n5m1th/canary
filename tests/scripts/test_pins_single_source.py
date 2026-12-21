#!/usr/bin/env python3
"""Dependency pins live in exactly two files: cmake/pins.cmake and versions.env.

Fails if a pinned version or commit hash is copied as a literal into any other tracked (or not yet
tracked) file, so bumping a dependency is a one-file change and the copies cannot drift apart.

What counts as a copy:
  * a pinned commit (LVGL, Unity, JPEGDEC) anywhere in a file;
  * the Arm toolchain version, in either spelling (15.2.rel1 or the 15_2_Rel1 folder name), anywhere;
  * the Pico SDK, picotool or Ninja version on a line that also names that tool (sdk, picotool, ninja),
    which catches paths, `X_VERSION: "..."` assignments and set() lines but not unrelated "2.3.0"s.

Allowed on purpose (see ALLOWED_*): prose in Markdown files, the Pico VS Code extension's own files,
and the test fixtures that need concrete values. The workflows are NOT allowed: their tool versions
come from versions.env through .github/actions/fetch-toolchain.
"""

import re
import subprocess
import sys
import unittest
from pathlib import Path

REPO_ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(REPO_ROOT / "scripts"))

from pins import load_pins  # noqa: E402

PIN_FILES = {"cmake/pins.cmake", "versions.env"}

# Whole files allowed to carry literals, with the reason. Keep this list short.
ALLOWED_FILES = {
    # Fixtures: fake directory layouts and download URLs built from concrete values.
    "tests/scripts/test_toolchain_doctor.py": "toolchain doctor test fixtures",
    # This file names no literal, but keep it out of its own scan.
    "tests/scripts/test_pins_single_source.py": "this test",
}
# Path prefixes: .vscode/ is the Pico VS Code extension's own configuration, which spells the
# versions in paths it rewrites itself.
ALLOWED_PREFIXES = (".vscode/", "reference/", "vendor/")
# Prose may state a version or hash (CHANGELOG, docs, notes, plans).
ALLOWED_SUFFIXES = (".md",)
# Lock files carry unrelated package versions.
ALLOWED_NAMES = {"package-lock.json"}


def repo_files():
    out = subprocess.run(
        ["git", "ls-files", "-z", "--cached", "--others", "--exclude-standard"],
        cwd=REPO_ROOT,
        capture_output=True,
        check=True,
    ).stdout.decode("utf-8", errors="replace")
    return sorted({name for name in out.split("\0") if name})


def is_allowed(rel):
    return (
        rel in PIN_FILES
        or rel in ALLOWED_FILES
        or rel.startswith(ALLOWED_PREFIXES)
        or rel.endswith(ALLOWED_SUFFIXES)
        or Path(rel).name in ALLOWED_NAMES
    )


def extension_block_lines(rel, lines):
    """1-based numbers of the lines in CMakeLists.txt's Pico-extension-owned block, which must stay literal."""
    if rel != "CMakeLists.txt":
        return set()
    start = next((i for i, line in enumerate(lines) if "DO NOT EDIT THE FOLLOWING LINES" in line), None)
    end = next((i for i, line in enumerate(lines) if i > (start or 0) and line.startswith("# ====")), None)
    if start is None or end is None:
        return set()
    return set(range(start + 1, end + 2))


def pinned_commits():
    """The full commit hashes pinned in cmake/pins.cmake (LVGL, Unity) and the JPEGDEC archive's."""
    text = (REPO_ROOT / "cmake" / "pins.cmake").read_text(encoding="utf-8")
    commits = set(re.findall(r"set\(CANARY_(?:LVGL|UNITY)_COMMIT\s+([0-9a-f]{40})\)", text))
    commits |= set(re.findall(r"JPEGDEC/archive/([0-9a-f]{40})\.tar\.gz", text))
    return commits


def build_rules(pins, commits):
    """[(description, line -> match or None)] for everything that must not be repeated."""
    toolchain = pins["ARM_TOOLCHAIN_VERSION"]
    rules = [(f"pinned commit {c[:10]}", re.compile(re.escape(c), re.IGNORECASE).search) for c in sorted(commits)]
    rules.append(
        (
            f"toolchain version {toolchain}",
            re.compile(re.escape(toolchain) + "|" + re.escape(toolchain.replace(".", "_")), re.IGNORECASE).search,
        )
    )
    for key, word in (("PICO_SDK_VERSION", "sdk"), ("PICOTOOL_VERSION", "picotool"), ("NINJA_VERSION", "ninja")):
        version = re.compile(rf"(?<![\d.]){re.escape(pins[key])}(?![\d.]*\d)")

        def on_line_with_word(line, word=word, version=version):
            return word in line.lower() and version.search(line)

        rules.append((f"{key} {pins[key]} next to '{word}'", on_line_with_word))
    return rules


def find_literals(files, rules, read=None):
    """['path:line: what'] for each literal copy found in a file that may not carry one."""
    read = read or (lambda rel: (REPO_ROOT / rel).read_bytes())
    found = []
    for rel in files:
        if is_allowed(rel):
            continue
        try:
            text = read(rel).decode("utf-8")
        except (OSError, UnicodeDecodeError):
            continue  # missing (deleted) or binary
        lines = text.splitlines()
        skip = extension_block_lines(rel, lines)
        for number, line in enumerate(lines, 1):
            if number in skip:
                continue
            for what, rule in rules:
                if rule(line):
                    found.append(f"{rel}:{number}: {what}")
    return found


class PinsSingleSource(unittest.TestCase):
    pins = load_pins()
    commits = pinned_commits()
    rules = build_rules(pins, commits)

    def test_the_pin_files_hold_the_pins(self):
        self.assertEqual(3, len(self.commits), "LVGL, Unity and JPEGDEC commits should be in cmake/pins.cmake")
        for key in ("PICO_SDK_VERSION", "ARM_TOOLCHAIN_VERSION", "PICOTOOL_VERSION", "NINJA_VERSION"):
            self.assertTrue(self.pins[key], key)

    def test_no_pin_is_copied_into_another_file(self):
        found = find_literals(repo_files(), self.rules)
        self.assertEqual([], found, "pins belong in cmake/pins.cmake or versions.env only")

    def test_the_scan_catches_a_copy(self):
        """A planted literal in an otherwise-clean file is reported (guards against a rule that matches nothing)."""
        lvgl = sorted(self.commits)[0]
        samples = {
            "src/x.c": f"/* v9 {lvgl} */\n".encode(),
            "scripts/y.py": f'p = "~/.pico-sdk/sdk/{self.pins["PICO_SDK_VERSION"]}"\n'.encode(),
            "scripts/z.py": f'x = "~/.pico-sdk/toolchain/{self.pins["ARM_TOOLCHAIN_VERSION"].replace(".", "_")}"\n'.encode(),
            "scripts/n.py": f'n = "ninja/v{self.pins["NINJA_VERSION"]}"\n'.encode(),
            "docs/ok.md": f"{lvgl}\n".encode(),
            "src/unrelated.c": f'#define V "{self.pins["PICO_SDK_VERSION"]}"\n'.encode(),
        }
        found = find_literals(sorted(samples), self.rules, read=samples.__getitem__)
        self.assertEqual(
            ["scripts/n.py:1", "scripts/y.py:1", "scripts/z.py:1", "src/x.c:1"],
            sorted({f.rsplit(":", 1)[0] for f in found}),
        )


if __name__ == "__main__":
    unittest.main()
