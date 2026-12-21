#!/usr/bin/env python3
"""Break down the firmware's main-SRAM use by owner, and measure what a change saved.

scripts/report-memory.py answers "how much headroom is left?". This answers "where did
the rest of the 512 KiB go, and what did my change move?". It reads the linker map
(build/canary.elf.map, written by every build) and attributes every byte of main SRAM
(0x20000000..0x20080000) to the object file that owns it, then rolls the objects up into
a few named groups (display buffers, the NT4 topic table, the LVGL pool, code that runs
from SRAM, ...). The headroom figure comes from report-memory.py, so the two always agree.

Typical measuring loop (see docs/internals/memory.md):

    python ./scripts/build.py
    python ./scripts/memory-map.py --save build/before.json     # snapshot the baseline
    ... make a memory change ...
    python ./scripts/build.py
    python ./scripts/memory-map.py --compare build/before.json  # per-group / per-object deltas

Other uses:

    python ./scripts/memory-map.py                      # the map: groups, kinds, top objects, top symbols
    python ./scripts/memory-map.py --top 60 --symbols 40
    python ./scripts/memory-map.py --board lcd147              # another board (build.py --board lcd147 first)
    python ./scripts/memory-map.py --json               # the report as JSON on stdout

Kinds: "code" is program text that the linker placed in SRAM (the objects listed in
ld/default_text_excludes.incl.in plus the board's text_excludes.incl, which run from SRAM instead of flash), "bss" is zeroed
statics, "data" is initialized statics, "padding" is alignment. The groups are defined by
GROUP_RULES below: add a rule when a new subsystem gets a noticeable buffer.
"""

import argparse
import collections
import datetime
import importlib.util
import json
import re
import subprocess
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import board_layout

RAM_ORIGIN = 0x20000000
RAM_LENGTH = 0x80000
RAM_END = RAM_ORIGIN + RAM_LENGTH
SNAPSHOT_VERSION = 1

# (group name, kinds the rule applies to or None for any, regex matched against the object label).
# The first matching rule wins; anything unmatched falls into the "Other ..." groups below.
GROUP_RULES = [
    (
        "Display buffers (render + rotate + blit)",
        {"bss", "data"},
        rf"^board_({'|'.join(board_layout.known_boards())})\.cpp\.obj$|waveshare|st7789|co5300",
    ),
    (
        "NT4 (topic table, string pool, client)",
        {"bss", "data"},
        r"^(nt4_(topics|subscriptions|announce|binary_frame|msgpack|clock_sync)|networktables_ws)\.c\.obj$",
    ),
    ("LVGL memory pool", {"bss", "data"}, r"lv_mem_core_builtin"),
    ("JPEG decoder state", {"bss", "data"}, r"^camera_jpeg\.c\.obj$"),
    (
        "USB + lwIP networking",
        {"bss", "data"},
        r"^(main|usb_netif|debug_log_udp|memp|mem|pbuf|tcp[a-z_]*|udp|ip4[a-z_]*|netif|etharp|dns|dhcp|ecm_rndis_device"
        r"|dcd_rp2040|usbd[a-z_]*|dhserver|cdc_device|net_device|tusb[a-z_]*)\.c(pp)?\.obj$",
    ),
    ("Alerts", {"bss", "data"}, r"^alerts_[a-z_]+\.c\.obj$|^lv_alerts_list\.cpp\.obj$"),
    ("Custom + camera pages", {"bss", "data"}, r"^(custom_pages|camera_pages|camera_stream)\.cpp\.obj$"),
    ("Code in SRAM: LVGL", {"code"}, r"^liblvgl\.a:"),
    ("Code in SRAM: JPEG decoder", {"code"}, r"jpeg"),
    ("Code in SRAM: libc / libgcc", {"code"}, r"^lib(g|c|gcc|m|nosys)[a-z_]*\.a:"),
    ("Code in SRAM: firmware, USB, lwIP, SDK", {"code"}, r".*"),
]
OTHER_GROUP = "Other (small statics, libc, SDK)"
PADDING_GROUP = "Alignment padding"

_SECTION_PREFIX_KINDS = (
    (".text", "code"),
    (".time_critical", "code"),
    (".ram_vector", "code"),
    (".gnu.linkonce.t", "code"),
    (".rodata", "rodata"),
    (".bss", "bss"),
    ("COMMON", "bss"),
    (".uninit", "bss"),
    (".data", "data"),
    (".tdata", "data"),
    (".persistent", "data"),
)


class Section:
    """One input section the linker placed in main SRAM."""

    __slots__ = ("address", "size", "name", "obj")

    def __init__(self, address, size, name, obj):
        self.address = address
        self.size = size
        self.name = name
        self.obj = obj


def object_label(raw):
    """ "path/to/liblvgl.a(lv_obj_style.c.obj)" -> "liblvgl.a:lv_obj_style.c.obj"; a path -> its basename."""
    raw = raw.strip().replace("\\", "/")
    match = re.search(r"(lib[^/\s]*\.a)\((.*?)\)", raw)
    if match:
        return f"{match.group(1)}:{match.group(2)}"
    return raw.split("/")[-1] if "/" in raw else raw


def parse_map(text):
    """Every input section in the map that lands in main SRAM (size > 0), in map order.

    The map lists an input section either on one line (name, address, size, object) or with
    the name alone on one line and the rest on the next; "*fill*" lines are alignment padding.
    """
    lines = text.splitlines()
    start = 0
    for index, line in enumerate(lines):
        if line.startswith("Linker script and memory map"):
            start = index + 1
            break
    sections = []
    i = start
    count = len(lines)
    while i < count:
        line = lines[i]
        one = re.match(r"^ (\.\S+|COMMON)\s+(0x[0-9a-f]+)\s+(0x[0-9a-f]+)\s+(.*\S)\s*$", line)
        alone = re.match(r"^ (\.\S+|COMMON)\s*$", line)
        fill = re.match(r"^ \*fill\*\s+(0x[0-9a-f]+)\s+(0x[0-9a-f]+)", line)
        if one:
            sections.append(
                Section(int(one.group(2), 16), int(one.group(3), 16), one.group(1), object_label(one.group(4)))
            )
        elif alone and i + 1 < count:
            nxt = re.match(r"^\s+(0x[0-9a-f]+)\s+(0x[0-9a-f]+)\s+(.*\S)\s*$", lines[i + 1])
            if nxt:
                sections.append(
                    Section(int(nxt.group(1), 16), int(nxt.group(2), 16), alone.group(1), object_label(nxt.group(3)))
                )
                i += 1
        elif fill:
            sections.append(Section(int(fill.group(1), 16), int(fill.group(2), 16), "*fill*", "*fill*"))
        i += 1
    return [s for s in sections if RAM_ORIGIN <= s.address < RAM_END and s.size > 0]


def kind_of(section_name):
    if section_name == "*fill*":
        return "padding"
    for prefix, kind in _SECTION_PREFIX_KINDS:
        if section_name.startswith(prefix):
            return kind
    return "other"


def group_of(obj, kind):
    """The named group an (object, kind) pair rolls up into."""
    if kind == "padding":
        return PADDING_GROUP
    for name, kinds, pattern in GROUP_RULES:
        if (kinds is None or kind in kinds) and re.search(pattern, obj):
            return name
    return OTHER_GROUP


def build_report(sections):
    """Aggregate parsed sections: bytes by kind, by group and by object (with a kind split)."""
    kinds = collections.Counter()
    groups = collections.Counter()
    objects = collections.defaultdict(collections.Counter)
    for section in sections:
        kind = kind_of(section.name)
        kinds[kind] += section.size
        groups[group_of(section.obj, kind)] += section.size
        objects[section.obj][kind] += section.size
    return {
        "total": sum(kinds.values()),
        "kinds": dict(kinds),
        "groups": dict(groups),
        "objects": {obj: {"total": sum(c.values()), "kinds": dict(c)} for obj, c in objects.items()},
    }


def read_symbols(nm_tool, elf_path, top):
    """The `top` largest main-SRAM symbols: [(name, size, address), ...]."""
    result = subprocess.run(
        [nm_tool, "-S", "--size-sort", "-C", str(elf_path)], capture_output=True, text=True, check=False
    )
    if result.returncode != 0:
        raise RuntimeError(f"{nm_tool} failed for {elf_path}: {(result.stderr or result.stdout).strip()}")
    symbols = []
    for line in result.stdout.splitlines():
        match = re.match(r"^\s*([0-9a-fA-F]+)\s+([0-9a-fA-F]+)\s+([A-Za-z])\s+(.+?)\s*$", line)
        if not match:
            continue
        address, size = int(match.group(1), 16), int(match.group(2), 16)
        name = match.group(4)
        if size > 0 and RAM_ORIGIN <= address < RAM_END and address + size <= RAM_END and not name.startswith("__"):
            symbols.append((name, size, address))
    symbols.sort(key=lambda s: s[1], reverse=True)
    return symbols[:top]


def load_report_memory():
    """scripts/report-memory.py as a module (its filename has a hyphen, so no plain import)."""
    path = Path(__file__).resolve().parent / "report-memory.py"
    spec = importlib.util.spec_from_file_location("report_memory", path)
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


def git_commit():
    try:
        out = subprocess.run(
            ["git", "rev-parse", "--short", "HEAD"],
            capture_output=True,
            text=True,
            cwd=Path(__file__).resolve().parent,
            check=False,
        )
        return out.stdout.strip() or "unknown"
    except OSError:
        return "unknown"


def kib(size):
    return f"{size / 1024:8.1f}"


def delta_text(delta):
    return f"{delta:+,d}" if delta else "0"


def compare_counters(before, after):
    """[(name, before, after, delta)] over the union of keys, largest absolute change first."""
    rows = []
    for name in set(before) | set(after):
        b, a = before.get(name, 0), after.get(name, 0)
        rows.append((name, b, a, a - b))
    rows.sort(key=lambda r: (-abs(r[3]), r[0]))
    return rows


def make_snapshot(target, report, headroom, used, symbols, keep_objects):
    objects = sorted(report["objects"].items(), key=lambda kv: -kv[1]["total"])[:keep_objects]
    return {
        "version": SNAPSHOT_VERSION,
        "target": target,
        "commit": git_commit(),
        "created": datetime.datetime.now().isoformat(timespec="seconds"),
        "headroom": headroom,
        "used": used,
        "total_parsed": report["total"],
        "kinds": report["kinds"],
        "groups": report["groups"],
        "objects": {name: info["total"] for name, info in objects},
        "symbols": {name: size for name, size, _ in symbols},
    }


def print_report(target, report, headroom, used, symbols, top):
    total = report["total"]
    print(
        f"{target}: {used / 1024:.1f} KiB of {RAM_LENGTH // 1024} KiB main SRAM used, "
        f"{headroom:,} B headroom (report-memory.py)"
    )
    print(f"linker map accounts for {total:,} B ({total / 1024:.1f} KiB) in {len(report['objects'])} objects\n")
    print("By group:")
    print(f"  {'bytes':>9}  {'KiB':>8}  {'%':>5}  group")
    for name, size in sorted(report["groups"].items(), key=lambda kv: -kv[1]):
        print(f"  {size:9,d}  {kib(size)}  {size / RAM_LENGTH * 100:5.1f}  {name}")
    print("\nBy kind:")
    for name, size in sorted(report["kinds"].items(), key=lambda kv: -kv[1]):
        print(f"  {size:9,d}  {kib(size)}  {name}")
    print(f"\nTop {top} objects:")
    print(f"  {'bytes':>9}  object  (kind split)")
    ranked = sorted(report["objects"].items(), key=lambda kv: -kv[1]["total"])[:top]
    for name, info in ranked:
        split = " ".join(f"{k}={v:,}" for k, v in sorted(info["kinds"].items(), key=lambda kv: -kv[1]))
        print(f"  {info['total']:9,d}  {name}  ({split})")
    if symbols:
        print(f"\nTop {len(symbols)} symbols:")
        for name, size, address in symbols:
            print(f"  {size:9,d}  0x{address:08x}  {name}")


def print_compare(target, snapshot, report, headroom, used, symbols):
    print(
        f"{target}: compared with snapshot of {snapshot.get('target', '?')} "
        f"@ {snapshot.get('commit', '?')} ({snapshot.get('created', '?')})"
    )
    head_delta = headroom - snapshot.get("headroom", headroom)
    print(
        f"headroom: {snapshot.get('headroom', 0):,} B -> {headroom:,} B  ({delta_text(head_delta)} B)"
        f"   used: {delta_text(used - snapshot.get('used', used))} B\n"
    )
    print("By group (before -> after, delta):")
    for name, b, a, d in compare_counters(snapshot.get("groups", {}), report["groups"]):
        if d or b or a:
            print(f"  {delta_text(d):>9}  {b:9,d} -> {a:9,d}  {name}")
    print("\nBy kind:")
    for name, b, a, d in compare_counters(snapshot.get("kinds", {}), report["kinds"]):
        print(f"  {delta_text(d):>9}  {b:9,d} -> {a:9,d}  {name}")
    # Only objects the snapshot kept (its largest) are comparable one for one; a missing one is new or shrank away.
    after_objects = {name: info["total"] for name, info in report["objects"].items()}
    rows = [r for r in compare_counters(snapshot.get("objects", {}), after_objects) if r[3]]
    print("\nObjects that changed (largest change first):")
    for name, b, a, d in rows[:25]:
        print(f"  {delta_text(d):>9}  {b:9,d} -> {a:9,d}  {name}")
    if not rows:
        print("  (none)")
    before_symbols = snapshot.get("symbols", {})
    symbol_rows = [r for r in compare_counters(before_symbols, {n: s for n, s, _ in symbols}) if r[3]]
    if symbol_rows:
        print("\nSymbols that changed:")
        for name, b, a, d in symbol_rows[:15]:
            print(f"  {delta_text(d):>9}  {b:9,d} -> {a:9,d}  {name}")


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    board_layout.add_board_argument(parser)
    parser.add_argument(
        "--build-dir",
        type=Path,
        default=Path(board_layout.DEV_BUILD_DIR),
        help="Build directory of the default board (build-release for the release build); another "
        "board's is <build-dir>-<id>.",
    )
    parser.add_argument("--top", type=int, default=25, help="How many objects to list (default 25).")
    parser.add_argument(
        "--symbols", type=int, default=20, help="How many largest symbols to list (default 20, 0 = none)."
    )
    parser.add_argument(
        "--save", type=Path, metavar="PATH", help="Write a JSON snapshot to PATH (for --compare later)."
    )
    parser.add_argument(
        "--snapshot-objects",
        type=int,
        default=150,
        help="How many of the largest objects a snapshot keeps (default 150).",
    )
    parser.add_argument("--compare", type=Path, metavar="PATH", help="Compare this build against a snapshot.")
    parser.add_argument("--json", action="store_true", help="Print the report as JSON instead of text.")
    parser.add_argument("--size-tool", help="Explicit arm-none-eabi-size executable path.")
    args = parser.parse_args(argv)

    board = args.board or board_layout.default_board()
    build_dir = board_layout.board_build_dir(args.build_dir, board)
    info = board_layout.read_board_json(build_dir)
    name = info["output_name"] if info else board_layout.output_name(board)
    args.label = name  # the label in reports and snapshots
    map_path = build_dir / f"{name}.elf.map"
    elf_path = build_dir / f"{name}.elf"
    try:
        if not map_path.is_file():
            raise FileNotFoundError(f"{map_path} not found: run `python ./scripts/build.py --board {board}` first")
        rm = load_report_memory()
        size_tool = args.size_tool or rm.find_size_tool()
        nm_tool = rm.find_nm_tool(size_tool)
        used, headroom, _, _ = rm.summarize(rm.read_sections(size_tool, elf_path))
        report = build_report(parse_map(map_path.read_text(encoding="utf-8", errors="replace")))
        symbol_count = max(args.symbols, 60 if args.save else 0, 40 if args.compare else 0)
        symbols = read_symbols(nm_tool, elf_path, symbol_count) if symbol_count else []
        snapshot = None
        if args.compare:
            snapshot = json.loads(args.compare.read_text(encoding="utf-8"))
    except (FileNotFoundError, RuntimeError, ValueError, OSError, json.JSONDecodeError) as exc:
        print(f"ERROR: {exc}", file=sys.stderr)
        return 1

    if args.save:
        args.save.parent.mkdir(parents=True, exist_ok=True)
        data = make_snapshot(args.label, report, headroom, used, symbols, args.snapshot_objects)
        args.save.write_text(json.dumps(data, indent=1, sort_keys=True) + "\n", encoding="utf-8")
        print(
            f"saved snapshot: {args.save} ({args.label} @ {data['commit']}, headroom {headroom:,} B)",
            file=sys.stderr if args.json else sys.stdout,
        )
    if args.json:
        data = make_snapshot(args.label, report, headroom, used, symbols[: args.symbols], len(report["objects"]))
        print(json.dumps(data, indent=1, sort_keys=True))
    elif snapshot is not None:
        print_compare(args.label, snapshot, report, headroom, used, symbols)
    elif not args.save:
        print_report(args.label, report, headroom, used, symbols[: args.symbols], args.top)
    return 0


if __name__ == "__main__":
    sys.exit(main())
