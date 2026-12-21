#!/usr/bin/env python3
"""Turn the firmware's PC-sampling profiler output into a hot-code report.

Build with CANARY_PC_SAMPLE=1 (build.py --pc-sample; src/diagnostics/pc_sample.cpp), flash, run the
workload, and capture the UDP debug log:

    python scripts/udp-log-listen.py --out profile.log

The firmware then sends "[pcs] <round> <line> <pc> ..." lines: each round
is 8192 program-counter samples taken 2000 times a second (~4 s), sent once
the round is full. Then run:

    python scripts/dev/pc-profile.py profile.log

This reports the share of samples per function and per object file, and
whether each runs from flash (F, through the 16 KB XIP cache) or SRAM (R).
The object view is what ld/default_text_excludes.incl.in is chosen from:
flash objects near the top with a high share per KB are the candidates to
move to RAM. Use --rounds to skip rounds from before the workload started
(each round's line carries its number; see the listener's timestamps).

Needs the build's ELF and linker map (default: build/canary.elf and
build/canary.elf.map). They must be from the exact image that produced
the log, or the addresses won't match.
"""

import argparse
import bisect
import collections
import os
import re
import shutil
import subprocess
import sys

FLASH_START, FLASH_END = 0x10000000, 0x11000000


def parse_args():
    parser = argparse.ArgumentParser(description="Summarize canary PC-sampling profiler output.")
    parser.add_argument("log", help="Captured UDP debug log containing [pcs] lines")
    parser.add_argument("--elf", default="build/canary.elf", help="ELF of the profiled image")
    parser.add_argument("--map", help="Linker map of the profiled image (default: <elf>.map)")
    parser.add_argument("--rounds", help="Only use these sample rounds, e.g. 2-6")
    parser.add_argument("--top", type=int, default=40, help="Rows per table (default: 40)")
    return parser.parse_args()


def find_nm():
    name = "arm-none-eabi-nm"
    found = shutil.which(name)
    if found:
        return found
    base = os.path.expanduser("~/.pico-sdk/toolchain")
    if os.path.isdir(base):
        for version in sorted(os.listdir(base), reverse=True):
            for exe in (name, name + ".exe"):
                path = os.path.join(base, version, "bin", exe)
                if os.path.exists(path):
                    return path
    sys.exit("arm-none-eabi-nm not found on PATH or under ~/.pico-sdk/toolchain")


def read_samples(path, rounds):
    samples = []
    per_round = collections.Counter()
    with open(path, encoding="utf-8", errors="replace") as f:
        for line in f:
            m = re.search(r"\[pcs\] (\d+) (\d+) (.*)", line)
            if not m:
                continue
            r = int(m.group(1))
            if rounds is not None and r not in rounds:
                continue
            # A line cut short in transit ends in a partial value: keep only
            # whole 8-digit ones.
            values = [int(v, 16) for v in m.group(3).split() if len(v) == 8]
            per_round[r] += len(values)
            samples.extend(values)
    return samples, per_round


def read_functions(elf):
    out = subprocess.run([find_nm(), "-n", "-S", "-C", elf], capture_output=True, text=True, check=True).stdout
    funcs = []
    for line in out.splitlines():
        parts = line.split(None, 3)
        if len(parts) == 4 and parts[2] in "tTwW":
            funcs.append((int(parts[0], 16), int(parts[1], 16), parts[3]))
    funcs.sort()
    return funcs


def read_objects(map_path):
    """(address, size, object) for every code input section in the map."""
    ranges = []
    pending = False
    with open(map_path, encoding="utf-8", errors="replace") as f:
        for raw in f:
            line = raw.rstrip("\n")
            # A long section name sits on its own line, with the address,
            # size and object on the next.
            if re.match(r"^ \.(?:text|time_critical)\S*\s*$", line):
                pending = True
                continue
            m = re.match(r"^ (\.(?:text|time_critical)\S*)?\s+0x([0-9a-f]+)\s+0x([0-9a-f]+)\s+(\S.*)$", line)
            if m and (m.group(1) or pending):
                addr, size = int(m.group(2), 16), int(m.group(3), 16)
                if addr and size:
                    ranges.append((addr, size, short_object(m.group(4).strip())))
            pending = False
    ranges.sort()
    return ranges


def short_object(path):
    path = path.replace("\\", "/")
    m = re.search(r"([^/]+\.a)\(([^)]+)\)", path)
    if m:
        return m.group(1) + ":" + m.group(2)
    return path.split("/")[-1]


def lookup(ranges, starts, pc):
    i = bisect.bisect_right(starts, pc) - 1
    if i >= 0 and ranges[i][0] <= pc < ranges[i][0] + max(ranges[i][1], 2):
        return ranges[i]
    return None


def where(addr):
    return "F" if FLASH_START <= addr < FLASH_END else "R"


def main():
    args = parse_args()
    rounds = None
    if args.rounds:
        first, _, last = args.rounds.partition("-")
        rounds = range(int(first), int(last or first) + 1)
    samples, per_round = read_samples(args.log, rounds)
    if not samples:
        sys.exit("no [pcs] samples found (was the image built with CANARY_PC_SAMPLE=1?)")
    total = len(samples)
    in_flash = sum(1 for pc in samples if FLASH_START <= pc < FLASH_END)
    print("rounds: %s" % ", ".join("%d (%d)" % kv for kv in sorted(per_round.items())))
    print("%d samples: %.1f%% flash, %.1f%% RAM\n" % (total, 100 * in_flash / total, 100 * (total - in_flash) / total))

    funcs = read_functions(args.elf)
    func_starts = [f[0] for f in funcs]
    by_func = collections.Counter()
    for pc in samples:
        hit = lookup(funcs, func_starts, pc & ~1)
        by_func[hit if hit else (pc & ~0xFF, 0, "?")] += 1
    print(" share   cum  at   size  function")
    cum = 0
    for (addr, size, name), n in by_func.most_common(args.top):
        cum += n
        print("%5.1f%% %5.1f%%  %s %6d  %s" % (100 * n / total, 100 * cum / total, where(addr), size, name[:100]))

    map_path = args.map or args.elf + ".map"
    if not os.path.exists(map_path):
        print("\n(no linker map at %s: skipping the per-object view)" % map_path)
        return
    objects = read_objects(map_path)
    obj_starts = [o[0] for o in objects]
    obj_size = collections.Counter()
    for addr, size, name in objects:
        obj_size[(name, where(addr))] += size
    by_obj = collections.Counter()
    for pc in samples:
        hit = lookup(objects, obj_starts, pc & ~1)
        by_obj[(hit[2], where(hit[0])) if hit else ("?", where(pc))] += 1
    print("\n share   cum  at   size  %/KB  object")
    cum = 0
    for (name, loc), n in by_obj.most_common(args.top):
        cum += n
        size = obj_size.get((name, loc), 0)
        density = (100 * n / total) / (size / 1024) if size else 0
        print("%5.1f%% %5.1f%%  %s %6d %5.2f  %s" % (100 * n / total, 100 * cum / total, loc, size, density, name))


if __name__ == "__main__":
    main()
