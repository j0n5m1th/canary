#!/usr/bin/env python3
"""Comments must not name source files that no longer exist.

Comments in src/, tests/ and tools/ (C, C++ and Python) are scanned for tokens that look
like repo source paths (`dir/name.ext` or `name.ext`, ext one of c, cpp, h, py, md, json, cmake). A
token passes when a file in the repo ends with that path (or, for a bare name, has that base name). The
repo is `git ls-files` plus untracked files git would not ignore, so a file added in the same commit
counts. Names that belong to other projects are in EXTERNAL_NAMES, with the reason.
"""

import io
import re
import subprocess
import tokenize
import unittest
from pathlib import Path

REPO_ROOT = Path(__file__).resolve().parents[2]

SCAN_ROOTS = ("src/", "tests/", "tools/")
SCAN_FILES: set = set()
C_EXTENSIONS = {".c", ".cc", ".cpp", ".h", ".hpp"}
# Never scanned even if tracked: generated output and other projects' sources.
SKIP_PARTS = {"build", "build-release", "dist", "node_modules", "vendor", "third_party"}

# File names a comment may mention that are not in this repo, with where they come from.
EXTERNAL_NAMES = {
    "tusb_config.h": "TinyUSB config; each board/example supplies its own, the SDK looks it up by name",
    "usbd.c": "TinyUSB device stack source, named for its log sites",
    "rp2040_usb.c": "TinyUSB RP2040/RP2350 port source, named for an assertion",
    "bsp/board_api.h": "TinyUSB board-support header that declares its own board_init()",
    "Arduino.h": "Arduino core header that JPEGDEC would include",
    "windows.h": "Win32 system header, named by the host thread fake",
    "unity.h": "Unity test framework header, named by a test fixture",
    "DEV_Config.c": "Waveshare vendor reference driver (not vendored here)",
    "QMI8658.c": "Waveshare vendor reference driver (not vendored here)",
    "FT3168.h": "Waveshare vendor reference driver (not vendored here)",
    "AMOLED_1in64.c": "Waveshare vendor reference driver (not vendored here)",
    "lv_indev.c": "LVGL source, named for the behavior a driver mirrors",
    "lv_led.c": "LVGL source, named for the behavior a theme works around",
    "lv_nuttx_lcd.c": "LVGL source, named as the pattern a driver follows",
    "events.json": "promo_render's --events output, written at run time",
}  # fmt: skip
# Directory prefixes that are build outputs, not sources.
GENERATED_ROOTS = ("build/", "build-release/", "dist/", "tests/build/")

EXTENSIONS = "cpp|cmake|json|hpp|cc|py|md|c|h"
TOKEN = re.compile(
    r"(?<![\w./*:-])((?:\.{1,2}/)*[A-Za-z0-9_][\w./-]*?\.(?:" + EXTENSIONS + r"))(?![\w])"
    r"(?:\.\{([a-z,]+)\})?"
)
BRACE = re.compile(r"((?:[\w./-]*[\w])\.)\{([a-z,]+)\}")


def repo_files():
    out = subprocess.check_output(
        ["git", "ls-files", "--cached", "--others", "--exclude-standard"], cwd=REPO_ROOT, text=True
    )
    return [p for p in out.splitlines() if (REPO_ROOT / p).is_file()]


def should_scan(rel):
    if not (rel in SCAN_FILES or rel.startswith(SCAN_ROOTS)):
        return False
    if SKIP_PARTS & set(rel.split("/")):
        return False
    return Path(rel).suffix in C_EXTENSIONS or rel.endswith(".py")


def c_comments(text):
    """Yield (line_number, comment_text) for each // and /* */ comment, skipping string literals."""
    i, n, line = 0, len(text), 1
    while i < n:
        ch = text[i]
        two = text[i : i + 2]
        if two == "//":
            j = text.find("\n", i)
            j = n if j < 0 else j
            yield line, text[i + 2 : j]
            i = j
        elif two == "/*":
            j = text.find("*/", i + 2)
            j = n if j < 0 else j
            for k, part in enumerate(text[i + 2 : j].split("\n")):
                yield line + k, part
            line += text.count("\n", i, j)
            i = j + 2
        elif ch == '"' or ch == "'":
            # A raw string R"x( ... )x" has no escapes; otherwise honour backslashes.
            raw = ch == '"' and i > 0 and text[i - 1] == "R"
            if raw:
                open_paren = text.find("(", i)
                delim = text[i + 1 : open_paren]
                end = text.find(")" + delim + '"', open_paren)
                end = n if end < 0 else end + len(delim) + 2
                line += text.count("\n", i, end)
                i = end
                continue
            i += 1
            while i < n and text[i] != ch and text[i] != "\n":
                i += 2 if text[i] == "\\" else 1
            i += 1
        else:
            if ch == "\n":
                line += 1
            i += 1


def py_comments(text):
    try:
        for tok in tokenize.generate_tokens(io.StringIO(text).readline):
            if tok.type == tokenize.COMMENT:
                yield tok.start[0], tok.string[1:]
    except (tokenize.TokenError, IndentationError, SyntaxError):
        for number, line in enumerate(text.splitlines(), 1):
            if "#" in line:
                yield number, line.split("#", 1)[1]


def candidates(comment):
    """Repo-path-looking tokens in one comment, with `name.{h,cpp}` expanded."""
    for m in BRACE.finditer(comment):
        for ext in m.group(2).split(","):
            yield m.group(1) + ext
    for m in TOKEN.finditer(comment):
        yield m.group(1)


def normalize(token):
    while token.startswith(("./", "../")):
        token = token.split("/", 1)[1]
    return token


def find_stale():
    files = repo_files()
    paths = set(files)
    names = {p.rsplit("/", 1)[-1] for p in files}
    stale = []
    for rel in files:
        if not should_scan(rel):
            continue
        text = (REPO_ROOT / rel).read_text(encoding="utf-8", errors="replace")
        comments = py_comments(text) if rel.endswith(".py") else c_comments(text)
        for number, comment in comments:
            for raw in candidates(comment):
                token = normalize(raw)
                base = token.rsplit("/", 1)[-1]
                if token.startswith(GENERATED_ROOTS) or token in EXTERNAL_NAMES or base in EXTERNAL_NAMES:
                    continue
                if "/" in token:
                    found = token in paths or any(p.endswith("/" + token) for p in paths)
                else:
                    found = token in names
                if not found:
                    stale.append(f"{rel}:{number}: {raw}")
    return stale


class CommentReferences(unittest.TestCase):
    def test_comments_name_files_that_exist(self):
        stale = find_stale()
        self.assertEqual(
            stale,
            [],
            "comments name files that are not in the repo (fix the comment, or add a genuinely "
            "external name to EXTERNAL_NAMES):\n" + "\n".join(stale),
        )

    def test_scanner_finds_what_it_should(self):
        # A guard on the scanner itself: it must read both comment styles and ignore string literals.
        sample = '// see pages/gone_file.cpp\nint x = 0; /* and gone_two.h */\nconst char *s = "gone_three.h";\n'
        found = [tok for _, c in c_comments(sample) for tok in candidates(c)]
        self.assertEqual(found, ["pages/gone_file.cpp", "gone_two.h"])
        self.assertEqual(list(candidates("a.{h,cpp} b")), ["a.h", "a.cpp"])


if __name__ == "__main__":
    unittest.main(verbosity=1)
