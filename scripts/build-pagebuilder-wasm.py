#!/usr/bin/env python3
"""Build the web page builder's WebAssembly module (tools/pagebuilder/) into site/public/pagebuilder/.

The module is the firmware's strict page parser plus its real LVGL page code, compiled with Emscripten.
It is built, never committed (CI builds it for the site job and the release deploy).

Uses a local `emcc` when one is on PATH, otherwise the pinned emscripten/emsdk Docker image (Docker
Desktop on Windows is enough; nothing is installed on the host). To use another Emscripten, put it on
PATH: it should be the version below, which the output is tested with.

    python scripts/build-pagebuilder-wasm.py [--clean] [--lvgl-src <dir>]
"""

import argparse
import shutil
import subprocess
import sys
from pathlib import Path

EMSDK_VERSION = "4.0.10"
IMAGE = f"emscripten/emsdk:{EMSDK_VERSION}"

REPO = Path(__file__).resolve().parent.parent
BUILD = REPO / "build" / "pagebuilder"
OUT = REPO / "site" / "public" / "pagebuilder"
LOCAL_LVGL = REPO / "tools" / "lv_preview" / "build" / "_deps" / "lvgl-src"


def run(cmd):
    print("+", " ".join(str(c) for c in cmd), flush=True)
    subprocess.run(cmd, check=True)


def configure_and_build(root, build_dir, lvgl_src):
    """Commands run with `root` as the repo root (host path, or /src in the container)."""
    # LVGL adds the directory holding lv_conf.h to the include path. The repo root has a VERSION file,
    # which a case-insensitive filesystem (a Windows bind mount) turns into the C++ <version> header,
    # so the config is staged alone in the build directory instead.
    configure = [
        "emcmake",
        "cmake",
        "-S",
        f"{root}/tools/pagebuilder",
        "-B",
        build_dir,
        "-DCMAKE_BUILD_TYPE=Release",
        f"-DLV_BUILD_CONF_DIR={build_dir}/conf",
    ]
    if lvgl_src:
        configure.append(f"-DFETCHCONTENT_SOURCE_DIR_LVGL={lvgl_src}")
    return configure, ["cmake", "--build", build_dir, "--target", "pagebuilder", "-j"]


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--clean", action="store_true", help="remove build/pagebuilder first")
    parser.add_argument("--lvgl-src", help="an existing LVGL v9.5.0 checkout (saves the clone)")
    args = parser.parse_args()

    if args.clean and BUILD.exists():
        shutil.rmtree(BUILD)
    (BUILD / "conf").mkdir(parents=True, exist_ok=True)
    shutil.copy2(REPO / "lv_conf.h", BUILD / "conf" / "lv_conf.h")
    OUT.mkdir(parents=True, exist_ok=True)

    if shutil.which("emcc"):
        lvgl = args.lvgl_src or (str(LOCAL_LVGL) if LOCAL_LVGL.exists() else None)
        configure, build = configure_and_build(str(REPO), str(BUILD), lvgl)
        run(configure)
        run(build)
    else:
        if not shutil.which("docker"):
            sys.exit("Neither emcc nor docker is on PATH: install one (Docker Desktop is enough).")
        lvgl = None
        if args.lvgl_src:
            lvgl = args.lvgl_src
        elif LOCAL_LVGL.exists():
            lvgl = "/src/tools/lv_preview/build/_deps/lvgl-src"  # inside the mounted repo
        configure, build = configure_and_build("/src", "/src/build/pagebuilder", lvgl)
        script = " && ".join(" ".join(f"'{c}'" for c in cmd) for cmd in (configure, build))
        run(["docker", "run", "--rm", "-v", f"{REPO}:/src", IMAGE, "bash", "-c", script])

    for name in ("pagebuilder.js", "pagebuilder.wasm"):
        built = BUILD / name
        if not built.exists():
            sys.exit(f"build finished but {built} is missing")
        shutil.copy2(built, OUT / name)
    print(f"wrote {OUT}/pagebuilder.js and pagebuilder.wasm ({(OUT / 'pagebuilder.wasm').stat().st_size} bytes)")


if __name__ == "__main__":
    main()
