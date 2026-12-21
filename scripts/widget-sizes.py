#!/usr/bin/env python3
"""Contact sheets of one custom-page widget kind at many grid footprints, both orientations.

Renders golden_render's "Sz:<kind>:<cols>x<rows>:<gridcols>x<gridrows>" scene (one widget of the
kind, fixed fake values) for each size, crops each picture to the widget's cell, and tiles them
with a label, so a widget's behavior across sizes can be reviewed at a glance.

  python ./scripts/widget-sizes.py bool num str            # sheets for those kinds
  python ./scripts/widget-sizes.py --all                   # every kind
  python ./scripts/widget-sizes.py num --sizes 4x1 8x2     # chosen spans only

Kinds: bool num str pose volt bar gauge match color cmd sel group.  Output: tools/lv_preview/build/
widget-sizes/<kind>.png.  Needs the golden_render build (python scripts/golden-images.py check
builds it) and Pillow.
"""

import argparse
import subprocess
import sys
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

try:
    from PIL import Image, ImageDraw
except ImportError:  # pragma: no cover
    sys.exit("widget-sizes.py needs Pillow: pip install -r scripts/requirements.txt")

REPO_ROOT = Path(__file__).resolve().parent.parent
BUILD_DIR = REPO_ROOT / "tools" / "lv_preview" / "build"
OUT_DIR = BUILD_DIR / "widget-sizes"

KINDS = (
    "bool",
    "num",
    "str",
    "pose",
    "volt",
    "bar",
    "gauge",
    "match",
    "color",
    "cmd",
    "sel",
    "group",
    "toggle",
    "slider",
)
DEFAULT_SIZES = ("1x1", "2x1", "4x1", "8x1", "2x2", "4x2", "1x4", "1x8", "4x4", "8x4")
GRID = (8, 8)
PANELS = {"landscape": (456, 280), "portrait": (280, 456)}
MARGIN = 14


def build_renderer():
    result = subprocess.run(
        ["cmake", "--build", str(BUILD_DIR), "--config", "Debug", "--target", "golden_render"],
        capture_output=True,
        text=True,
    )
    if result.returncode != 0:
        sys.exit(result.stdout[-3000:] + result.stderr[-2000:])


def find_executable():
    build_renderer()
    for candidate in (
        BUILD_DIR / "Debug" / "golden_render.exe",
        BUILD_DIR / "Debug" / "golden_render",
        BUILD_DIR / "golden_render.exe",
        BUILD_DIR / "golden_render",
    ):
        if candidate.exists():
            return candidate
    sys.exit("golden_render is not built: run `python scripts/golden-images.py check` once")


def render(exe, kind, size, orientation, out, stress=""):
    key = f"Sz:{kind}:{size}:{GRID[0]}x{GRID[1]}" + (f":{stress}" if stress else "")
    result = subprocess.run([str(exe), "render", str(out), key, orientation], capture_output=True, text=True)
    return result.returncode == 0


def bmp_to_image(path):
    return Image.open(path).convert("RGB")


def allowed(kind, size):
    """Whether a page may give `kind` this span at all (the board rejects the page otherwise):
    a button group is at most 4 rows (src/pages/page_def_json.c)."""
    rows = int(size.split("x")[1])
    return not (kind == "group" and rows > 4)


def sheet(exe, kind, sizes, stress=""):
    sizes = [size for size in sizes if allowed(kind, size)]
    work = OUT_DIR / "work"
    work.mkdir(parents=True, exist_ok=True)
    jobs = [(size, o) for o in PANELS for size in sizes]

    def run(job):
        size, orientation = job
        path = work / f"{kind}_{size}_{orientation}.bmp"
        return job, path, render(exe, kind, size, orientation, path, stress)

    with ThreadPoolExecutor(max_workers=8) as pool:
        results = list(pool.map(run, jobs))

    tiles = {}
    for (size, orientation), path, ok in results:
        cols, rows = (int(v) for v in size.split("x"))
        w, h = PANELS[orientation]
        cell_w, cell_h = w / GRID[0], h / GRID[1]
        box = (0, 0, min(w, int(cols * cell_w) + MARGIN), min(h, int(rows * cell_h) + MARGIN))
        tiles[(size, orientation)] = bmp_to_image(path).crop(box) if ok else None

    gap = 10
    rows_out = []
    for orientation in PANELS:
        row_tiles = [(size, tiles[(size, orientation)]) for size in sizes]
        rows_out.append((orientation, row_tiles))
    width = max(sum((t.width if t else 40) + gap for _, t in tl) + gap for _, tl in rows_out)
    heights = [max((t.height if t else 20) for _, t in tl) + 26 for _, tl in rows_out]
    img = Image.new("RGB", (width, sum(heights) + 24), (70, 70, 70))
    draw = ImageDraw.Draw(img)
    draw.text((gap, 6), f"{kind}  (8x8 grid)", fill=(255, 255, 255))
    y = 24
    for (orientation, row_tiles), height in zip(rows_out, heights):
        x = gap
        for size, tile in row_tiles:
            label = f"{orientation[0].upper()} {size}" + ("" if tile else " FAILED")
            draw.text((x, y + 2), label, fill=(255, 220, 120))
            if tile:
                img.paste(tile, (x, y + 18))
            x += (tile.width if tile else 40) + gap
        y += height
    out = OUT_DIR / (f"{kind}-{stress}.png" if stress else f"{kind}.png")
    img.save(out)
    return out


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("kinds", nargs="*", choices=[*KINDS, []] if False else None, help="kinds to render")
    parser.add_argument("--all", action="store_true", help="every kind")
    parser.add_argument("--stress", default="", help="value stress: big neg tiny long empty label")
    parser.add_argument("--sizes", nargs="+", default=list(DEFAULT_SIZES), help="spans as COLSxROWS")
    args = parser.parse_args()
    kinds = list(KINDS) if args.all else args.kinds
    if not kinds:
        parser.error("name at least one kind, or --all")
    for kind in kinds:
        if kind not in KINDS:
            parser.error(f"unknown kind '{kind}' (one of {', '.join(KINDS)})")
    exe = find_executable()
    OUT_DIR.mkdir(parents=True, exist_ok=True)
    for kind in kinds:
        print(sheet(exe, kind, args.sizes, args.stress))


if __name__ == "__main__":
    main()
