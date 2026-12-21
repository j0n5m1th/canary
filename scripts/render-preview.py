#!/usr/bin/env python3
"""Build and run the headless LVGL preview tool.

Builds tools/lv_preview, which renders the dashboard layout with sample
values into a BMP file instead of driving real SPI/GPIO -- see
tools/lv_preview/main.cpp. Uses whatever C/C++ compiler CMake finds on the
host (its default generator locates MSVC on Windows on its own), not the
arm-none-eabi cross toolchain the firmware builds with.
"""

import argparse
import subprocess
import sys
from pathlib import Path

from fs_util import force_rmtree


def find_executable(build_dir):
    candidates = [
        build_dir / "Debug" / "lv_preview.exe",
        build_dir / "Debug" / "lv_preview",
        build_dir / "lv_preview.exe",
        build_dir / "lv_preview",
    ]
    for candidate in candidates:
        if candidate.exists():
            return candidate
    return None


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("output_path", nargs="?", default=None, help="Where to write the rendered BMP")
    parser.add_argument("--clean", action="store_true", help="Remove tools/lv_preview/build before configuring")
    parser.add_argument(
        "--profile",
        choices=["compact"],
        help="Render at a host display profile (tests/fakes/boards/<name>_board) instead of the shipped "
        "board's size, in its own tools/lv_preview/build-<name>: 'compact' is 320x172. The scene "
        "names stay the same (they are the golden key); only the size changes. Never used for goldens.",
    )
    parser.add_argument(
        "--scene",
        default="dashboard",
        choices=[
            "dashboard",
            "tier1_widgets",
            "page_drivetrain",
            "page_battery",
            "page_match",
            "page_field",
            "diagnostics_lcd147",
            "diagnostics_amoled164",
            "diagnostics_amoled164_portrait",
            "fms_amoled164",
            "fms_amoled164_portrait",
            "fms_indicator_amoled164",
            "fms_indicator_amoled164_portrait",
            "swerve_amoled164",
            "swerve_amoled164_portrait",
            "radio_amoled164",
            "radio_amoled164_portrait",
            "overview_amoled164",
            "overview_amoled164_portrait",
            "overview_can_fault_amoled164",
            "overview_can_fault_amoled164_portrait",
            "system_amoled164",
            "system_amoled164_portrait",
            "field_amoled164",
            "field_amoled164_portrait",
            "alerts_amoled164",
            "alerts_amoled164_portrait",
            "safeareacalib_amoled164",
            "safeareacalib_amoled164_portrait",
            "system_menu_amoled164",
            "system_menu_amoled164_portrait",
        ],
        help="Which scene to render: 'dashboard' (default, mirrors src/main.cpp's real layout), "
        "'tier1_widgets' (a review gallery of the Tier 1 widget rollout), 'page_field' (the "
        "built-in full-page Field map, sample pose), one of the 'page_*' sample custom "
        "pages, 'diagnostics_lcd147'/'diagnostics_amoled164' (the real built-in diagnostics "
        "page at each board's actual resolution), or one of the other real built-in pages "
        "(pages/page_registry.cpp's kBuiltinPages) at the board's real resolution, "
        "landscape or portrait: '<page>_amoled164' / '<page>_amoled164_portrait' for "
        "page in {fms, swerve, radio, overview, system, field, alerts, safeareacalib} "
        "-- see tools/lv_preview/main.cpp",
    )
    args = parser.parse_args()

    repo_root = Path(__file__).resolve().parent.parent
    tool_dir = repo_root / "tools" / "lv_preview"
    default_build_dir = tool_dir / "build"
    build_dir = tool_dir / f"build-{args.profile}" if args.profile else default_build_dir

    if args.clean and build_dir.exists():
        force_rmtree(build_dir)

    # Written inside build/ so it's covered by the existing .gitignore
    # "build/" rule without needing its own entry.
    output_path = args.output_path or str(build_dir / "preview.bmp")

    configure = ["cmake", "-S", str(tool_dir), "-B", str(build_dir)]
    build = ["cmake", "--build", str(build_dir), "--config", "Debug"]
    if args.profile:
        configure.append(f"-DCANARY_HOST_PROFILE={args.profile}")
        # Reuse the default build's LVGL checkout rather than fetching it again.
        lvgl_src = default_build_dir / "_deps" / "lvgl-src"
        if lvgl_src.is_dir():
            configure.append(f"-DFETCHCONTENT_SOURCE_DIR_LVGL={lvgl_src}")
        build += ["--target", "lv_preview"]
    result = subprocess.run(configure)
    if result.returncode != 0:
        return result.returncode

    result = subprocess.run(build)
    if result.returncode != 0:
        return result.returncode

    executable = find_executable(build_dir)
    if not executable:
        print(f"ERROR: could not find lv_preview executable under {build_dir}", file=sys.stderr)
        return 1

    result = subprocess.run([str(executable), output_path, args.scene])
    return result.returncode


if __name__ == "__main__":
    sys.exit(main())
