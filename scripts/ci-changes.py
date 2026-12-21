#!/usr/bin/env python3
"""Say which CI jobs a change needs, so CI does not build or test what the change cannot affect.

    python scripts/ci-changes.py --base <rev>                  # prints firmware=..., native=..., site=..., sanitize=...
    python scripts/ci-changes.py --base <rev> --github-output  # also appends those lines to $GITHUB_OUTPUT

The change is `git diff --name-only <base> HEAD`. Each output is `true` or `false`:

    firmware  the firmware (development and release images) can differ: build it and check the SRAM headroom
    native    the host C/C++ suite (ctest), the golden images and the sanitizer build can differ
    site      the web site, its WebAssembly page builder or the Systemcore package can differ
    sanitize  network-facing code (parsers, clients, the log store), a fuzz harness, a host test or the build
              configuration changed: a pull request runs the ASan + UBSan build only then (master runs it for any
              native change)

The Python tests (tests/scripts/, which also check the docs, links and glossary) are cheap and always run,
so a change that is only documentation still gets them. When the diff cannot be worked out (an empty or
all-zero base, a new branch, a git failure) every output is `true`: when in doubt, test everything. So is a
change to .github/ or this script: a change to CI is validated by running all of CI.
"""

import argparse
import os
import subprocess
import sys

# Places no C/C++ build or test reads: documentation, the site, notes, examples, reference material and tooling
# that is not part of any build. (docs/ and examples/ feed the site and the Python tests, not the C++ tests.)
NATIVE_IGNORED_DIRS = (
    "docs/",
    "notes/",
    "site/",
    "examples/",
    "reference/",
    "img/",
    "ipk/",
    "tools/promo/",
    "tools/pagebuilder/",
    "scripts/dev/",
    "scripts/systemcore/",
    ".claude/",
    ".vscode/",
    "docker/",
)
# Places the firmware build, the release image and the SRAM headroom checks never read: the above plus the
# host tests and the host-only tools. Everything else (src/, CMakeLists.txt, ld/, cmake/, scripts/,
# versions.env, VERSION, ...) counts as firmware.
FIRMWARE_IGNORED_DIRS = NATIVE_IGNORED_DIRS + ("tests/", "tools/")
# Files in the repository root that no build or test reads: the documents, and the container files (checked only by
# the Python tests).
NON_BUILD_ROOT_FILES = (
    "CHANGELOG.md",
    "CLAUDE.md",
    "CONTEXT.md",
    "CONTRIBUTING.md",
    "README.md",
    "ROADMAP.md",
    "SECURITY.md",
    ".dockerignore",
    "docker-compose.yml",
)

# What the site build and its tests read besides site/: the repository docs it renders (CHANGELOG.md is its
# release-notes page), the example pages, the page test corpus (tests/data/pages/, which site/test replays against
# the WebAssembly validator), the golden images it shows, the page code and fakes the WebAssembly module compiles
# (tools/lv_preview/real_page_sources.cmake) and the packaging scripts. All of src/ counts, matching the wasm cache
# key in ci.yml (which hashes src/**, tests/fakes/**, cmake/pins.cmake and lv_conf.h).
SITE_DIRS = (
    "site/",
    "docs/",
    "examples/",
    "ipk/",
    "tools/pagebuilder/",
    "tools/lv_preview/",
    "tests/golden/",
    "tests/fakes/",
    "tests/data/pages/",
    "src/",
)
SITE_FILES = (
    "scripts/build-pagebuilder-wasm.py",
    "scripts/build-ipk.py",
    "versions.env",
    "VERSION",
    "lv_conf.h",
    "cmake/pins.cmake",
    "CHANGELOG.md",
)

# Network-facing code, where a memory error is most costly: the parsers, the network clients and the log store
# (the fuzz harnesses, tests/fuzz/, are covered by SANITIZE_BUILD_DIRS below). fuzz.yml's `paths:` must list the same directories (the `src/` ones): a test
# pins that.
SANITIZE_DIRS = (
    "src/nt4/",
    "src/camera/",
    "src/radio/",
    "src/alerts/",
    "src/systemcore_diag/",
    "src/pkg_version/",
    "src/systemcore_control/",
    "src/log_store/",
    "src/wpilib/",
    "src/network/",
    "src/pages/",
    "scripts/run-fuzz.py",
)
# What changes how the sanitizer build compiles or what it runs, whatever the source: the host tests themselves
# (test code trips UBSan too) and the build configuration. tests/scripts/ (Python) and tests/golden/ (images) are
# not compiled into it.
SANITIZE_BUILD_DIRS = ("tests/", "cmake/")
SANITIZE_BUILD_NOT_DIRS = ("tests/scripts/", "tests/golden/")
SANITIZE_BUILD_FILES = ("CMakeLists.txt", "lv_conf.h", "versions.env")


FLAGS = ("firmware", "native", "site", "sanitize")


def norm(path):
    return path.replace("\\", "/")


def outside(paths, ignored_dirs):
    """True when some path is neither under an ignored directory nor a root document."""
    return any(not (norm(p).startswith(ignored_dirs) or norm(p) in NON_BUILD_ROOT_FILES) for p in paths)


def firmware_changed(paths):
    return outside(paths, FIRMWARE_IGNORED_DIRS)


def native_changed(paths):
    return outside(paths, NATIVE_IGNORED_DIRS)


def site_changed(paths):
    return any(norm(p).startswith(SITE_DIRS) or norm(p) in SITE_FILES for p in paths)


def sanitize_changed(paths):
    for path in map(norm, paths):
        if path.startswith(SANITIZE_DIRS) or path in SANITIZE_BUILD_FILES:
            return True
        if path.startswith(SANITIZE_BUILD_DIRS) and not path.startswith(SANITIZE_BUILD_NOT_DIRS):
            return True
    return False


def classify(paths):
    """{output name: bool} for the list of changed files; None means the change is unknown (everything runs)."""
    # A change to the CI setup itself runs everything.
    if paths is None or any(norm(p).startswith(".github/") or norm(p) == "scripts/ci-changes.py" for p in paths):
        return dict.fromkeys(FLAGS, True)
    return {
        "firmware": firmware_changed(paths),
        "native": native_changed(paths),
        "site": site_changed(paths),
        "sanitize": sanitize_changed(paths),
    }


def changed_files(base):
    """The files changed from `base` to HEAD, or None when that cannot be worked out."""
    if not base or set(base) == {"0"}:
        return None
    result = subprocess.run(
        ["git", "diff", "--name-only", "--no-renames", base, "HEAD"], capture_output=True, text=True, check=False
    )
    if result.returncode != 0:
        return None
    return [line for line in result.stdout.splitlines() if line.strip()]


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument(
        "--base", default="", help="the revision to compare HEAD with (empty: assume everything changed)"
    )
    parser.add_argument("--github-output", action="store_true", help="append the outputs to $GITHUB_OUTPUT")
    args = parser.parse_args(argv)

    flags = classify(changed_files(args.base))
    lines = [f"{name}={'true' if value else 'false'}" for name, value in flags.items()]
    if args.github_output:
        with open(os.environ["GITHUB_OUTPUT"], "a", encoding="utf-8", newline="\n") as out:
            out.write("\n".join(lines) + "\n")
    print("\n".join(lines))
    return 0


if __name__ == "__main__":
    sys.exit(main())
