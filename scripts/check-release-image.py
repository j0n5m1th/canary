#!/usr/bin/env python3
"""Fails if a firmware image that is about to be distributed still contains debug-log text.

A release build (scripts/build.py --release) compiles every debug-log line out of the
image (src/debug_log.h), because those lines describe the firmware's internals. This
checks that it worked, on the staged .uf2 (or raw .bin) files, so a call site that
bypasses the compile-out -- a new direct printf, a log helper that is not behind the
macros -- is caught before an image is published.

How: every log line in the source starts with a "[Tag] " prefix ("[NT4] closing: %s",
"[PageManager] activated ..."). The set of tags is discovered from the source tree
(string literals starting with "[Tag] " on a line that calls a log or printf function),
and the image must contain none of them followed by a space, nor any of EXTRA_MARKERS
(distinctive fragments of messages that carry no tag). Strings shown on the screen (the
alert level prefixes "[HIGH] ...", page labels) are not log lines and are not matched.

It also fails on any build-machine path: this checkout's absolute path, the user's home
directory, or anything shaped like an absolute path (a drive letter, /Users/, /home/). Those
come from __FILE__ in assert-style macros, and a release build maps them away
(-ffile-prefix-map in CMakeLists.txt), so their presence means that scrub stopped working.

Usage: check-release-image.py IMAGE.uf2 [IMAGE.uf2 ...]
Exit status 0 = clean, 1 = leaked text found, 2 = unreadable input.
"""

import argparse
import re
import struct
import sys
from pathlib import Path

PATH_PATTERNS = (
    re.compile(rb"[A-Za-z]:[/\\][A-Za-z0-9_.\- ]+[/\\]"),  # C:/Users/..., D:\\work\\...
    re.compile(rb"/(?:Users|home)/[A-Za-z0-9_.\-]+/"),  # /Users/name/, /home/name/
)

REPO_ROOT = Path(__file__).resolve().parent.parent

UF2_MAGIC_START0 = 0x0A324655
UF2_MAGIC_START1 = 0x9E5D5157
UF2_MAGIC_END = 0x0AB16F30
UF2_BLOCK_SIZE = 512
UF2_FLAG_NOT_MAIN_FLASH = 0x00000001

# Fragments of log messages that have no "[Tag] " prefix, or whose tag alone is too
# generic to search for. Kept short and distinctive.
EXTRA_MARKERS = (
    "tcp_write failed",
    "tcp_connect failed",
    "netif_add failed",
    "subscription frame exceeds buffer",
    "WebSocket handshake validation",
    # The dev post-mortem's field names; a release image prints the same values bare.
    "cfsr=",
    "dmairq=",
    "e0o%lx",
    # The unauthenticated network BOOTSEL trigger is a dev-build feature only.
    "BootselMode",
)

# Where log calls live.
SOURCE_GLOBS = ("src/**/*.c", "src/**/*.cpp", "src/**/*.h")

# A line that logs: the log/printf functions and the DEBUG_LOG_TRACE macro.
LOG_CALL = re.compile(r"debug_log|DEBUG_LOG|printf\s*\(")
# The first string literal on such a line, when it starts with a "[Tag] " prefix.
TAGGED_LITERAL = re.compile(r'"\[([A-Za-z][A-Za-z0-9_:]*)\] ')


# boot_trace_mark("label") calls: a release image records a file/line code instead, so none of
# the labels (which name display bring-up steps and boot order) may be in it.
BOOT_LABEL = re.compile(r'boot_trace_mark\(\s*"([^"]{4,})"')


class ImageError(Exception):
    pass


def read_image(path):
    """The firmware bytes of a .uf2 (payloads joined in address order) or a raw .bin."""
    data = Path(path).read_bytes()
    if Path(path).suffix.lower() != ".uf2":
        return data
    if len(data) % UF2_BLOCK_SIZE != 0:
        raise ImageError(f"{path}: size {len(data)} is not a multiple of {UF2_BLOCK_SIZE}")
    chunks = {}
    for offset in range(0, len(data), UF2_BLOCK_SIZE):
        block = data[offset : offset + UF2_BLOCK_SIZE]
        magic0, magic1, flags, address, size = struct.unpack_from("<IIIII", block, 0)
        (magic_end,) = struct.unpack_from("<I", block, UF2_BLOCK_SIZE - 4)
        if magic0 != UF2_MAGIC_START0 or magic1 != UF2_MAGIC_START1 or magic_end != UF2_MAGIC_END:
            raise ImageError(f"{path}: block at offset {offset} is not a UF2 block")
        if flags & UF2_FLAG_NOT_MAIN_FLASH:
            continue
        if size > 476:
            raise ImageError(f"{path}: block at offset {offset} claims {size} payload bytes")
        chunks[address] = block[32 : 32 + size]
    # Joined, so a string that straddles two blocks is still one string.
    return b"".join(chunks[address] for address in sorted(chunks))


def discover_tags(repo_root=REPO_ROOT):
    """Every "[Tag]" that a log or printf line in the source starts a message with."""
    tags = set()
    for pattern in SOURCE_GLOBS:
        for path in repo_root.glob(pattern):
            try:
                text = path.read_text(encoding="utf-8", errors="replace")
            except OSError:
                continue
            for line in text.splitlines():
                if LOG_CALL.search(line):
                    match = TAGGED_LITERAL.search(line)
                    if match:
                        tags.add(match.group(1))
    return tags


def discover_boot_labels(repo_root=REPO_ROOT):
    """Every label passed to boot_trace_mark() in the source tree."""
    labels = set()
    for pattern in SOURCE_GLOBS:
        for path in repo_root.glob(pattern):
            try:
                text = path.read_text(encoding="utf-8", errors="replace")
            except OSError:
                continue
            labels.update(BOOT_LABEL.findall(text))
    return labels


def find_leaks(image, tags, extra_markers=EXTRA_MARKERS):
    """The markers present in image, as readable strings (empty = clean)."""
    leaks = []
    for tag in sorted(tags):
        marker = f"[{tag}] ".encode("ascii")
        if marker in image:
            leaks.append(marker.decode("ascii").rstrip())
    for marker in extra_markers:
        if marker.encode("ascii") in image:
            leaks.append(marker)
    return leaks


def find_label_leaks(image, labels):
    """The boot-trace labels present in image (empty = clean)."""
    return [label for label in sorted(labels) if label.encode("utf-8", "replace") in image]


def find_path_leaks(image, repo_root=REPO_ROOT, home=None):
    """Build-machine paths present in image, as readable strings (empty = clean)."""
    home = Path.home() if home is None else home
    leaks = []
    exact = {str(repo_root), str(repo_root).replace("\\", "/"), str(home), str(home).replace("\\", "/")}
    for text in sorted(exact):
        if text and text.encode("utf-8", "replace") in image:
            leaks.append(text)
    for pattern in PATH_PATTERNS:
        for match in pattern.finditer(image):
            shown = match.group(0).decode("ascii", "replace")
            if shown not in leaks:
                leaks.append(shown)
            if len(leaks) >= 50:
                return leaks
    return leaks


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("images", nargs="+", help="release .uf2 (or .bin) files to check")
    args = parser.parse_args(argv)

    tags = discover_tags()
    if not tags:
        print(
            "check-release-image: found no log tags in the source tree; the check would pass vacuously, refusing",
            file=sys.stderr,
        )
        return 2
    boot_labels = discover_boot_labels()
    if not boot_labels:
        print(
            "check-release-image: found no boot_trace_mark() labels in the source tree; refusing to pass vacuously",
            file=sys.stderr,
        )
        return 2
    status = 0
    for path in args.images:
        try:
            image = read_image(path)
        except (ImageError, OSError) as error:
            print(f"check-release-image: {error}", file=sys.stderr)
            return 2
        leaks = find_leaks(image, tags) + find_label_leaks(image, boot_labels)
        path_leaks = find_path_leaks(image)
        if leaks:
            shown = ", ".join(leaks[:8]) + (f", ... ({len(leaks)} in all)" if len(leaks) > 8 else "")
            print(f"FAIL {Path(path).name}: debug-log text is still in the image: {shown}")
            status = 1
        if path_leaks:
            shown = ", ".join(path_leaks[:5]) + (f", ... ({len(path_leaks)} in all)" if len(path_leaks) > 5 else "")
            print(f"FAIL {Path(path).name}: build-machine paths are still in the image: {shown}")
            status = 1
        if not leaks and not path_leaks:
            print(
                f"ok   {Path(path).name}: {len(image):,} bytes, none of {len(tags)} log tags, "
                f"{len(EXTRA_MARKERS)} markers or build paths present"
            )
    return status


if __name__ == "__main__":
    sys.exit(main())
