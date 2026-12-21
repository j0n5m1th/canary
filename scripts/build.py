#!/usr/bin/env python3
"""Configure and build the firmware in build/.

--board <id> picks one of the directories under src/boards/ (default: src/boards/default_board.txt, the
RP2350-Touch-AMOLED-1.64, the only supported board). Each board builds in its own directory --
build/ for the default, build-<id>/ for the others -- so no directory ever holds two boards'
images (scripts/flash-bootsel.py's docstring records the wrong-board UF2 that once caused). The
default board's image is canary.elf/.uf2, any other board's canary-<id>.elf/.uf2. `--board all`
builds every board, each in its own directory.

--release builds the firmware that is distributed to users instead of the
development firmware: see "Builds, releases and the web site" in docs/architecture.md. It uses its own
build directory (build-release/, so the development build/ is untouched),
compiles every debug-log line out of the image, refuses the diagnostic
options, then stages ONLY the .uf2 files (plus SHA256SUMS.txt) in
dist/release/ and fails the build if the staged images still contain log
text (scripts/check-release-image.py). The matching .elf, which maps a
field crash back to source, stays in build-release/ and is never shipped.
"""

import argparse
import datetime
import hashlib
import json
import shutil
import sys
from pathlib import Path

import board_layout
import toolchain_doctor
from fs_util import force_rmtree
from quiet_subprocess import run_step

BOARDS_DIR = board_layout.BOARDS_DIR
known_boards = board_layout.known_boards
default_board = board_layout.default_board
build_dir_name = board_layout.build_dir_name

# Where --release stages what is distributed, and its own build directory.
RELEASE_BUILD_DIR = board_layout.RELEASE_BUILD_DIR
RELEASE_DIST_DIR = Path("dist") / "release"


def stage_release(repo_root, build_dirs, log_path):
    """Copies the .uf2 of each built board (and nothing else) into dist/release/, writes
    SHA256SUMS.txt and runs the image check. Returns a process exit code. The UF2's name is what
    the build says (canary-board.json), so it follows the board's output name."""
    dist = repo_root / RELEASE_DIST_DIR
    if dist.exists():
        force_rmtree(dist)
    dist.mkdir(parents=True)
    sums = []
    staged = []
    for build_dir in build_dirs:
        name = json.loads((build_dir / "canary-board.json").read_text(encoding="utf-8"))["output_name"]
        source = build_dir / f"{name}.uf2"
        if not source.exists():
            print(f"!! release: {source} was not produced", file=sys.stderr)
            return 1
        destination = dist / source.name
        shutil.copyfile(source, destination)
        digest = hashlib.sha256(destination.read_bytes()).hexdigest()
        sums.append(f"{digest}  {destination.name}")
        staged.append(destination)
    (dist / "SHA256SUMS.txt").write_text("\n".join(sums) + "\n", encoding="utf-8")
    return run_step(
        [sys.executable, str(repo_root / "scripts" / "check-release-image.py"), *map(str, staged)],
        log_path,
        "release image check",
    )


def preset_name(release):
    """The configure/build preset in CMakePresets.json that this build starts from."""
    return "release" if release else "dev"


def cache_variables(args):
    """Every CMake cache variable this build sets, as (name, value) pairs. The same set and
    defaults as the preset's cacheVariables (tests/scripts/test_cmake_presets.py checks that), so
    a bare `cmake --preset dev` and a default build.py run configure identically."""
    return [
        ("CMAKE_BUILD_TYPE", args.build_type),
        ("CANARY_ALLOW_DEBUG", "ON" if args.build_type == "Debug" else "OFF"),
        ("CANARY_STACK_WATERMARK", "ON" if args.stack_watermark else "OFF"),
        ("CANARY_PC_SAMPLE", "ON" if args.pc_sample else "OFF"),
        ("CANARY_PC_SAMPLE_COUNT", str(args.pc_sample_count)),
        ("CANARY_DISPLAY_POWER_MANAGEMENT", "ON" if args.display_power == "on" else "OFF"),
        ("CANARY_PAGE_TRANSITIONS", "ON" if args.page_transitions == "on" else "OFF"),
        ("CANARY_BOARD", args.board),
        ("CANARY_RELEASE", "ON" if args.release else "OFF"),
        ("CANARY_WERROR", "ON" if args.werror else "OFF"),
        ("CANARY_PAGE_LOADER_MAX_PAGES", str(args.page_limit) if args.page_limit > 0 else ""),
    ]


def board_argument(value):
    """A --board value: a board, 'all', or the template (accepted so that CMake can say 'copy me')."""
    boards = known_boards()
    if value in boards or value in ("all", board_layout.TEMPLATE_BOARD):
        return value
    raise argparse.ArgumentTypeError(f"invalid board {value!r}: choose from {', '.join(boards + ['all'])}")


def build_parser():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--clean", action="store_true", help="Remove build/ before configuring")
    parser.add_argument(
        "--board",
        type=board_argument,
        metavar="BOARD",
        default=default_board(),
        help=f"Board to build for, one of {', '.join(known_boards())} (default: {default_board()}, the only "
        "supported one); 'all' builds every board, each in its own directory.",
    )
    parser.add_argument(
        "--build-type",
        choices=["Release", "Debug", "RelWithDebInfo", "MinSizeRel"],
        default="Release",
        help=(
            "CMAKE_BUILD_TYPE. Release is the default and what flight firmware "
            "must use; Debug drops -DNDEBUG, which turns the SDK's and TinyUSB's "
            "assert()s into BKPT traps that hard-fault a board with no debugger "
            "attached."
        ),
    )
    parser.add_argument(
        "--stack-watermark",
        action="store_true",
        help="Enable diagnostic main/core1 stack high-water reporting.",
    )
    parser.add_argument(
        "--pc-sample",
        action="store_true",
        help="Enable the diagnostic PC-sampling profiler.",
    )
    parser.add_argument(
        "--page-transitions",
        choices=["on", "off"],
        default="on",
        help="Slide the new page in when a swipe changes the page (default: on). 'off' makes "
        "pages change instantly; the animation is src/pages/page_transition.h.",
    )
    parser.add_argument(
        "--display-power",
        choices=["on", "off"],
        default="on",
        help="Screen dimming / turn-off on the AMOLED board (default: on). 'off' builds a "
        "firmware that never dims or turns the screen off; the policy is "
        "src/display_power/display_power_policy.h.",
    )
    parser.add_argument(
        "--pc-sample-count",
        type=int,
        default=512,
        help="Samples per profiler round (4 bytes each; default: 512).",
    )
    parser.add_argument(
        "--release",
        action="store_true",
        help="Build the firmware that is distributed to users: debug-log text compiled out, "
        "no diagnostic options, UF2s staged in dist/release/ (see the module docstring). "
        "Uses build-release/, not build/.",
    )
    parser.add_argument(
        "--werror",
        action="store_true",
        help="Treat every warning in the project's own sources as an error (CANARY_WERROR; CI "
        "passes it). Third-party code (LVGL, the SDK, lwIP, FatFs, JPEGDEC) is never affected.",
    )
    parser.add_argument(
        "--page-limit",
        type=int,
        default=0,
        metavar="N",
        help="Soak builds only (scripts/dev/page-soak.py): how many custom pages the board holds "
        "(default: the limit in src/pages/page_loader.h). Not for an image that is distributed.",
    )
    parser.add_argument(
        "--verbose",
        "-v",
        action="store_true",
        help="Stream cmake/ninja output live instead of summarizing it (default: "
        "quiet -- full output still goes to build/build.log).",
    )
    return parser


def selected_boards(args):
    """The boards this run builds: every board for --board all, else the one named."""
    return known_boards() if args.board == "all" else [args.board]


def build_board(args, board, repo_root):
    """Configures and builds one board in its own directory. Returns (exit code, build dir)."""
    args = argparse.Namespace(**{**vars(args), "board": board})
    build_dir = repo_root / build_dir_name(board, args.release)

    if args.clean and build_dir.exists():
        force_rmtree(build_dir)

    build_dir.mkdir(parents=True, exist_ok=True)

    log_path = build_dir / "build.log"
    log_path.write_text(
        f"# build.py -- {datetime.datetime.now().isoformat()}\n"
        f"# board={board} build-type={args.build_type} "
        f"stack-watermark={args.stack_watermark} pc-sample={args.pc_sample} "
        f"pc-sample-count={args.pc_sample_count} display-power={args.display_power} "
        f"page-transitions={args.page_transitions} release={args.release}\n",
        encoding="utf-8",
    )

    # The preset (CMakePresets.json) holds the generator, build directory and defaults. Every
    # cache variable is still passed explicitly, every time, rather than left to the preset or
    # to CMakeLists.txt's `if (NOT CMAKE_BUILD_TYPE)` default: those only apply to a *fresh*
    # cache, so a build directory that was ever configured as Debug (or with the profiler on)
    # would stay that way, silently. A Debug build is not merely slower here, it changes
    # behavior: it drops -DNDEBUG (so the SDK's and TinyUSB's assert()s become live BKPT traps
    # that hard-fault a board with no debugger attached) and makes the Pico SDK compile TinyUSB
    # with CFG_TUSB_DEBUG=1, whose logging goes out a blocking UART from inside the USB stack.
    # Both were confirmed on real hardware to take the AMOLED164 board down against a real
    # Systemcore. CMakeLists.txt refuses Debug unless CANARY_ALLOW_DEBUG is ON, so only an
    # explicit --build-type Debug gets past it. A board other than the default is configured
    # from the same preset with its own build directory (-B).
    preset = preset_name(args.release)
    configure_cmd = ["cmake", "--preset", preset, "-B", str(build_dir)]
    configure_cmd += [f"-D{name}={value}" for name, value in cache_variables(args)]
    returncode = run_step(configure_cmd, log_path, "configure", verbose=args.verbose, cwd=repo_root)
    if returncode != 0:
        return returncode, build_dir

    build_cmd = ["cmake", "--build", str(build_dir), "--target", "canary"]
    return run_step(build_cmd, log_path, "build", verbose=args.verbose, cwd=repo_root), build_dir


def main():
    parser = build_parser()
    args = parser.parse_args()
    if args.pc_sample_count < 1:
        parser.error("--pc-sample-count must be a positive integer")
    if args.release:
        # A release image is what users flash and what could be read back from it, so the
        # options that exist to look inside the firmware are refused (CMakeLists.txt
        # refuses them too, for anyone configuring by hand).
        if args.stack_watermark or args.pc_sample:
            parser.error("--release cannot be combined with --stack-watermark or --pc-sample")
        if args.build_type != "Release":
            parser.error("--release needs --build-type Release")
    boards = selected_boards(args)

    # CMake, Ninja and the Arm compiler: the same detection as `setup-dev.py --doctor`, so a missing one
    # is named here with its fix instead of surfacing as a CMake generator error.
    missing = toolchain_doctor.build_prerequisites()
    if missing:
        for check in missing:
            print(toolchain_doctor.format_check(check), file=sys.stderr)
        print("!! cannot build: run `python scripts/setup-dev.py --doctor` for the full list", file=sys.stderr)
        return 1

    repo_root = Path(__file__).resolve().parent.parent
    build_dirs = []
    for board in boards:
        returncode, build_dir = build_board(args, board, repo_root)
        if returncode != 0:
            return returncode
        build_dirs.append(build_dir)
    if not args.release:
        return 0

    returncode = stage_release(repo_root, build_dirs, build_dirs[0] / "build.log")
    if returncode == 0:
        print(
            f"release images staged in {RELEASE_DIST_DIR} (symbol-bearing .elf files stay in "
            f"{RELEASE_BUILD_DIR}*/ and must not be shipped)"
        )
    return returncode


if __name__ == "__main__":
    sys.exit(main())
