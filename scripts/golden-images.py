#!/usr/bin/env python3
"""Golden-image (pixel) regression gate for the on-device pages.

Renders every built-in page headlessly with tools/lv_preview's golden_render
(the REAL page_manager + page_registry + widgets against the host fakes in
tests/fakes/, fixed inputs, a hand-driven clock -- see
tools/lv_preview/golden_render.cpp) at the board's two orientations
(456x280 landscape, 280x456 portrait), and compares each picture to the
checked-in golden PNG under tests/golden/.

  python ./scripts/golden-images.py list
  python ./scripts/golden-images.py check              # exit 1 on any mismatch
  python ./scripts/golden-images.py update [--only NAME ...]
  python ./scripts/golden-images.py determinism        # two renders must be identical

On a mismatch, `check` writes <name>.actual.png and <name>.diff.png (the
differing pixels in magenta over a dimmed copy of the golden, with the bounding
box outlined) to tools/lv_preview/build/golden-diff/ and prints a one-line
summary per failing image. If the change is intended, review the diff and run
`update` (see docs/internals/testing.md, "Golden-image regression tests").

Needs Pillow (scripts/requirements.txt) and a host C++ compiler + CMake (the
same ones scripts/render-preview.py uses).
"""

import argparse
import shutil
import subprocess
import sys
from pathlib import Path

try:
    from PIL import Image, ImageDraw
except ImportError:  # pragma: no cover - environment problem, say so plainly
    sys.exit("golden-images.py needs Pillow: pip install -r scripts/requirements.txt")

REPO_ROOT = Path(__file__).resolve().parent.parent
TOOL_DIR = REPO_ROOT / "tools" / "lv_preview"
BUILD_DIR = TOOL_DIR / "build"
GOLDEN_DIR = REPO_ROOT / "tests" / "golden"
WORK_DIR = BUILD_DIR / "golden-render"
DIFF_DIR = BUILD_DIR / "golden-diff"

ORIENTATIONS = ("landscape", "portrait")

# Pages (kBuiltinPages keys) deliberately not given a golden. None today;
# every built-in page is covered, so a page added to the registry fails
# `check` until `update` is run for it.
EXCLUDED_PAGES = frozenset()

# A pixel whose largest channel difference is at most this is "noise": the
# panel buffer is RGB565, so one quantization step is 8 levels in red/blue
# and 4 in green, and a stray single-step flip is rounding, not a design
# change. Anything larger is a real color change and always counts.
DEFAULT_TOLERANCE = 8
# But noise is only tolerated when it is isolated: more than this many pixels
# differing at all (by any amount) fails, so a whole card shifting by one
# color step -- a real theme tweak -- cannot hide inside the tolerance.
DEFAULT_NOISE_PIXELS = 16
# Number of pixels allowed to exceed the tolerance. Zero: LVGL's software
# renderer and its built-in bitmap fonts are integer code, so the output is
# identical across compilers and platforms. Raise it (--max-pixels) only if a
# platform is shown to differ by isolated anti-aliasing pixels.
DEFAULT_MAX_PIXELS = 0


# The Selectable scenes (golden_render's "Sel:Auto"): card states, then the open picker
# over 16 options (scrolled, scrollbar, an over-long name) and over 3 options (the robot default).
SELECTABLE_VARIANTS = ("default", "confirmed", "unconfirmed", "noopts", "dimmed", "picker", "pickerfew")

# The Selectable BUTTON GROUP scenes (golden_render's "Btn:Grp": three groups of 2, 3 and 4 options on
# one custom page, two one-row and one two-row): the robot's default only, a confirmed selection,
# our own unconfirmed choice, and a robot value that is not one of the options.
BUTTON_GROUP_VARIANTS = ("default", "selected", "unconfirmed", "unknown")


# The CAN status widget (custom-page only), a normal and a small one on one page in four footprints
# (golden_render's "Can:*" scenes, synthetic per-bus health): the default sizes, one column of many
# rows, one row of many columns, and as many rows as columns.
CAN_SCENES = (("demo", "Can:Demo"), ("tall", "Can:Tall"), ("wide", "Can:Wide"), ("square", "Can:Square"))


# The Systemcore hub readout presets (golden_render's "Hub:Cards" and "Hub:Rows": the readout cards, then the
# boxes and one-line texts), with a healthy bench's readings, with a fault in each, and with nothing heard yet.
HUB_SCENES = (("cards", "Hub:Cards"), ("rows", "Hub:Rows"), ("canivore", "Hub:Canivore"))
HUB_VARIANTS = ("healthy", "alarm", "empty")


# Every custom-page widget kind at a few footprints on an 8x8 grid (golden_render's "Sz:<kind>:<cols>x<rows>:8x8",
# one widget with fixed fake values; scripts/widget-sizes.py makes contact sheets of the full matrix): a wide
# one-row strip, a small block, and a tall single column -- which is below some kinds' minimum size in one
# orientation or both, so those goldens show the "too small" placeholder (see docs/nt4-api.md's "Minimum sizes").
SIZE_KINDS = ("bool", "num", "str", "volt", "bar", "gauge", "match", "color", "cmd", "sel", "toggle", "slider")
SIZE_FOOTPRINTS = ("2x1", "4x2", "2x4", "1x4")


# A custom page with its own landscape and portrait layouts and the Decimals / Unit / Invert formatting fields
# (golden_render's "Port:Demo"): the page re-lays itself out when the display rotates.
PORTRAIT_SCENE = ("portraitlayout", "Port:Demo")


# The writable widgets (golden_render's "Wr:Demo"): a toggle that is on and one never seen (dimmed), a slider
# at a value and one with none ("--"), a wide-range slider, and a toggle in a cell too narrow for its key.
WRITE_SCENE = ("writewidgets", "Wr:Demo")


# The System menu (golden_render's "Sys:Menu"): every row usable, robot actions blocked (the robot is enabled,
# no Systemcore answering), a finger just landed on Reboot Systemcore, the same finger 700 ms on (the fill
# running) and a request on its way; then the diagnostics page with its X ("Sys:Diag") and the ring that
# fills under a finger resting toward the long press ("Sys:Ring").
SYSTEM_MENU_VARIANTS = ("idle", "blocked", "offline", "pressed", "holding", "sending")


class Golden:
    """One picture in the golden set."""

    def __init__(self, name, page_key, orientation, variant=""):
        self.name = name
        self.page_key = page_key
        self.orientation = orientation
        self.variant = variant

    @property
    def size(self):
        return (456, 280) if self.orientation == "landscape" else (280, 456)

    @property
    def path(self):
        return GOLDEN_DIR / f"{self.name}.png"


def build_golden_set(page_keys):
    """The golden set: every built-in page in both orientations, plus the
    states that exercise something the plain page does not."""
    goldens = []
    for orientation in ORIENTATIONS:
        for key in page_keys:
            if key in EXCLUDED_PAGES:
                continue
            goldens.append(Golden(f"{key.lower()}_{orientation}", key, orientation))
        # Longest values/fault lists the real providers can produce: the two
        # pages whose cards a long string can overflow.
        for key in ("diagnostics", "System"):
            if key in page_keys:
                goldens.append(Golden(f"{key.lower()}_worst_{orientation}", key, orientation, "worst"))
        # The connecting splash's other two looks: a dropped connection ("Reconnecting", only the
        # server that connection used listed) and no USB link yet. The plain "connecting" golden
        # (looking for the first server) comes from the page loop above.
        if "Connecting" in page_keys:
            for variant in ("reconnecting", "nousb"):
                goldens.append(Golden(f"connecting_{variant}_{orientation}", "Connecting", orientation, variant))
        # The page-change overlay (name pill + dots + tier bars) at its fullest.
        if "FMS" in page_keys:
            goldens.append(Golden(f"fms_indicator_{orientation}", "FMS", orientation, "indicator"))
        # Pre-Match with everything it can show lit (the selectable found, code running, DS and
        # FMS linked, two alerts); the plain golden above is the nothing-found / pending look.
        if "Pre-Match" in page_keys:
            goldens.append(Golden(f"pre-match_ready_{orientation}", "Pre-Match", orientation, "ready"))
        # The Swerve and Field pages with the robot driving; the plain goldens above have no data.
        for key in ("Swerve", "Field"):
            if key in page_keys:
                goldens.append(Golden(f"{key.lower()}_live_{orientation}", key, orientation, "live"))
        # The Factory page with every Systemcore reading present (healthy groups, a mix of active and
        # idle channels); the plain golden is the nothing-heard-yet look.
        if "Factory" in page_keys:
            goldens.append(Golden(f"factory_ready_{orientation}", "Factory", orientation, "ready"))
        # A discovered camera page: caption/chrome only, no live video.
        goldens.append(Golden(f"camera_{orientation}", "Cam:Cam0", orientation))
        # The Selectable (a custom-page widget: no built-in page uses it) -- the card in
        # each state and the open picker. "Sel:Auto" is a scene golden_render defines itself, like
        # "Cam:Cam0" above; the variants are its own (see golden_render.cpp).
        for variant in SELECTABLE_VARIANTS:
            goldens.append(Golden(f"selectable_{variant}_{orientation}", "Sel:Auto", orientation, variant))
        goldens.append(Golden(f"selectable_disconnected_{orientation}", "Sel:Disc", orientation, "disconnected"))
        # The button group (also custom-page only): the states, then the messages it shows in place of
        # buttons (no options, too many, not announced) and the link-down look ("Btn:Msg" / "Btn:Disc").
        for variant in BUTTON_GROUP_VARIANTS:
            goldens.append(Golden(f"buttongroup_{variant}_{orientation}", "Btn:Grp", orientation, variant))
        goldens.append(Golden(f"buttongroup_messages_{orientation}", "Btn:Msg", orientation, "messages"))
        goldens.append(Golden(f"buttongroup_disconnected_{orientation}", "Btn:Disc", orientation, "disconnected"))
        for name, scene in CAN_SCENES:
            goldens.append(Golden(f"can_{name}_{orientation}", scene, orientation))
        for name, scene in HUB_SCENES:
            for variant in HUB_VARIANTS:
                goldens.append(Golden(f"hub_{name}_{variant}_{orientation}", scene, orientation, variant))
        for variant in SYSTEM_MENU_VARIANTS:
            goldens.append(Golden(f"systemmenu_{variant}_{orientation}", "Sys:Menu", orientation, variant))
        goldens.append(Golden(f"diagnostics_exit_{orientation}", "Sys:Diag", orientation))
        goldens.append(Golden(f"holdring_{orientation}", "Sys:Ring", orientation))
        goldens.append(Golden(f"{PORTRAIT_SCENE[0]}_{orientation}", PORTRAIT_SCENE[1], orientation))
        goldens.append(Golden(f"{WRITE_SCENE[0]}_{orientation}", WRITE_SCENE[1], orientation))
        for kind in SIZE_KINDS:
            for footprint in SIZE_FOOTPRINTS:
                goldens.append(
                    Golden(f"size_{kind}_{footprint}_{orientation}", f"Sz:{kind}:{footprint}:8x8", orientation)
                )
    return goldens


def find_executable():
    for candidate in (
        BUILD_DIR / "Debug" / "golden_render.exe",
        BUILD_DIR / "Debug" / "golden_render",
        BUILD_DIR / "golden_render.exe",
        BUILD_DIR / "golden_render",
    ):
        if candidate.exists():
            return candidate
    return None


def build_renderer(verbose):
    """Configure + build only the golden_render target (quiet unless it fails)."""
    for cmd in (
        ["cmake", "-S", str(TOOL_DIR), "-B", str(BUILD_DIR)],
        ["cmake", "--build", str(BUILD_DIR), "--config", "Debug", "--target", "golden_render"],
    ):
        result = subprocess.run(cmd, capture_output=not verbose, text=True)
        if result.returncode != 0:
            if not verbose:
                sys.stdout.write(result.stdout or "")
                sys.stderr.write(result.stderr or "")
            sys.exit(f"golden-images.py: `{' '.join(cmd[:2])}` failed")
    exe = find_executable()
    if exe is None:
        sys.exit(f"golden-images.py: could not find golden_render under {BUILD_DIR}")
    return exe


def list_page_keys(exe):
    result = subprocess.run([str(exe), "list"], capture_output=True, text=True)
    if result.returncode != 0:
        sys.exit(f"golden_render list failed:\n{result.stdout}{result.stderr}")
    # debug_log lines share stdout; page keys are the lines with no spaces.
    return [
        line.strip()
        for line in result.stdout.splitlines()
        if line.strip() and " " not in line.strip() and not line.startswith("#")
    ]


def render(exe, golden, out_path):
    cmd = [str(exe), "render", str(out_path), golden.page_key, golden.orientation]
    if golden.variant:
        cmd.append(golden.variant)
    result = subprocess.run(cmd, capture_output=True, text=True)
    if result.returncode != 0:
        raise RuntimeError(f"{golden.name}: render failed (exit {result.returncode})\n{result.stdout}{result.stderr}")
    return Image.open(out_path).convert("RGB")


def render_all(exe, goldens):
    WORK_DIR.mkdir(parents=True, exist_ok=True)
    images = {}
    for golden in goldens:
        images[golden.name] = render(exe, golden, WORK_DIR / f"{golden.name}.bmp")
    return images


def compare(golden_img, actual_img, tolerance):
    """Returns (any_diff_pixels, failing_pixels, max_delta, bbox_of_failing)."""
    g = golden_img.tobytes()
    a = actual_img.tobytes()
    if g == a:
        return 0, 0, 0, None
    width = golden_img.width
    any_diff = failing = max_delta = 0
    x0 = y0 = 10**9
    x1 = y1 = -1
    for i in range(0, len(g), 3):
        if g[i : i + 3] == a[i : i + 3]:
            continue
        delta = max(abs(g[i] - a[i]), abs(g[i + 1] - a[i + 1]), abs(g[i + 2] - a[i + 2]))
        any_diff += 1
        if delta > max_delta:
            max_delta = delta
        if delta > tolerance:
            failing += 1
            p = i // 3
            x, y = p % width, p // width
            x0, y0, x1, y1 = min(x0, x), min(y0, y), max(x1, x), max(y1, y)
    return any_diff, failing, max_delta, ((x0, y0, x1, y1) if failing else None)


def write_diff_images(name, golden_img, actual_img, tolerance, bbox):
    DIFF_DIR.mkdir(parents=True, exist_ok=True)
    actual_img.save(DIFF_DIR / f"{name}.actual.png")
    # Dimmed golden underneath so the layout is still readable; differing
    # pixels (beyond the tolerance) in magenta; the bounding box outlined.
    diff = Image.blend(golden_img, Image.new("RGB", golden_img.size, (0, 0, 0)), 0.6)
    px = diff.load()
    g, a = golden_img.load(), actual_img.load()
    for y in range(golden_img.height):
        for x in range(golden_img.width):
            gp, ap = g[x, y], a[x, y]
            if max(abs(gp[0] - ap[0]), abs(gp[1] - ap[1]), abs(gp[2] - ap[2])) > tolerance:
                px[x, y] = (255, 0, 255)
    if bbox:
        x0, y0, x1, y1 = bbox
        ImageDraw.Draw(diff).rectangle((x0 - 2, y0 - 2, x1 + 2, y1 + 2), outline=(255, 220, 0))
    diff.save(DIFF_DIR / f"{name}.diff.png")


def save_png(image, path):
    path.parent.mkdir(parents=True, exist_ok=True)
    image.save(path, format="PNG", optimize=True)


def cmd_list(args, exe, goldens):
    for g in goldens:
        state = "ok     " if g.path.exists() else "MISSING"
        print(f"{state} {g.name:<28} {g.size[0]}x{g.size[1]}  page={g.page_key:<12} {g.orientation:<9} {g.variant}")
    return 0


def orphan_goldens(goldens):
    wanted = {g.path.name for g in goldens}
    return sorted(p for p in GOLDEN_DIR.glob("*.png") if p.name not in wanted) if GOLDEN_DIR.exists() else []


def cmd_check(args, exe, goldens):
    images = render_all(exe, goldens)
    if DIFF_DIR.exists():
        shutil.rmtree(DIFF_DIR)
    failures = []
    for g in goldens:
        actual = images[g.name]
        if not g.path.exists():
            failures.append(g.name)
            print(f"FAIL {g.name}: no golden image (run `golden-images.py update --only {g.name}`)")
            write_diff_images(g.name, actual, actual, args.tolerance, None)
            continue
        golden = Image.open(g.path).convert("RGB")
        if golden.size != actual.size:
            failures.append(g.name)
            print(f"FAIL {g.name}: size changed {golden.size[0]}x{golden.size[1]} -> {actual.size[0]}x{actual.size[1]}")
            DIFF_DIR.mkdir(parents=True, exist_ok=True)
            actual.save(DIFF_DIR / f"{g.name}.actual.png")
            continue
        any_diff, failing, max_delta, bbox = compare(golden, actual, args.tolerance)
        if failing > args.max_pixels or any_diff > args.noise_pixels:
            failures.append(g.name)
            # Show every differing pixel when the failure is a spread of
            # small differences (no pixel beyond the tolerance to outline).
            shown_tolerance = args.tolerance if failing > args.max_pixels else 0
            if bbox is None:
                _, _, _, bbox = compare(golden, actual, 0)
            write_diff_images(g.name, golden, actual, shown_tolerance, bbox)
            print(
                f"FAIL {g.name}: {any_diff} px differ ({failing} by more than {args.tolerance}; "
                f"max channel delta {max_delta}), "
                f"changed region x={bbox[0]}..{bbox[2]} y={bbox[1]}..{bbox[3]}"
            )
        elif args.verbose and any_diff:
            print(f"ok   {g.name}: {any_diff} px within tolerance (max delta {max_delta})")
    orphans = orphan_goldens(goldens)
    for p in orphans:
        failures.append(p.stem)
        print(f"FAIL {p.stem}: golden has no matching render (stale; delete it or run `update`)")
    if failures:
        print(
            f"\n{len(failures)} of {len(goldens) + len(orphans)} golden images FAILED. "
            f"Diff images: {DIFF_DIR}\n"
            f"If the change is intended: review the .diff.png files, then run "
            f"`python ./scripts/golden-images.py update` and commit tests/golden/."
        )
        return 1
    print(f"golden images: all {len(goldens)} match (tolerance {args.tolerance}, <= {args.noise_pixels} noise px)")
    return 0


def cmd_update(args, exe, goldens):
    selected = goldens
    if args.only:
        known = {g.name for g in goldens}
        unknown = [n for n in args.only if n not in known]
        if unknown:
            print(f"unknown golden name(s): {', '.join(unknown)} (see `golden-images.py list`)", file=sys.stderr)
            return 2
        selected = [g for g in goldens if g.name in args.only]
    changed = 0
    for g in selected:
        WORK_DIR.mkdir(parents=True, exist_ok=True)
        actual = render(exe, g, WORK_DIR / f"{g.name}.bmp")
        if not g.path.exists():
            save_png(actual, g.path)
            print(f"new        {g.name}")
            changed += 1
            continue
        old = Image.open(g.path).convert("RGB")
        if old.size == actual.size and old.tobytes() == actual.tobytes():
            print(f"unchanged  {g.name}")
        else:
            save_png(actual, g.path)
            print(f"UPDATED    {g.name}")
            changed += 1
    if not args.only:
        for p in orphan_goldens(goldens):
            p.unlink()
            print(f"removed    {p.stem} (no longer in the golden set)")
            changed += 1
    print(f"{changed} golden image(s) written to {GOLDEN_DIR}" if changed else "no golden images changed")
    return 0


def cmd_determinism(args, exe, goldens):
    first = render_all(exe, goldens)
    second = render_all(exe, goldens)
    bad = [g.name for g in goldens if first[g.name].tobytes() != second[g.name].tobytes()]
    if bad:
        print(f"NOT deterministic: {', '.join(bad)}")
        return 1
    print(f"deterministic: {len(goldens)} images rendered twice, byte-identical")
    return 0


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--no-build", action="store_true", help="Reuse an already built golden_render")
    parser.add_argument("--verbose", "-v", action="store_true", help="Show the cmake output and in-tolerance diffs")
    sub = parser.add_subparsers(dest="command", required=True)
    sub.add_parser("list", help="List the golden set and whether each golden exists")
    check = sub.add_parser("check", help="Render all and compare to tests/golden/ (exit 1 on any mismatch)")
    check.add_argument(
        "--tolerance",
        type=int,
        default=DEFAULT_TOLERANCE,
        help=f"Per-channel difference ignored (default {DEFAULT_TOLERANCE}: one RGB565 step)",
    )
    check.add_argument(
        "--max-pixels",
        type=int,
        default=DEFAULT_MAX_PIXELS,
        help=f"Pixels allowed beyond the tolerance per image (default {DEFAULT_MAX_PIXELS})",
    )
    check.add_argument(
        "--noise-pixels",
        type=int,
        default=DEFAULT_NOISE_PIXELS,
        help=f"Pixels allowed to differ at all, by up to the tolerance (default {DEFAULT_NOISE_PIXELS})",
    )
    update = sub.add_parser("update", help="Re-render and rewrite goldens that changed")
    update.add_argument("--only", nargs="+", metavar="NAME", help="Only these golden names")
    sub.add_parser("determinism", help="Render everything twice and require identical pixels")
    args = parser.parse_args()

    exe = find_executable() if args.no_build else build_renderer(args.verbose)
    if exe is None:
        sys.exit("golden-images.py: no built golden_render (drop --no-build)")
    goldens = build_golden_set(list_page_keys(exe))
    handler = {"list": cmd_list, "check": cmd_check, "update": cmd_update, "determinism": cmd_determinism}[args.command]
    return handler(args, exe, goldens)


if __name__ == "__main__":
    sys.exit(main())
