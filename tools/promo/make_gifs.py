#!/usr/bin/env python3
"""Cuts short looping GIFs (one per feature) out of the rendered promo video.

    python tools/promo/make_gifs.py [--video dist/promo/canary-promo.mp4] [--out site/public/media/gifs] [--only name...]

Needs ffmpeg and gifsicle on PATH, and a finished `promo.py build` (the video, and build/promo/scenario.expanded.txt
for the `mark` times). Each GIF is a stretch of the video between two marks (or mark offsets), cropped to the Board
and its caption, so a GIF reads on its own. Re-run after the video changes; the scene list is GIFS below.

The encode stays small enough for the docs site (about 1 MB a clip). Bayer dither is not used: its noise does not
compress. gifsicle --lossy then squeezes what is left, in the range that still leaves on-screen text readable.
"""

import argparse
import re
import subprocess
import sys
from pathlib import Path

REPO = Path(__file__).resolve().parents[2]
EXPANDED = REPO / "build" / "promo" / "scenario.expanded.txt"

# (name, start, end, fps, width[, crop]): a bare number is seconds, "mark+0.5" is a mark's time plus an offset.
# fps / width tune size. Camera (a noisy picture) and the page builder (22 s of UI) are 8 fps; that is
# still smooth for a docs clip, and it is what keeps those two under about 1 MB.
# The web scenes have their caption at the top and the page wider than the Board: their own crop.
WEB = (80, 40, 1700, 1030)

GIFS = [
    ("pre-match", "connect+3.9", "confirmed+1.6", 12, 640),
    ("alerts", "alerts_on-0.8", "to_radio-0.3", 12, 640),
    ("swipe-radio", "to_radio-0.6", "to_overview-0.8", 12, 640),
    ("can-health", "to_overview+0.8", "to_system-0.4", 12, 640),
    ("rotation", "rot_to_portrait-0.4", "rot_to_landscape+0.2", 12, 640),
    ("swerve", "to_swerve+0.4", "to_field-0.4", 12, 640),
    ("field", "to_field+0.3", "to_custom-0.4", 12, 640),
    ("custom-pages", "to_custom+0.2", "to_mechanisms+3.8", 12, 640),
    ("controls", "to_controls+0.4", "to_camera-0.4", 12, 640),
    ("camera", "to_camera+0.2", "from_camera+0.6", 8, 640),
    ("system-menu", "menu_press-0.4", "code_down+3.6", 10, 640),
    ("flasher", "flasher+0.4", "flasher+14.0", 10, 520, (60, 40, 1260, 1010)),
    ("page-builder", "builder+0.5", "builder+22.5", 8, 800, WEB),
    ("builder-export", "builder+22.8", "builder+36.8", 10, 800, WEB),
]

# Crop to the Board and the caption under it (video pixels, 1920x1080): x, y, w, h.
CROP = (80, 20, 1760, 1000)


def marks() -> dict[str, float]:
    if not EXPANDED.is_file():
        sys.exit(f"{EXPANDED} is missing: run `python tools/promo/promo.py build` first")
    found = {}
    for line in EXPANDED.read_text().splitlines():
        m = re.match(r"\s*(\d+)\s+mark\s+(\S+)", line)
        if m:
            found[m.group(2)] = int(m.group(1)) / 1000.0
    return found


def when(spec: str, table: dict[str, float]) -> float:
    m = re.fullmatch(r"([A-Za-z_][\w]*)?([+-][\d.]+)?", spec)
    if not m or not (m.group(1) or m.group(2)):
        return float(spec)
    base = table[m.group(1)] if m.group(1) else 0.0
    return base + (float(m.group(2)) if m.group(2) else 0.0)


def encode_settings(name: str) -> tuple[int, str, int]:
    """Palette size, dither, and gifsicle lossiness for one clip.

    Flat web UI (no photo noise) stays sharp with no dither and 48 colors. The camera is the noisy
    one, so it is squeezed a step harder. Everything else keeps gradients with sierra2_4a.
    """
    if name in {"flasher", "page-builder", "builder-export"}:
        return 48, "none", 50
    if name == "camera":
        return 64, "sierra2_4a", 60
    return 64, "sierra2_4a", 40


def main() -> None:
    ap = argparse.ArgumentParser()
    ap.add_argument("--video", default=str(REPO / "dist" / "promo" / "canary-promo.mp4"))
    ap.add_argument("--out", default=str(REPO / "site" / "public" / "media" / "gifs"))
    ap.add_argument("--only", nargs="*")
    args = ap.parse_args()
    out = Path(args.out)
    out.mkdir(parents=True, exist_ok=True)
    table = marks()
    for name, a, b, fps, width, *own in GIFS:
        if args.only and name not in args.only:
            continue
        x, y, w, h = own[0] if own else CROP
        t0, t1 = when(a, table), when(b, table)
        colors, dither, lossy = encode_settings(name)
        vf = (
            f"fps={fps},crop={w}:{h}:{x}:{y},scale={width}:-1:flags=lanczos,split[s0][s1];"
            f"[s0]palettegen=max_colors={colors}:stats_mode=diff[p];"
            f"[s1][p]paletteuse=dither={dither}:diff_mode=rectangle"
        )
        target = out / f"{name}.gif"
        subprocess.run(
            [
                "ffmpeg",
                "-v",
                "error",
                "-y",
                "-ss",
                f"{t0:.2f}",
                "-t",
                f"{t1 - t0:.2f}",
                "-i",
                args.video,
                "-vf",
                vf,
                "-loop",
                "0",
                str(target),
            ],
            check=True,
        )
        # gifsicle will not read and write the same path. --colors is a no-op when the palette is already smaller.
        packed = target.with_suffix(".packing.gif")
        subprocess.run(
            ["gifsicle", "-O3", f"--lossy={lossy}", "--colors", str(colors), str(target), "-o", str(packed)],
            check=True,
        )
        packed.replace(target)
        print(
            f"{name}: {t0:.1f}-{t1:.1f}s -> {target.relative_to(REPO) if target.is_relative_to(REPO) else target} "
            f"({target.stat().st_size / 1e6:.2f} MB)"
        )


if __name__ == "__main__":
    main()
