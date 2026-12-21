#!/usr/bin/env python3
"""Fast syntax check of the firmware sources, without a full build.

Reruns each project translation unit's recorded compile command from
build/compile_commands.json with -fsyntax-only, in parallel. Prints only failures.

  python scripts/syntax-check.py                    # every file under src/
  python scripts/syntax-check.py src/nt4/foo.c ...  # only these files
  python scripts/syntax-check.py --build-dir build-release

Needs the compiler on PATH the same way the build does; run `python scripts/build.py` once first
to create compile_commands.json.
"""

import argparse
import concurrent.futures
import json
import os
import re
import subprocess
import sys
import tempfile
from pathlib import Path

REPO_ROOT = Path(__file__).resolve().parent.parent
SKIP = ("src/img/field26_img.c",)


def norm(path):
    return os.path.normcase(os.path.abspath(path)).replace("\\", "/")


def is_project_source(path):
    rel = os.path.relpath(path, REPO_ROOT).replace("\\", "/")
    if rel in SKIP or rel.startswith("..") or "_deps/" in rel:
        return False
    return rel.startswith("src/")


def syntax_only(command):
    """Split a recorded command into (compiler, arguments) with outputs dropped, -fsyntax-only added."""
    command = re.sub(r"\s-o\s+\S+", "", command)
    command = re.sub(r"\s-M(?:D|MD)\b", "", command)
    command = re.sub(r"\s-M[TF]\s+\S+", "", command)
    # Compilers accept forward slashes on Windows; a response file would eat the backslashes.
    command = re.sub(r'\\(?!")', "/", command.strip())
    if command[0] in "\"'":
        end = command.index(command[0], 1)
        compiler, rest = command[1:end], command[end + 1 :]
    else:
        compiler, _, rest = command.partition(" ")
    return compiler, rest + " -fsyntax-only"


def check(entry):
    """Compile through a response file: the full command line exceeds the Windows limit."""
    compiler, args = syntax_only(entry["command"])
    # Close the file before the compiler reads it (Windows cannot reopen an open temp file).
    with tempfile.NamedTemporaryFile("w", suffix=".rsp", delete=False) as rsp:
        rsp.write(args)
    try:
        result = subprocess.run(
            [compiler, "@" + rsp.name],
            cwd=entry["directory"],
            capture_output=True,
            text=True,
            errors="replace",
        )
    finally:
        os.unlink(rsp.name)
    return entry["file"], result.returncode, (result.stdout + result.stderr).strip()


def unique_by_file(entries):
    """One entry per source (a build directory holds one board, so a file normally appears once)."""
    chosen = {}
    for e in entries:
        chosen.setdefault(norm(e["file"]), e)
    return list(chosen.values())


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("files", nargs="*", help="check only these files")
    parser.add_argument("--build-dir", default="build", help="CMake build dir holding compile_commands.json")
    parser.add_argument("-j", "--jobs", type=int, default=os.cpu_count() or 4)
    args = parser.parse_args()

    build_dir = Path(args.build_dir)
    if not build_dir.is_absolute():
        build_dir = REPO_ROOT / build_dir
    db_path = build_dir / "compile_commands.json"
    if not db_path.is_file():
        print(f"{db_path} not found: run `python scripts/build.py` once to create it", file=sys.stderr)
        return 2

    entries = [e for e in json.loads(db_path.read_text(encoding="utf-8")) if is_project_source(e["file"])]
    entries = unique_by_file(entries)
    if args.files:
        wanted = {norm(f) for f in args.files}
        entries = [e for e in entries if norm(e["file"]) in wanted]
        missing = wanted - {norm(e["file"]) for e in entries}
        if missing:
            print(
                "not in compile_commands.json (not a firmware source?): " + ", ".join(sorted(missing)), file=sys.stderr
            )
            return 2
    if not entries:
        print("no files to check", file=sys.stderr)
        return 2

    failed = 0
    with concurrent.futures.ThreadPoolExecutor(max_workers=args.jobs) as pool:
        for path, code, output in pool.map(check, entries):
            if code != 0:
                failed += 1
                print(f"FAIL {os.path.relpath(path, REPO_ROOT)}\n{output}\n")
    if failed:
        print(f"syntax-check: {failed} of {len(entries)} file(s) failed", file=sys.stderr)
        return 1
    print(f"syntax-check: {len(entries)} file(s) OK")
    return 0


if __name__ == "__main__":
    sys.exit(main())
