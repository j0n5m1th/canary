#!/usr/bin/env python3
"""Report RP2350 main-SRAM headroom and scratch-SRAM stack bounds.

Run after scripts/build.py. The main RAM figure includes every allocated ELF
section placed in 0x20000000..0x20080000, including the linker's initial heap
reservation. The core0 scratch stack window and linker reservations for both
cores are reported separately.
"""

import argparse
import re
import shutil
import subprocess
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import board_layout

RAM_ORIGIN = 0x20000000
RAM_LENGTH = 0x80000
RAM_END = RAM_ORIGIN + RAM_LENGTH
SIZE_LINE = re.compile(r"^\s*(\.\S+)\s+(\d+)\s+(\S+)\s*$")
NM_BSS_LINE = re.compile(r"^\s*([0-9a-fA-F]+)\s+([0-9a-fA-F]+)\s+([bB])\s+(.+?)\s*$")
NM_STACK_LINE = re.compile(
    r"^\s*([0-9a-fA-F]+)\s+[A-Za-z]\s+(__StackLimit|__StackTop|__StackBottom|__StackOneTop|__StackOneBottom)\s*$"
)


def find_size_tool():
    found = shutil.which("arm-none-eabi-size")
    if found:
        return found

    toolchain_root = Path.home() / ".pico-sdk" / "toolchain"
    if toolchain_root.is_dir():
        for version in sorted(toolchain_root.iterdir(), key=lambda path: path.name, reverse=True):
            for name in ("arm-none-eabi-size", "arm-none-eabi-size.exe"):
                candidate = version / "bin" / name
                if candidate.is_file():
                    return str(candidate)
    raise FileNotFoundError("arm-none-eabi-size not found on PATH or under ~/.pico-sdk/toolchain")


def find_nm_tool(size_tool):
    sibling = Path(size_tool).with_name("arm-none-eabi-nm" + Path(size_tool).suffix)
    if sibling.is_file():
        return str(sibling)
    found = shutil.which("arm-none-eabi-nm")
    if found:
        return found
    raise FileNotFoundError("arm-none-eabi-nm not found beside arm-none-eabi-size or on PATH")


def parse_sections(output):
    sections = []
    for line in output.splitlines():
        match = SIZE_LINE.match(line)
        if not match:
            continue
        name, size_text, address_text = match.groups()
        try:
            size = int(size_text, 10)
            address = int(address_text, 0)
        except ValueError:
            continue
        if size:
            sections.append((name, size, address))
    return sections


def read_sections(size_tool, elf_path):
    result = subprocess.run(
        [size_tool, "-A", str(elf_path)],
        capture_output=True,
        text=True,
        check=False,
    )
    if result.returncode != 0:
        detail = result.stderr.strip() or result.stdout.strip()
        raise RuntimeError(f"{size_tool} failed for {elf_path}: {detail}")
    return parse_sections(result.stdout)


def read_bss_symbols(nm_tool, elf_path):
    result = subprocess.run(
        [nm_tool, "-S", "--size-sort", "-C", str(elf_path)],
        capture_output=True,
        text=True,
        check=False,
    )
    if result.returncode != 0:
        detail = result.stderr.strip() or result.stdout.strip()
        raise RuntimeError(f"{nm_tool} failed for {elf_path}: {detail}")

    symbols = []
    for line in result.stdout.splitlines():
        match = NM_BSS_LINE.match(line)
        if not match:
            continue
        address_text, size_text, _, name = match.groups()
        address = int(address_text, 16)
        size = int(size_text, 16)
        if size > 0 and RAM_ORIGIN <= address < RAM_END and address + size <= RAM_END and not name.startswith("__"):
            symbols.append((name, size, address))
    return sorted(symbols, key=lambda symbol: symbol[1], reverse=True)


def read_stack_bounds(nm_tool, elf_path):
    result = subprocess.run(
        [nm_tool, "-n", str(elf_path)],
        capture_output=True,
        text=True,
        check=False,
    )
    if result.returncode != 0:
        detail = result.stderr.strip() or result.stdout.strip()
        raise RuntimeError(f"{nm_tool} failed for {elf_path}: {detail}")

    bounds = {}
    for line in result.stdout.splitlines():
        match = NM_STACK_LINE.match(line)
        if match:
            address_text, name = match.groups()
            bounds[name] = int(address_text, 16)
    return bounds


def summarize(sections):
    ram_sections = [
        (name, size, address)
        for name, size, address in sections
        if RAM_ORIGIN <= address < RAM_END and address + size <= RAM_END
    ]
    out_of_range = [
        (name, size, address)
        for name, size, address in sections
        if RAM_ORIGIN <= address < RAM_END and address + size > RAM_END
    ]
    if out_of_range:
        details = ", ".join(f"{name}@0x{address:08x}+{size}" for name, size, address in out_of_range)
        raise ValueError(f"ELF sections extend past main SRAM: {details}")
    if not ram_sections:
        raise ValueError("ELF has no allocated sections in the RP2350 main SRAM region")

    high_end = max(address + size for _, size, address in ram_sections)
    used = high_end - RAM_ORIGIN
    by_name = {name: size for name, size, _ in ram_sections}
    stacks = {name: size for name, size, _ in sections if name in {".stack_dummy", ".stack1_dummy"}}
    return used, RAM_LENGTH - used, by_name, stacks


def format_kib(size):
    return f"{size / 1024:.1f} KiB"


def elf_for(build_dir, board):
    """The ELF of a board: in `build_dir` for the default board, in `<build_dir>-<id>` for the others,
    named by what that build's canary-board.json says (else by the naming rule, scripts/build.py)."""
    directory = board_layout.board_build_dir(build_dir, board)
    info = board_layout.read_board_json(directory)
    name = info["output_name"] if info else board_layout.output_name(board)
    return directory / f"{name}.elf"


def should_skip(board, elf_path, requested_all):
    """A board other than the default is optional when reporting every board; asking for it by name
    still fails."""
    return requested_all and board != board_layout.default_board() and not elf_path.is_file()


def report_target(label, elf_path, size_tool, nm_tool):
    if not elf_path.is_file():
        raise FileNotFoundError(f"missing {elf_path}; build that board first (python scripts/build.py --board <id>)")
    sections = read_sections(size_tool, elf_path)
    used, headroom, by_name, stacks = summarize(sections)
    percent = 100.0 * used / RAM_LENGTH
    print(f"{label}: {format_kib(used)} / {format_kib(RAM_LENGTH)} main SRAM ({percent:.1f}%), {headroom:,} B headroom")
    print(
        "  .data {data}, .bss {bss}, .uninitialized_data {uninit}, .heap {heap}".format(
            data=format_kib(by_name.get(".data", 0)),
            bss=format_kib(by_name.get(".bss", 0)),
            uninit=format_kib(by_name.get(".uninitialized_data", 0)),
            heap=format_kib(by_name.get(".heap", 0)),
        )
    )
    if stacks:
        total_stack = sum(stacks.values())
        print(
            "  scratch SRAM stack reservations: "
            + ", ".join(f"{name} {format_kib(size)}" for name, size in sorted(stacks.items()))
            + f" (total {format_kib(total_stack)})"
        )
    stack_bounds = read_stack_bounds(nm_tool, elf_path)
    required_stack_symbols = {"__StackLimit", "__StackTop", "__StackBottom", "__StackOneTop", "__StackOneBottom"}
    missing_stack_symbols = required_stack_symbols.difference(stack_bounds)
    if missing_stack_symbols:
        missing = ", ".join(sorted(missing_stack_symbols))
        raise ValueError(f"missing stack-bound symbols in {elf_path}: {missing}")
    core0_window = stack_bounds["__StackTop"] - stack_bounds["__StackLimit"]
    core0_reserved = stack_bounds["__StackTop"] - stack_bounds["__StackBottom"]
    core1_reserved = stack_bounds["__StackOneTop"] - stack_bounds["__StackOneBottom"]
    if core0_window <= 0 or core0_reserved < 0 or core0_reserved > core0_window:
        raise ValueError(f"invalid core0 stack bounds in {elf_path}: {stack_bounds}")
    if core1_reserved < 0:
        raise ValueError(f"invalid core1 stack bounds in {elf_path}: {stack_bounds}")
    print(
        "  scratch stack windows: "
        f"core0 {format_kib(core0_window)} ({format_kib(core0_reserved)} reserved), "
        f"default core1 {format_kib(core1_reserved)}"
    )
    bss_symbols = read_bss_symbols(nm_tool, elf_path)
    if bss_symbols:
        print("  largest main-SRAM BSS symbols:")
        for name, size, address in bss_symbols[:8]:
            print(f"    {format_kib(size):>9}  0x{address:08x}  {name}")
    if headroom < 8 * 1024:
        print("  WARNING: main-SRAM headroom is under 8 KiB; verify allocations before adding buffers.")
    return headroom


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    board_layout.add_board_argument(parser, allow_all=True)
    parser.add_argument(
        "--build-dir",
        type=Path,
        default=Path(board_layout.DEV_BUILD_DIR),
        help="Build directory of the default board (build-release for the release build); another "
        "board's is <build-dir>-<id>.",
    )
    parser.add_argument("--size-tool", help="Explicit arm-none-eabi-size executable path.")
    floor = parser.add_mutually_exclusive_group()
    floor.add_argument(
        "--min-headroom",
        type=int,
        metavar="BYTES",
        help="Exit 1 if any reported board has less main-SRAM headroom than this (CI uses it as a gate).",
    )
    floor.add_argument(
        "--board-floor",
        action="store_true",
        help="Exit 1 if a reported board has less headroom than its own floor "
        "(min_headroom in its canary-board.json, from CANARY_BOARD_MIN_HEADROOM in board.cmake).",
    )
    args = parser.parse_args()

    board = args.board
    requested_all = board == "all"
    boards = board_layout.known_boards() if requested_all else [board or board_layout.default_board()]
    try:
        size_tool = args.size_tool or find_size_tool()
        nm_tool = find_nm_tool(size_tool)
        too_tight = []
        for each in boards:
            elf_path = elf_for(args.build_dir, each)
            if should_skip(each, elf_path, requested_all):
                print(f"{each}: skipped ({elf_path} not built)")
                continue
            headroom = report_target(elf_path.stem, elf_path, size_tool, nm_tool)
            minimum = args.min_headroom
            if args.board_floor:
                info = board_layout.read_board_json(elf_path.parent)
                if info is None:
                    raise FileNotFoundError(f"missing {elf_path.parent / board_layout.BOARD_JSON}")
                minimum = info["min_headroom"]
            if minimum is not None and headroom < minimum:
                too_tight.append(f"{each}: {headroom:,} B headroom is under the {minimum:,} B minimum")
        if too_tight:
            for line in too_tight:
                print(f"ERROR: {line}", file=sys.stderr)
            return 1
    except (FileNotFoundError, RuntimeError, ValueError) as exc:
        print(f"ERROR: {exc}", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
