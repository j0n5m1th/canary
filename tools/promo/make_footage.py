#!/usr/bin/env python3
"""Makes the camera footage the promo's Camera page shows, as a raw RGB file promo_render blits in.

    python tools/promo/make_footage.py --out build/promo/cam0.rgb                  # synthetic (default)
    python tools/promo/make_footage.py --out build/promo/cam0.rgb --source clip.mp4   # your own recording

The firmware draws the camera on core1 straight to the panel, outside LVGL, so a host render cannot
produce it; promo_render takes this footage instead and blits it into the page exactly where the firmware's
camera_layout puts the picture (see tools/promo/README.md, "Camera footage").

Synthetic footage is a stand-in: a grayscale (like the Arducam OV9281 / a Limelight) view driving toward a
wall of AprilTag-style markers, with a detector overlay. It is generated, not recorded -- for a release
video prefer real footage: record the camera (scripts/dev/mjpeg-test-server.py serves the attached USB camera)
and pass it with --source. Either way the output is 320x200 @ 25 fps, the size the board's decoder shrinks
a Limelight stream to.
"""

import argparse
import math
import random
import subprocess
import sys
from pathlib import Path

import numpy as np
from PIL import Image, ImageDraw, ImageFilter

W, H, FPS = 320, 200, 25


def tag_image(tag_id, cells=6, px=16):
    """A pseudo AprilTag: black frame, white margin, a 6x6 pseudo-random payload (not a real family)."""
    rng = random.Random(1000 + tag_id)
    n = cells + 2
    im = Image.new("L", (n * px, n * px), 0)
    d = ImageDraw.Draw(im)
    for r in range(cells):
        for c in range(cells):
            if rng.random() > 0.5:
                d.rectangle([(c + 1) * px, (r + 1) * px, (c + 2) * px - 1, (r + 2) * px - 1], fill=255)
    pad = px
    out = Image.new("L", (im.width + 2 * pad, im.height + 2 * pad), 235)
    out.paste(im, (pad, pad))
    return out


def solve_perspective(src, dst):
    """Coefficients for Image.transform(PERSPECTIVE): output (dst) -> input (src) mapping."""
    a, b = [], []
    for (x, y), (u, v) in zip(dst, src):
        a.append([x, y, 1, 0, 0, 0, -u * x, -u * y])
        b.append(u)
        a.append([0, 0, 0, x, y, 1, -v * x, -v * y])
        b.append(v)
    return np.linalg.solve(np.array(a, float), np.array(b, float))


def project(p, cam, yaw, f=250.0):
    """Pinhole: world (x right, y up, z forward) -> pixel. Camera at `cam`, yawed about the vertical."""
    x, y, z = p[0] - cam[0], p[1] - cam[1], p[2] - cam[2]
    cy, sy = math.cos(yaw), math.sin(yaw)
    xr, zr = x * cy - z * sy, x * sy + z * cy
    if zr < 0.15:
        return None
    return (W / 2 + f * xr / zr, H / 2 - f * y / zr)


WALL_Z = 6.0
TAGS = [(-1.6, 1.25, 3), (0.0, 1.55, 7), (1.6, 1.25, 11)]  # (x, center height, id), 0.4 m tags
TAG_IMAGES = {t[2]: tag_image(t[2]) for t in TAGS}


def synthetic_frame(t, duration):
    ph = t / duration
    cam = (
        0.5 * math.sin(2 * math.pi * ph),
        0.55 + 0.03 * math.sin(2 * math.pi * ph * 3),
        0.2 + 3.1 * (0.5 - 0.5 * math.cos(math.pi * ph * 2)) * 0.9,
    )
    yaw = -0.18 * math.sin(2 * math.pi * ph) + 0.02 * math.sin(2 * math.pi * ph * 5)
    base = Image.new("L", (W, H), 0)
    # Horizon at the camera's pitch; wall above floor, with a gentle vertical gradient.
    horizon = project((0, cam[1], 50), cam, yaw)
    hy = int(horizon[1]) if horizon else H // 2
    arr = np.zeros((H, W), np.float32)
    ys = np.arange(H)[:, None]
    arr[:] = np.where(ys < hy, 105 - 40 * (hy - ys) / max(hy, 1) * 0.5, 62 - 25 * (ys - hy) / max(H - hy, 1))
    base = Image.fromarray(arr.clip(0, 255).astype(np.uint8), "L")
    d = ImageDraw.Draw(base)
    # Floor lines (tape) converging to the wall, and a wall-floor seam.
    for lx in (-2.2, -0.8, 0.8, 2.2):
        a = project((lx, 0, 0.3 + cam[2]), cam, yaw)
        b = project((lx, 0, WALL_Z), cam, yaw)
        if a and b:
            d.line([a, b], fill=150, width=2)
    seam_a = project((-6, 0, WALL_Z), cam, yaw)
    seam_b = project((6, 0, WALL_Z), cam, yaw)
    if seam_a and seam_b:
        d.line([seam_a, seam_b], fill=40, width=2)
    detections = []
    for tx, ty, tid in TAGS:
        half = 0.27
        corners3 = [
            (tx - half, ty + half, WALL_Z),
            (tx + half, ty + half, WALL_Z),
            (tx + half, ty - half, WALL_Z),
            (tx - half, ty - half, WALL_Z),
        ]
        pts = [project(c, cam, yaw) for c in corners3]
        if any(p is None for p in pts):
            continue
        img = TAG_IMAGES[tid]
        coeffs = solve_perspective([(0, 0), (img.width, 0), (img.width, img.height), (0, img.height)], pts)
        warped = img.transform((W, H), Image.PERSPECTIVE, tuple(coeffs), Image.BILINEAR)
        mask = Image.new("L", (W, H), 0)
        ImageDraw.Draw(mask).polygon(pts, fill=255)
        base.paste(warped, (0, 0), mask)
        detections.append((tid, pts))
    # Sensor look: vignette, a little blur and noise.
    base = base.filter(ImageFilter.GaussianBlur(0.6))
    a = np.asarray(base, np.float32)
    yy, xx = np.mgrid[0:H, 0:W]
    a *= 1.0 - 0.35 * (((xx - W / 2) / (W / 2)) ** 2 + ((yy - H / 2) / (H / 2)) ** 2) / 2
    rng = np.random.default_rng(int(t * 1000) % 99991)
    a += rng.normal(0, 3.0, a.shape)
    rgb = Image.fromarray(a.clip(0, 255).astype(np.uint8), "L").convert("RGB")
    d = ImageDraw.Draw(rgb)
    for tid, pts in detections:  # the detector overlay a Limelight pipeline draws
        d.line(pts + [pts[0]], fill=(60, 255, 90), width=1)
        cx = sum(p[0] for p in pts) / 4
        cy = sum(p[1] for p in pts) / 4
        d.text((cx - 6, cy - 5), f"{tid}", fill=(60, 255, 90))
    d.line([(W / 2 - 6, H / 2), (W / 2 + 6, H / 2)], fill=(60, 255, 90))
    d.line([(W / 2, H / 2 - 6), (W / 2, H / 2 + 6)], fill=(60, 255, 90))
    return rgb


def from_video(path, seconds):
    cmd = [
        "ffmpeg",
        "-v",
        "error",
        "-i",
        str(path),
        "-t",
        str(seconds),
        "-vf",
        f"scale={W}:{H}:force_original_aspect_ratio=increase,crop={W}:{H},fps={FPS}",
        "-f",
        "rawvideo",
        "-pix_fmt",
        "rgb24",
        "-",
    ]
    return subprocess.run(cmd, check=True, stdout=subprocess.PIPE).stdout


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--out", required=True)
    ap.add_argument("--source", default="synthetic", help="'synthetic' or a video file")
    ap.add_argument("--seconds", type=float, default=12.0)
    ap.add_argument(
        "--phase",
        type=float,
        default=0.0,
        help="start offset (s) into the synthetic loop, to make a second, different camera",
    )
    args = ap.parse_args()
    Path(args.out).parent.mkdir(parents=True, exist_ok=True)
    if args.source == "synthetic":
        n = int(args.seconds * FPS)
        with open(args.out, "wb") as f:
            for i in range(n):
                f.write(synthetic_frame(((i / FPS) + args.phase) % args.seconds, args.seconds).tobytes())
        print(f"wrote {n} synthetic frames ({W}x{H} @ {FPS} fps) to {args.out}", file=sys.stderr)
    else:
        data = from_video(args.source, args.seconds)
        Path(args.out).write_bytes(data)
        print(f"wrote {len(data) // (W * H * 3)} frames from {args.source} to {args.out}", file=sys.stderr)


if __name__ == "__main__":
    main()
