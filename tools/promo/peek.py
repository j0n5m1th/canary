#!/usr/bin/env python3
"""Contact sheet of raw frames, for checking a scenario without encoding a video.

    python tools/promo/peek.py <frames.rgb> <events.json> <out.png> <t_ms> [<t_ms> ...] [--scale 1]

Each tile is the frame nearest that time (ms in scenario time). Useful for finding the screen
coordinates a storyboard zoom or callout should point at: the tiles are the 456x280 panel, 1:1.
"""

import json
import sys
from pathlib import Path

from PIL import Image, ImageDraw


def main():
    args = sys.argv[1:]
    if not args or args[0] in ("-h", "--help"):
        print(__doc__)
        sys.exit(0 if args else 2)
    scale = 1
    if "--scale" in args:
        i = args.index("--scale")
        scale = int(args[i + 1])
        del args[i : i + 2]
    raw, events, out, *times = args
    meta = json.loads(Path(events).read_text())
    w, h, fps = meta["width"], meta["height"], meta["fps"]
    size = w * h * 3
    data = Path(raw)
    tiles = []
    with data.open("rb") as f:
        for t in times:
            idx = min(int(round(float(t) * fps / 1000.0)), meta["frames"] - 1)
            f.seek(idx * size)
            im = Image.frombytes("RGB", (w, h), f.read(size))
            if scale != 1:
                im = im.resize((w * scale, h * scale), Image.NEAREST)
            ImageDraw.Draw(im).text((4, 2), f"{t} ms", fill=(255, 255, 0))
            tiles.append(im)
    cols = 2 if len(tiles) > 1 else 1
    rows = (len(tiles) + cols - 1) // cols
    tw, th = tiles[0].size
    sheet = Image.new("RGB", (cols * (tw + 6), rows * (th + 6)), (50, 50, 50))
    for i, im in enumerate(tiles):
        sheet.paste(im, ((i % cols) * (tw + 6), (i // cols) * (th + 6)))
    sheet.save(out)


if __name__ == "__main__":
    main()
