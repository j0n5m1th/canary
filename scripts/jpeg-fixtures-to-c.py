#!/usr/bin/env python3
"""Bake a directory of JPEG files into one C source file for the on-device
camera decode bench (src/camera/camera_bench.cpp, built only with
-DCANARY_CAMERA_BENCH=ON).

Output defines:

    const CameraBenchFixture kCameraBenchFixtures[];
    const size_t kCameraBenchFixtureCount;

The arrays land in flash (.rodata). The bench copies each one into SRAM
before timing it, since a network-received frame would be in SRAM too.

Usage:
    python scripts/jpeg-fixtures-to-c.py <fixture-dir> <out.c>
"""

import sys
from pathlib import Path


def main() -> int:
    if len(sys.argv) != 3:
        print(__doc__)
        return 2
    src_dir = Path(sys.argv[1])
    out_path = Path(sys.argv[2])
    files = sorted(p for p in src_dir.iterdir() if p.suffix.lower() in (".jpg", ".jpeg"))
    if not files:
        print(f"no .jpg files in {src_dir}", file=sys.stderr)
        return 1

    lines = ['#include "camera/camera_bench_fixtures.h"', ""]
    for index, path in enumerate(files):
        data = path.read_bytes()
        lines.append(f"// {path.name}: {len(data)} bytes")
        lines.append(f"static const uint8_t kFixture{index}[{len(data)}] = {{")
        for offset in range(0, len(data), 20):
            lines.append("  " + ",".join(str(b) for b in data[offset : offset + 20]) + ",")
        lines.append("};")
        lines.append("")
    lines.append("const CameraBenchFixture kCameraBenchFixtures[] = {")
    for index, path in enumerate(files):
        lines.append(f'  {{"{path.stem}", kFixture{index}, sizeof(kFixture{index})}},')
    lines.append("};")
    lines.append(
        "const size_t kCameraBenchFixtureCount = sizeof(kCameraBenchFixtures) / sizeof(kCameraBenchFixtures[0]);"
    )

    out_path.parent.mkdir(parents=True, exist_ok=True)
    new_text = "\n".join(lines) + "\n"
    if not out_path.exists() or out_path.read_text() != new_text:
        out_path.write_text(new_text)
    print(f"wrote {len(files)} fixtures to {out_path}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
