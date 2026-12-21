#!/usr/bin/env python3
"""One-time developer setup: the pinned formatter/linter and the git pre-commit hook.

    python scripts/setup-dev.py           # install the tools and the hook
    python scripts/setup-dev.py --check   # only report whether both are in place (changes nothing)
    python scripts/setup-dev.py --doctor  # report every tool a build needs (changes nothing)
    python scripts/setup-dev.py --fetch-toolchain  # opt in: download the Pico SDK, Arm toolchain, picotool

--doctor prints one line per requirement (CMake, Ninja, the Arm toolchain, the Pico SDK, a host compiler,
the Python packages, picotool, the git hook): what it found, and the fix for this OS when it is missing.
It exits non-zero only when something a firmware build needs is missing; the host compiler, packages, hook
and picotool are reported but never fail it. Versions come from versions.env.

--fetch-toolchain downloads into ~/.pico-sdk/ and verifies a SHA-256 for every archive (a commit hash for
the SDK) from versions.env; it refuses to start while those are still placeholders. `--dry-run` only
prints what it would fetch. It is never run by the plain command. `--toolchain-home DIR` moves the install
to DIR/.pico-sdk (for a CI runner that must not touch the user's home) and writes DIR/toolchain.env.

Git does not version-control hooks, so a fresh clone has none; this installs the one in
.pre-commit-config.yaml (it runs `scripts/format.py` on the files you commit). The hook lives in the
repository's shared hooks directory, so it is installed ONCE per clone and covers every branch and
every `git worktree` of that clone; you do not reinstall it per branch. A second clone needs its own
install. CI runs `scripts/format.py --check` on every push regardless, so a skipped install is caught
there instead of on your machine.
"""

import argparse
import subprocess
import sys
from pathlib import Path

import toolchain_doctor
import toolchain_fetch
from pins import load_pins

REPO_ROOT = Path(__file__).resolve().parent.parent


def hooks_dir():
    out = subprocess.run(
        ["git", "rev-parse", "--git-path", "hooks"], cwd=REPO_ROOT, capture_output=True, text=True, check=True
    ).stdout.strip()
    path = Path(out)
    return path if path.is_absolute() else REPO_ROOT / path


def hook_installed():
    hook = hooks_dir() / "pre-commit"
    return hook.is_file() and "pre-commit" in hook.read_text(encoding="utf-8", errors="ignore")


def tools_installed():
    for module in ("clang_format", "ruff", "pre_commit"):
        if subprocess.run([sys.executable, "-m", module, "--version"], capture_output=True).returncode != 0:
            return False
    return True


def hook_check():
    try:
        installed = hook_installed()
        where = hooks_dir()
    except (OSError, subprocess.SubprocessError):
        return toolchain_doctor.Check(
            "git pre-commit hook",
            toolchain_doctor.RECOMMENDED,
            toolchain_doctor.FAIL,
            "git is not available here",
            "install Git",
        )
    return toolchain_doctor.Check(
        "git pre-commit hook",
        toolchain_doctor.RECOMMENDED,
        toolchain_doctor.OK if installed else toolchain_doctor.FAIL,
        f"installed ({where})" if installed else f"not installed in {where}",
        "" if installed else "python scripts/setup-dev.py",
    )


def doctor():
    """Prints the full report; returns 1 if anything a firmware build needs is missing."""
    return toolchain_doctor.report(toolchain_doctor.collect_checks() + [hook_check()])


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--check", action="store_true", help="report only; change nothing")
    parser.add_argument("--doctor", action="store_true", help="report every tool a build needs; change nothing")
    parser.add_argument(
        "--fetch-toolchain",
        action="store_true",
        help="download the Pico SDK, Arm toolchain and picotool into ~/.pico-sdk (opt-in, hash-verified)",
    )
    parser.add_argument(
        "--toolchain-home",
        metavar="DIR",
        help="with --fetch-toolchain: use DIR/.pico-sdk instead of ~/.pico-sdk and write DIR/toolchain.env "
        "(PICO_SDK_PATH, ARM_TOOLCHAIN_DIR, PICOTOOL_ROOT as KEY=value lines); CI's fetch-toolchain action uses it",
    )
    parser.add_argument(
        "--dry-run", action="store_true", help="with --fetch-toolchain: print the plan, download nothing"
    )
    args = parser.parse_args()

    if args.dry_run and not args.fetch_toolchain:
        parser.error("--dry-run only goes with --fetch-toolchain")
    if args.toolchain_home and not args.fetch_toolchain:
        parser.error("--toolchain-home only goes with --fetch-toolchain")
    if args.fetch_toolchain and args.toolchain_home:
        home = Path(args.toolchain_home).resolve()
        env, pins = toolchain_doctor.Env(home=home), load_pins()
        code = toolchain_fetch.fetch_toolchain(env, pins, dry_run=args.dry_run)
        if code == 0 and not args.dry_run:
            lines = [f"{key}={value}" for key, value in toolchain_fetch.install_paths(env, pins).items()]
            text = "\n".join(lines) + "\n"
            (home / "toolchain.env").write_text(text, encoding="utf-8", newline="\n")
        return code
    if args.fetch_toolchain:
        code = toolchain_fetch.fetch_toolchain(toolchain_doctor.Env(), load_pins(), dry_run=args.dry_run)
        return code or (0 if args.dry_run else doctor())
    if args.doctor:
        return doctor()

    if args.check:
        tools, hook = tools_installed(), hook_installed()
        print(f"formatter/linter/pre-commit installed: {'yes' if tools else 'NO  (python scripts/setup-dev.py)'}")
        print(
            f"git pre-commit hook installed ({hooks_dir()}): {'yes' if hook else 'NO  (python scripts/setup-dev.py)'}"
        )
        return 0 if tools and hook else 1

    subprocess.run(
        [sys.executable, "-m", "pip", "install", "-r", "scripts/requirements-dev.txt"], cwd=REPO_ROOT, check=True
    )
    subprocess.run([sys.executable, "-m", "pre_commit", "install"], cwd=REPO_ROOT, check=True)
    print("Done. Commits now run scripts/format.py on the staged files; `python scripts/format.py` runs it by hand.")
    print("\nBuild prerequisites (`python scripts/setup-dev.py --doctor` prints this again):")
    doctor()
    return 0


if __name__ == "__main__":
    sys.exit(main())
