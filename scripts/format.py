#!/usr/bin/env python3
"""Format (or check) the repo's code: C/C++ with clang-format, Python with ruff, and LF line endings.

    python scripts/format.py                 # fix everything fixable, in place; report what is left
    python scripts/format.py --check         # change nothing; exit 1 listing what needs fixing (CI)
    python scripts/format.py path/a.cpp ...  # only these files (what the pre-commit hook passes)

Fixing means: C/C++ reformatted by clang-format, Python reformatted by ruff, CR line endings
rewritten to LF, and the ruff lint's safe auto-fixes applied (unused imports and the like). The
lint covers real bugs only (syntax errors, unused or undefined names); a finding it cannot fix
itself is printed and the exit status is 1, because only you can decide what the code should do.

One place decides what is formatted, so the pre-commit hook, CI and a hand run always agree:
the rules are `.clang-format` (C/C++) and `ruff.toml` (Python), the tool versions are pinned in
`scripts/requirements-dev.txt` (`pip install -r scripts/requirements-dev.txt`), and the files that
are deliberately left alone are listed in EXCLUDED below.

Line endings: every tracked text file (any extension, vendored and generated ones included) must be
LF. A file with CR characters is reported by --check and rewritten to LF otherwise. This is the same
rule `.gitattributes` applies when git writes files (`* text=auto eol=lf`); the check catches an editor
that left CRLF in the working tree before git normalizes it behind your back.

Exit status: 0 = clean (or formatted), 1 = --check found work to do or a lint finding, 2 = a tool
is missing or failed.
"""

import argparse
import fnmatch
import os
import re
import shutil
import subprocess
import sys
from pathlib import Path

REPO_ROOT = Path(__file__).resolve().parent.parent

CPP_SUFFIXES = {".c", ".cc", ".cpp", ".h", ".hpp"}
PY_SUFFIXES = {".py"}

# Never reformatted, and their line endings never touched: generated or vendored code whose
# layout is not ours to own, and test data whose exact bytes are the point.
EXCLUDED = (
    "src/img/field26_img.c",  # 4.9 MB generated image data
    "src/img/field26_img.h",
    "vendor/fatfs/*",  # vendored FatFs (ffconf.h edited for this project)
    "site/*",  # TypeScript; has its own typecheck
    "tests/data/pages/*",  # page-definition corpus: exact bytes on purpose (CR, BOM, bad UTF-8)
)


def tracked_files():
    out = subprocess.run(["git", "ls-files", "-z"], cwd=REPO_ROOT, capture_output=True, check=True).stdout.decode(
        "utf-8"
    )
    return [f for f in out.split("\0") if f]


def is_excluded(rel):
    rel = rel.replace("\\", "/")
    return any(fnmatch.fnmatch(rel, pattern) for pattern in EXCLUDED)


def select(paths):
    """Repo-relative paths -> (cpp files, python files), honoring EXCLUDED."""
    cpp, py = [], []
    for rel in paths:
        rel = Path(rel).as_posix() if not Path(rel).is_absolute() else Path(rel).relative_to(REPO_ROOT).as_posix()
        if is_excluded(rel) or not (REPO_ROOT / rel).is_file():
            continue
        suffix = Path(rel).suffix
        if suffix in CPP_SUFFIXES:
            cpp.append(rel)
        elif suffix in PY_SUFFIXES:
            py.append(rel)
    return cpp, py


def to_rel(path):
    p = Path(path)
    return (p.relative_to(REPO_ROOT) if p.is_absolute() else p).as_posix()


def run_line_endings(paths, check):
    """Every tracked text file is LF. Binary files (any NUL byte) are left alone."""
    bad = []
    for rel in paths:
        path = REPO_ROOT / to_rel(rel)
        if is_excluded(to_rel(rel)) or not path.is_file():
            continue
        data = path.read_bytes()
        if b"\x00" in data or b"\r" not in data:
            continue
        bad.append(to_rel(rel))
        if not check:
            path.write_bytes(data.replace(b"\r\n", b"\n"))
    if bad and check:
        print("line endings: these files contain CR characters (they must be LF):")
        for f in bad:
            print("  " + f)
        return 1
    return 0


def pinned_versions():
    """{tool: version} from scripts/requirements-dev.txt (`name==x.y.z` lines)."""
    pins = {}
    for line in (REPO_ROOT / "scripts" / "requirements-dev.txt").read_text(encoding="utf-8").splitlines():
        match = re.match(r"^([A-Za-z0-9_.-]+)==([0-9][0-9A-Za-z.]*)\s*$", line.strip())
        if match:
            pins[match.group(1).lower().replace("_", "-")] = match.group(2)
    return pins


def tool_version(cmd):
    """The version number a tool prints for --version, or None."""
    probe = subprocess.run(cmd + ["--version"], capture_output=True, text=True)
    match = re.search(r"\d+\.\d+\.\d+", probe.stdout + probe.stderr) if probe.returncode == 0 else None
    return match.group(0) if match else None


def candidates(name, module):
    """Where a pinned tool may be: the pip package of THIS interpreter first, then PATH.

    PATH alone is not safe: a Visual Studio or LLVM install ahead of the pip console script's folder
    supplies another clang-format (a different version formats differently), and a CI runner's PATH
    rarely includes the user-site Scripts folder the pip package installed into.
    """
    found = []
    if name == "clang-format":
        try:
            import clang_format  # the pip wheel: the binary sits next to the package

            exe = (
                Path(clang_format.__file__).parent / "data" / "bin" / ("clang-format.exe" if os.name == "nt" else name)
            )
            if exe.is_file():
                found.append([str(exe)])
        except ImportError:
            pass
    elif module:
        found.append([sys.executable, "-m", module])
    exe = shutil.which(name)
    if exe:
        found.append([exe])
    return found


def find_tool(name, module=None):
    """The command for a pinned tool, verified against its pin in requirements-dev.txt.

    The first candidate with the pinned version wins. A tool that exists only in another version is an
    error, not a silent fallback: formatting with the wrong version is how a clean tree fails CI.
    """
    want = pinned_versions().get(name)
    seen = []
    for cmd in candidates(name, module):
        version = tool_version(cmd)
        if version is None:
            continue
        if want is None or version == want:
            return cmd
        seen.append(f"{' '.join(cmd)} is {version}")
    if seen:
        sys.exit(
            f"format.py: need {name}=={want} (scripts/requirements-dev.txt) but found: {'; '.join(seen)}. "
            "Install the pinned tools: pip install -r scripts/requirements-dev.txt"
        )
    sys.exit(f"format.py: {name} not found. Install the pinned tools: pip install -r scripts/requirements-dev.txt")


def chunks(items, size):
    for i in range(0, len(items), size):
        yield items[i : i + size]


def run_clang_format(files, check):
    if not files:
        return 0
    base = find_tool("clang-format", "clang_format")
    print(f"format.py: clang-format {tool_version(base)} ({base[0]})")
    bad = []
    for batch in chunks(files, 40):
        if check:
            # --dry-run -Werror makes a would-change file fail; --ferror-limit=0 keeps going.
            result = subprocess.run(
                base + ["--style=file", "--dry-run", "-Werror", "--ferror-limit=1"] + batch,
                cwd=REPO_ROOT,
                capture_output=True,
                text=True,
            )
            if result.returncode != 0:
                # Re-check per file so the report names exactly the files that differ.
                for f in batch:
                    one = subprocess.run(
                        base + ["--style=file", "--dry-run", "-Werror", "--ferror-limit=1", f],
                        cwd=REPO_ROOT,
                        capture_output=True,
                        text=True,
                    )
                    if one.returncode != 0:
                        bad.append(f)
        else:
            result = subprocess.run(base + ["--style=file", "-i"] + batch, cwd=REPO_ROOT)
            if result.returncode != 0:
                return 2
    if bad:
        print("clang-format: these files are not formatted:")
        for f in bad:
            print("  " + f)
        return 1
    return 0


def run_ruff(files, check):
    if not files:
        return 0
    base = find_tool("ruff", "ruff")
    print(f"format.py: ruff {tool_version(base)} ({' '.join(base)})")
    status = 0
    # Lint first: its safe fixes (an unused import) change the text the formatter then lays out.
    # --check only reports; otherwise the fixable findings are fixed and the rest printed.
    result = subprocess.run(base + ["check", "--quiet"] + ([] if check else ["--fix"]) + files, cwd=REPO_ROOT)
    if result.returncode != 0:
        status = 1
    cmd = base + ["format"] + (["--check"] if check else ["--quiet"]) + files
    result = subprocess.run(cmd, cwd=REPO_ROOT, capture_output=check, text=True)
    if result.returncode != 0:
        if check:
            print("ruff format: these files are not formatted:")
            for line in (result.stdout + result.stderr).splitlines():
                if line.startswith("Would reformat: "):
                    print("  " + line[len("Would reformat: ") :])
        status = 1
    return status


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("files", nargs="*", help="only these files (default: every tracked file)")
    parser.add_argument("--check", action="store_true", help="change nothing; exit 1 if any file needs formatting")
    args = parser.parse_args()

    paths = args.files or tracked_files()
    cpp, py = select(paths)
    # Line endings first: the formatters then see LF input.
    status = run_line_endings(paths, args.check)
    status = max(status, run_clang_format(cpp, args.check), run_ruff(py, args.check))
    if status == 0:
        verb = "formatted" if not args.check else "already formatted"
        print(f"format.py: {len(cpp)} C/C++ and {len(py)} Python file(s) {verb}.")
    return status


if __name__ == "__main__":
    sys.exit(main())
