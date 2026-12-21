#!/usr/bin/env python3
"""Build and run the host-side unit tests under tests/.

This is a separate, standalone CMake project for the platform-independent
NT4 protocol modules (src/nt4/*.c) -- it configures with whatever C compiler
CMake finds on the host (on Windows, CMake's default Visual Studio generator
locates MSVC on its own), not the arm-none-eabi cross toolchain the firmware
itself builds with.
"""

import argparse
import datetime
import os
import subprocess
import sys
from pathlib import Path

from fs_util import force_rmtree
from quiet_subprocess import run_step


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--clean", action="store_true", help="Remove tests/build before configuring")
    parser.add_argument(
        "--verbose",
        "-v",
        action="store_true",
        help="Stream cmake/ctest output live instead of summarizing it (default: "
        "quiet -- full output still goes to tests/build/run-tests.log).",
    )
    parser.add_argument(
        "--golden",
        action="store_true",
        help="After the unit tests pass, also run the golden-image pixel check "
        "(scripts/golden-images.py check). Opt-in: it builds the LVGL preview "
        "renderer, which the default run does not.",
    )
    parser.add_argument(
        "--werror",
        action="store_true",
        help="Treat every compiler warning in the tests and the sources they build as an error "
        "(CANARY_WERROR; CI passes it).",
    )
    parser.add_argument(
        "--sanitize",
        action="store_true",
        help="Build and run the ctest suite under AddressSanitizer + UndefinedBehaviorSanitizer "
        "(CANARY_SANITIZE; GCC or Clang, so Linux or macOS; own build directory tests/build-san). "
        "Skips the Python tests and the golden-image check, which a sanitizer does not affect.",
    )
    parser.add_argument(
        "--python-only",
        action="store_true",
        help="Run only the behavior-linkage audit and the Python tests (no CMake, no C/C++ build). "
        "CI uses it for a change that cannot affect the C/C++ code, and to run the two halves as separate jobs.",
    )
    parser.add_argument(
        "--skip-python",
        action="store_true",
        help="Skip the Python tests (CI runs them in their own job).",
    )
    args = parser.parse_args()
    if args.sanitize and args.golden:
        parser.error("--sanitize and --golden cannot be combined (the goldens are made without a sanitizer)")
    if args.python_only and (args.sanitize or args.golden or args.skip_python):
        parser.error("--python-only cannot be combined with --sanitize, --golden or --skip-python")

    repo_root = Path(__file__).resolve().parent.parent
    test_dir = repo_root / "tests"
    build_dir = test_dir / ("build-san" if args.sanitize else "build")

    if args.clean and build_dir.exists():
        force_rmtree(build_dir)

    build_dir.mkdir(parents=True, exist_ok=True)
    log_path = build_dir / "run-tests.log"
    log_path.write_text(f"# run-tests.py -- {datetime.datetime.now().isoformat()}\n", encoding="utf-8")

    # Behavior-linkage audit (docs/internals/behavior.md <-> // BEHAVIOR: tags in the test
    # sources, see scripts/check-behavior-links.py). Regenerate the generated
    # CTest LABELS file first so the configure picks up any tag added since
    # it was last written, then fail fast on any linkage problem before
    # spending time building. Output here is already a handful of lines at
    # most, so it isn't worth routing through run_step.
    checker = Path(__file__).resolve().parent / "check-behavior-links.py"
    result = subprocess.run([sys.executable, str(checker), "--write-labels"])
    if result.returncode != 0:
        return result.returncode
    result = subprocess.run([sys.executable, str(checker)])
    if result.returncode != 0:
        return result.returncode

    # Every tests/scripts/test_*.py, discovered, so a new file cannot be left out (CI runs this too).
    # Not under --sanitize: they are Python, and the normal run already covers them.
    if not args.sanitize and not args.skip_python:
        script_tests = test_dir / "scripts"
        print(f"==> python tests: {len(sorted(script_tests.glob('test_*.py')))} test file(s) discovered")
        returncode = run_step(
            [sys.executable, "-m", "unittest", "discover", "-s", str(script_tests), "-p", "test_*.py"],
            log_path,
            "python tests",
            verbose=args.verbose,
        )
        if returncode != 0:
            return returncode
    if args.python_only:
        return 0

    # The presets (tests/CMakePresets.json) hold the build directory, the Debug configuration
    # and ctest's output options. CANARY_WERROR is passed explicitly so a build directory
    # left over from a --werror run does not stay strict.
    preset = "host-tests-sanitize" if args.sanitize else "host-tests"
    steps = [
        (["cmake", "--preset", preset, f"-DCANARY_WERROR={'ON' if args.werror else 'OFF'}"], "configure"),
        (["cmake", "--build", "--preset", preset, "--parallel", str(os.cpu_count() or 2)], "build"),
        (["ctest", "--preset", preset], "ctest"),
    ]
    for cmd, label in steps:
        returncode = run_step(cmd, log_path, label, verbose=args.verbose, cwd=test_dir)
        if returncode != 0:
            return returncode

    if not args.golden:
        return 0

    golden = Path(__file__).resolve().parent / "golden-images.py"
    return run_step([sys.executable, str(golden), "check"], log_path, "golden images", verbose=args.verbose)


if __name__ == "__main__":
    sys.exit(main())
