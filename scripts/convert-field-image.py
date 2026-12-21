#!/usr/bin/env python3
"""Converts WPILib's 2026 FRC field image (2026-rebuilt.png, saved as src/img/field26.png) into
an LVGL v9 `lv_image_dsc_t` C array for LVField (see src/widgets/lv_field.h)
to draw as a static background image.

This target has no PNG decoder and no filesystem (LV_USE_LODEPNG and every
LV_USE_FS_* are 0 in lv_conf.h) -- the only way to show a raster image is a
true-color pixel array compiled directly into flash, in this build's native
LV_COLOR_DEPTH (16, i.e. RGB565). The source PNG is also far too large to
embed at its native resolution (4196x2035 -- ~17MB as RGB565): this script crops it to
the playing field plus an even margin and downscales it before converting.

Choose --width to be the width the Field page draws the map at, so that LVGL
never has to scale it: LVGL re-scales an image in software on every redraw if
its size differs from the size it is drawn at, which made the Field page's swipe
animation choppy. The AMOLED board's landscape page is 456x280 with a 10 px
safe-area inset on each side (PAGE_MANAGER_SAFE_AREA_INSET_PX), a content area of
436x260; the map fits it by width (436 x 225), so the current asset is
--width 436 (436 x 225, about 196KB of flash). tests/pages/test_page_activation_memory.cpp
checks the page draws the map at exactly this asset's size, and fails with the
width to use if the inset or panel ever changes. The older LCD147 board, whose
page is smaller, downscales this asset (cheap, and not pixel-exact).

Emits FOUR images from the one resize, in one matched .c/.h pair, all the same map
turned differently: `field26_image` (as drawn, long axis horizontal), `field26_image_cw`
and `field26_image_acw` (a quarter-turn each way, long axis vertical) and
`field26_image_half` (upside down). LVField draws the one that cancels the display's
rotation, so the map stays in exactly the same place on the board's panel whichever
way the board is held (see lv_field_format.h's map_turn_for()). Rotating at runtime
instead would cost a software transform on every frame of a slide. Each is 196KB of
flash.

The .h declares them plus the field geometry constants (pixel size, meters-per-
pixel scale, blue-origin margin) lv_field_format.h's pure transform
functions need, derived here (not hand-copied) from the same resize that
produced the pixel data, so they can't drift out of sync with it.

Field geometry (field length/width in meters and where the playing field sits inside the
image) comes from WPILib's own description of the image, 2026-rebuilt-welded.json (see the
FIELD_* constants below) -- not measurable from the PNG alone, since the margin is baked
into the image, not marked in it. WPILib's margins are uneven (254/245 px left/right,
121/118 px top/bottom) but the firmware places the robot with one margin and one scale, so
the image is first cropped to the playing field plus the smallest margin (118 px) on all
four sides. WPILib draws the red alliance on the left, so the crop is then turned half-way
round: the firmware's pose origin is the blue alliance's wall, which must be on the left. The scale is the field's length in pixels over its length in meters; the
width gives 0.4% fewer pixels per meter (the image is not perfectly isotropic), which is
under one pixel on screen.

Usage:
  python scripts/convert-field-image.py --width 436
  python scripts/convert-field-image.py --width 436 --input src/img/field26.png
"""

import argparse
import sys
from pathlib import Path

try:
    from PIL import Image
except ImportError:
    print("ERROR: Pillow is required (pip install -r scripts/requirements.txt)", file=sys.stderr)
    sys.exit(1)


# Geometry of WPILib's 2026 field image, from 2026-rebuilt-welded.json next to the image in
#   https://github.com/wpilibsuite/allwpilib/tree/main/fields/src/main/native/resources/org/wpilib/fields/frc
# (the "welded" field variant; the AndyMark variant's json describes the same image):
#   "field-image": {"top": 121, "left": 254, "bottom": 1917, "right": 3951}
#   "field-dimensions": {"length": 16.541, "width": 8.069}
# i.e. the playing field is the rectangle (left, top)-(right, bottom) of the 4196x2035 PNG.
SOURCE_WIDTH_PX = 4196
SOURCE_HEIGHT_PX = 2035
FIELD_LEFT_PX = 254
FIELD_TOP_PX = 121
FIELD_RIGHT_PX = 3951
FIELD_BOTTOM_PX = 1917
FIELD_LENGTH_METERS = 16.541
FIELD_WIDTH_METERS = 8.069

# The margins around the playing field are uneven, so crop an equal margin on every side:
# the smallest one, which keeps the crop inside the image.
MARGIN_PX = min(
    FIELD_LEFT_PX,
    FIELD_TOP_PX,
    SOURCE_WIDTH_PX - FIELD_RIGHT_PX,
    SOURCE_HEIGHT_PX - FIELD_BOTTOM_PX,
)
CROP_LEFT_PX = FIELD_LEFT_PX - MARGIN_PX
CROP_TOP_PX = FIELD_TOP_PX - MARGIN_PX
CROP_RIGHT_PX = FIELD_RIGHT_PX + MARGIN_PX
CROP_BOTTOM_PX = FIELD_BOTTOM_PX + MARGIN_PX
CROP_WIDTH_PX = CROP_RIGHT_PX - CROP_LEFT_PX
CROP_HEIGHT_PX = CROP_BOTTOM_PX - CROP_TOP_PX
# In the image the red alliance's wall is on the LEFT and the blue alliance's on the right (the
# firmware's pose origin is the blue wall, bottom-left), so main() turns the crop half-way round.
# Native scale, from the field's length (the long axis, where a scale error shows most).
SOURCE_PIXELS_PER_METER = (FIELD_RIGHT_PX - FIELD_LEFT_PX) / FIELD_LENGTH_METERS


def rgb565_bytes(image):
    """Packs an RGB image's pixels into little-endian RGB565 bytes, row-major
    -- the raw pixel layout `lv_image_dsc_t`'s LV_COLOR_FORMAT_RGB565 expects
    (2 bytes/pixel, no padding, matching this build's native LV_COLOR_DEPTH
    16 -- see lv_conf.h)."""
    width, height = image.size
    out = bytearray(width * height * 2)
    pixels = image.load()
    i = 0
    for y in range(height):
        for x in range(width):
            r, g, b = pixels[x, y][:3]
            value = ((r >> 3) << 11) | ((g >> 2) << 5) | (b >> 3)
            out[i] = value & 0xFF
            out[i + 1] = (value >> 8) & 0xFF
            i += 2
    return bytes(out)


def emit_header(
    h_path, macro_prefix, width_px, height_px, pixels_per_meter, margin_px, field_length_m, field_width_m, source_name
):
    h_text = f"""#pragma once

// Generated by scripts/convert-field-image.py from {source_name} -- do not
// edit by hand, regenerate instead:
//   python scripts/convert-field-image.py --width {width_px}
//
// Declares the LVGL image LVField draws as its background (see
// src/widgets/lv_field.h) plus the geometry constants that locate the
// field's blue-alliance origin (bottom-left corner of the *playing field*,
// not the image -- the image also includes a fixed margin around it) within
// that image, in this exact resize -- see lv_field_format.h for how these
// turn a WPILib Pose2d (meters) into a pixel offset from the image's own
// top-left corner.

#include "lvgl.h"

#ifdef __cplusplus
extern "C" {{
#endif

extern const lv_image_dsc_t field26_image;       // as drawn: long axis horizontal
extern const lv_image_dsc_t field26_image_cw;    // turned a quarter-turn clockwise
extern const lv_image_dsc_t field26_image_acw;   // turned a quarter-turn counterclockwise
extern const lv_image_dsc_t field26_image_half;  // turned upside down

#ifdef __cplusplus
}}
#endif

#define {macro_prefix}_IMAGE_WIDTH_PX ({width_px})
#define {macro_prefix}_IMAGE_HEIGHT_PX ({height_px})

// The quarter-turned images (_cw, _acw) are the same picture turned, so their width
// and height swap. (The half-turned one keeps the plain size.)
#define {macro_prefix}_TURNED_IMAGE_WIDTH_PX ({height_px})
#define {macro_prefix}_TURNED_IMAGE_HEIGHT_PX ({width_px})

// Pixels per meter at this image's resolution (the crop of WPILib's image was
// {SOURCE_PIXELS_PER_METER:.2f} px/m at its native {CROP_WIDTH_PX}x{CROP_HEIGHT_PX} size --
// scaled down by the same factor as the pixel data itself).
#define {macro_prefix}_PIXELS_PER_METER ({pixels_per_meter:.6f})

// Margin (px) between the image's own edge and the actual playing field
// boundary on all four sides -- the playing field's bottom-left corner
// (WPILib's always-blue origin) sits at image pixel
// ({macro_prefix}_MARGIN_PX, {macro_prefix}_IMAGE_HEIGHT_PX - {macro_prefix}_MARGIN_PX).
#define {macro_prefix}_MARGIN_PX ({margin_px:.6f})

// The playing field's own size (meters, not counting the image's margin) -- WPILib's
// 2026 field (the welded variant's geometry).
#define {macro_prefix}_LENGTH_METERS ({field_length_m:g})
#define {macro_prefix}_WIDTH_METERS ({field_width_m:g})
"""
    with open(h_path, "w", encoding="utf-8", newline="\n") as f:
        f.write(h_text)


def emit_image(lines, name, width_px, height_px, data):
    lines.append("// clang-format off")
    lines.append(f"static const uint8_t {name}_map[] = {{")
    hex_bytes = [f"0x{b:02x}" for b in data]
    for i in range(0, len(hex_bytes), 16):
        lines.append("    " + ", ".join(hex_bytes[i : i + 16]) + ",")
    lines.append("};")
    lines.append("// clang-format on")
    lines.append("")
    lines.append(f"const lv_image_dsc_t {name} = {{")
    lines.append("    .header = {")
    lines.append("        .magic = LV_IMAGE_HEADER_MAGIC,")
    lines.append("        .cf = LV_COLOR_FORMAT_RGB565,")
    lines.append("        .flags = 0,")
    lines.append(f"        .w = {width_px},")
    lines.append(f"        .h = {height_px},")
    lines.append(f"        .stride = {width_px * 2},")
    lines.append("        .reserved_2 = 0,")
    lines.append("    },")
    lines.append(f"    .data_size = sizeof({name}_map),")
    lines.append(f"    .data = {name}_map,")
    lines.append("    .reserved = NULL,")
    lines.append("    .reserved_2 = NULL,")
    lines.append("};")
    lines.append("")


def emit_source(c_path, header_name, images):
    """images: [(symbol name, width_px, height_px, rgb565 bytes), ...]"""
    lines = [f'#include "{header_name}"', ""]
    for name, width_px, height_px, data in images:
        emit_image(lines, name, width_px, height_px, data)
    # newline: the repo stores LF; Path.write_text would write CRLF on Windows.
    with open(c_path, "w", encoding="utf-8", newline="\n") as f:
        f.write("\n".join(lines))


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--input", default="src/img/field26.png", help="Source field PNG")
    parser.add_argument("--out-dir", default="src/img", help="Directory for the generated .c/.h pair")
    parser.add_argument("--basename", default="field26_img", help="Base filename (without extension)")
    parser.add_argument("--macro-prefix", default="FIELD26", help="Prefix for the generated #define names")
    parser.add_argument(
        "--width",
        type=int,
        default=436,
        help="Target embedded image width in pixels (height is derived to keep the cropped aspect ratio). "
        "Use the width the Field page draws the map at so LVGL never has to scale it: 436 for the "
        "AMOLED board's landscape page (456x280 less a 10 px inset each side).",
    )
    args = parser.parse_args()

    input_path = Path(args.input)
    if not input_path.exists():
        print(f"ERROR: {input_path} does not exist", file=sys.stderr)
        return 1

    image = Image.open(input_path)
    if image.size != (SOURCE_WIDTH_PX, SOURCE_HEIGHT_PX):
        print(
            f"ERROR: {input_path} is {image.size[0]}x{image.size[1]}, expected WPILib's "
            f"{SOURCE_WIDTH_PX}x{SOURCE_HEIGHT_PX} 2026-rebuilt.png -- this script's FIELD_* "
            "constants locate the playing field in that exact image",
            file=sys.stderr,
        )
        return 1

    scale = args.width / CROP_WIDTH_PX
    width_px = args.width
    height_px = round(CROP_HEIGHT_PX * scale)
    pixels_per_meter = SOURCE_PIXELS_PER_METER * scale
    margin_px = MARGIN_PX * scale
    field_length_m = FIELD_LENGTH_METERS
    field_width_m = FIELD_WIDTH_METERS

    cropped = image.convert("RGB").crop((CROP_LEFT_PX, CROP_TOP_PX, CROP_RIGHT_PX, CROP_BOTTOM_PX))
    # WPILib draws the red alliance on the left; the firmware's pose origin is the blue
    # alliance's, bottom-left, so turn the picture half-way round (the field is symmetric under a
    # half turn, and the crop's margin is equal on every side, so the geometry above still holds).
    cropped = cropped.transpose(Image.ROTATE_180)
    resized = cropped.resize((width_px, height_px), Image.LANCZOS)
    data = rgb565_bytes(resized)
    # PIL's ROTATE_90 is counterclockwise (the blue wall, left, ends up at the bottom and +X
    # runs up); ROTATE_270 is clockwise (blue at the top, +X runs down).
    cw_data = rgb565_bytes(resized.transpose(Image.ROTATE_270))
    acw_data = rgb565_bytes(resized.transpose(Image.ROTATE_90))
    half_data = rgb565_bytes(resized.transpose(Image.ROTATE_180))

    out_dir = Path(args.out_dir)
    h_path = out_dir / f"{args.basename}.h"
    c_path = out_dir / f"{args.basename}.c"

    emit_header(
        h_path,
        args.macro_prefix,
        width_px,
        height_px,
        pixels_per_meter,
        margin_px,
        field_length_m,
        field_width_m,
        input_path.name,
    )
    emit_source(
        c_path,
        h_path.name,
        [
            ("field26_image", width_px, height_px, data),
            ("field26_image_cw", height_px, width_px, cw_data),
            ("field26_image_acw", height_px, width_px, acw_data),
            ("field26_image_half", width_px, height_px, half_data),
        ],
    )

    print(f"wrote {h_path} and {c_path}")
    print(f"  image: {width_px}x{height_px}px ({len(data)} bytes pixel data)")
    print(
        f"  turned images: {height_px}x{width_px}px (cw, acw) and {width_px}x{height_px}px (half), each {len(data)} bytes"
    )
    print(f"  pixels_per_meter={pixels_per_meter:.4f}  margin_px={margin_px:.4f}")
    print(f"  field size: {field_length_m:g}m x {field_width_m:g}m")
    return 0


if __name__ == "__main__":
    sys.exit(main())
