#!/usr/bin/env python3
"""Builds the promo video: scenario -> real firmware render -> composed video. See tools/promo/README.md.

    python tools/promo/promo.py build                  # everything, 1080p60 -> dist/promo/canary-promo.mp4
    python tools/promo/promo.py build --preset draft   # 720p30, a minute's wait: for iterating
    python tools/promo/promo.py frames --preset draft  # only (re)render the panel frames from the scenario
    python tools/promo/promo.py still 12.5             # one composed frame at 12.5 s -> build/promo/still.png
    python tools/promo/promo.py peek 5600 7300         # raw panel frames (ms) as a contact sheet, for finding coordinates
    python tools/promo/promo.py scenario               # print the expanded scenario (macros resolved)

Stages cache in build/promo/ keyed on their inputs, so after editing only storyboard.yaml (camera moves,
captions, callouts) a rebuild skips the firmware render, and `still` is instant.
"""

import argparse
import hashlib
import json
import math
import subprocess
import sys
import urllib.parse
from pathlib import Path

import yaml

HERE = Path(__file__).resolve().parent
ROOT = HERE.parent.parent
BUILD = ROOT / "build" / "promo"
PREVIEW_BUILD = ROOT / "tools" / "lv_preview" / "build"
DEFAULT_STORYBOARD = HERE / "storyboard.yaml"
PRESET_FPS = {"final": 60, "4k": 60, "draft": 30}


def run(cmd, **kw):
    print("  $", " ".join(str(c) for c in cmd), file=sys.stderr)
    subprocess.run([str(c) for c in cmd], check=True, **kw)


# ---- scenario macros -------------------------------------------------------------------------------------


def pct(s):
    return urllib.parse.quote(str(s), safe="/")


def expand_pages(files, t, base):
    """custompages <json...>: the promo's own page files (the compact 0.1-style form: grid_cols, col, row, optional spans; promo_render fills the defaults), as defpage/defwidget lines."""
    out = []
    for f in files:
        page = json.loads((base / f).read_text(encoding="utf-8"))
        out.append((t, f"defpage {pct(page['key'])} {page['grid_cols']} {page['grid_rows']}"))
        for w in page["widgets"]:
            line = [
                pct(w["topic"]),
                w.get("widget_type", "-"),
                pct(w.get("label") or w["topic"].rsplit("/", 1)[-1]),
                w["col"],
                w["row"],
                w.get("col_span", "-"),
                w.get("row_span", "-"),
            ]
            if "min_value" in w or "max_value" in w:
                line += [w.get("min_value", 0), w.get("max_value", 100)]
            out.append((t, "defwidget " + " ".join(str(x) for x in line)))
    out.append((t, "publishpages"))
    return out


def bline_points(files):
    """Waypoints/translations of BLine path JSON files (field meters, blue origin), concatenated in order."""
    pts = []
    for f in files:
        for e in json.loads(Path(f).read_text(encoding="utf-8"))["path_elements"]:
            if e["type"] == "waypoint":
                tt = e["translation_target"]
                pts.append((tt["x_meters"], tt["y_meters"]))
            elif e["type"] == "translation":
                pts.append((e["x_meters"], e["y_meters"]))
    return pts


def catmull(pts, step):
    """Dense, smooth points through pts (Catmull-Rom), about `step` meters apart."""
    out = []
    p = [pts[0]] + pts + [pts[-1]]
    for i in range(1, len(p) - 2):
        p0, p1, p2, p3 = p[i - 1], p[i], p[i + 1], p[i + 2]
        n = max(2, int(math.dist(p1, p2) / step))
        for k in range(n):
            u = k / n
            out.append(
                tuple(
                    0.5
                    * (
                        (2 * p1[j])
                        + (-p0[j] + p2[j]) * u
                        + (2 * p0[j] - 5 * p1[j] + 4 * p2[j] - p3[j]) * u * u
                        + (-p0[j] + 3 * p1[j] - 3 * p2[j] + p3[j]) * u**3
                    )
                    for j in (0, 1)
                )
            )
    out.append(pts[-1])
    return out


def expand_autopath(files, t, speed, limit_s=None):
    """`stream` lines driving the robot through the path at `speed`, heading smoothed along the travel direction."""
    dense = catmull(bline_points(files), 0.08)
    lines, now, heading = [], float(t), None
    for a, b in zip(dense, dense[1:]):
        d = math.dist(a, b)
        if d < 1e-6:
            continue
        target = math.atan2(b[1] - a[1], b[0] - a[0])
        if heading is None:
            heading = target
        else:
            diff = (target - heading + math.pi) % (2 * math.pi) - math.pi
            heading += 0.12 * diff
        dur = d / speed * 1000
        if limit_s is not None and now - t >= limit_s * 1000:
            break
        lines.append(
            (
                int(now),
                f"stream {max(int(dur), 20)} 100 drive {a[0]:.3f} {a[1]:.3f} {math.degrees(heading):.2f} {speed:.2f}",
            )
        )
        now += dur
    lines.append((int(now), "stream 500 50 drive - - - 0"))
    return lines


def scan_gaps(path):
    """`<t> gap <ms>` lines: everything LATER than t is pushed ms later (reading time inserted into a scene)."""
    gaps = []
    for raw in Path(path).read_text(encoding="utf-8").splitlines():
        parts = raw.split("#", 1)[0].split()
        if len(parts) == 3 and parts[1] == "gap":
            gaps.append((int(parts[0]), int(parts[2])))
    return gaps


def expand_lines(path, offset=0, gaps=()):
    """Scenario file -> [(time_ms, line)], macros (custompages, drift, include, gap) resolved."""
    lines = []

    def at(t0):  # a time as written in the file -> final time, after the gaps before it
        return t0 + sum(ms for gt, ms in gaps if gt < t0)

    for raw in Path(path).read_text(encoding="utf-8").splitlines():
        text = raw.split("#", 1)[0].strip()
        if not text:
            continue
        t_str, verb, *rest = text.split()
        if verb == "gap":
            continue
        t = at(int(t_str)) + offset
        if verb == "custompages":
            lines += expand_pages(rest, t, HERE)
        elif verb == "autopath":
            # <t_ms> autopath <m/s> <limit_s|-> <BLine path json...>: drive along path files from another project,
            # stopping after limit_s seconds ('-' = the whole path)
            lines += expand_autopath(
                [HERE / f for f in rest[2:]], t, float(rest[0]), None if rest[1] == "-" else float(rest[1])
            )
        elif verb == "include":
            # include <file>: another scenario (e.g. a hardware capture), its times shifted by this line's time.
            lines += expand_lines(HERE / rest[0], t)  # (a capture has its own timeline: no gaps)
        elif verb == "drift":
            # drift <t0> <t1> <step_ms> <mid> <amp> <period_s> <line template with {v}>
            t0, t1, step = at(int(rest[0])) + offset, at(int(rest[1])) + offset, int(rest[2])
            mid, amp, period = float(rest[3]), float(rest[4]), float(rest[5])
            template = " ".join(rest[6:])
            ph = (t0 * 7919) % 1000 / 1000.0  # a stable, per-line phase so parallel drifts do not move in lockstep
            for tt in range(t0, t1 + 1, step):
                v = mid + amp * math.sin(2 * math.pi * ((tt - t0) / 1000.0 / period + ph))
                lines.append((tt, template.format(v=v)))
        else:
            lines.append((t, " ".join([verb] + rest)))
    return lines


def expand_scenario(path):
    """Plain, time-ordered lines for the renderer."""
    lines = expand_lines(path, 0, scan_gaps(path))
    lines.sort(key=lambda x: x[0])  # stable: same-millisecond lines keep file order
    return "\n".join(f"{t} {text}" for t, text in lines) + "\n"


# ---- stages ----------------------------------------------------------------------------------------------


def file_hash(*paths_or_text):
    h = hashlib.sha256()
    for item in paths_or_text:
        if isinstance(item, Path):
            h.update(item.read_bytes() if item.exists() else b"<missing>")
        else:
            h.update(str(item).encode())
    return h.hexdigest()[:16]


def renderer_exe():
    for cfg in ("Release", "Debug", "."):
        p = PREVIEW_BUILD / cfg / ("promo_render.exe" if sys.platform == "win32" else "promo_render")
        if p.exists():
            return p
    return None


def ensure_renderer(rebuild=False):
    exe = renderer_exe()
    if exe is None or rebuild:
        print("building promo_render (first run compiles LVGL: a few minutes)", file=sys.stderr)
        run(["cmake", "-S", ROOT / "tools" / "lv_preview", "-B", PREVIEW_BUILD])
        run(["cmake", "--build", PREVIEW_BUILD, "--config", "Debug", "--target", "promo_render"])
        exe = renderer_exe()
    else:
        # Cheap incremental build so an edited renderer or firmware widget is never silently stale.
        run(
            [
                "cmake",
                "--build",
                PREVIEW_BUILD,
                "--config",
                exe.parent.name if exe.parent.name != "build" else "Debug",
                "--target",
                "promo_render",
            ],
            stdout=subprocess.DEVNULL,
        )
    return renderer_exe()


def make_footage(board):
    """Camera footage files named in storyboard `footage:`; generated only if missing or the recipe changed."""
    out = []
    for i, f in enumerate(board.get("footage", [])):
        target = BUILD / f"footage{i}.rgb"
        stamp = target.with_suffix(".stamp")
        recipe = json.dumps(f, sort_keys=True) + file_hash(HERE / "make_footage.py")
        if not target.exists() or not stamp.exists() or stamp.read_text() != recipe:
            cmd = [
                sys.executable,
                HERE / "make_footage.py",
                "--out",
                target,
                "--source",
                str((HERE / f["source"]) if f["source"] != "synthetic" else "synthetic"),
                "--seconds",
                f.get("seconds", 12),
                "--phase",
                f.get("phase", 0),
            ]
            run(cmd)
            stamp.write_text(recipe)
        out.append(target)
    return out


def make_clips(board, force=False):
    """Browser recordings for storyboard scenes with a `clip:` (web/record.mjs: the real web flasher and page
    builder, run in Chromium). Re-recorded when missing or when the pages or the recorder changed."""
    names = sorted({s["clip"] for s in board.get("scenes", []) if "clip" in s})
    if not names:
        return
    clips = BUILD / "clips"
    web = HERE / "web"
    sources = [p for p in sorted(web.glob("*")) if p.is_file()]
    sources += [p for p in sorted((ROOT / "site" / "public").rglob("*")) if p.is_file()]
    sources += [p for p in sorted((ROOT / "site" / "src").rglob("*.ts")) if p.is_file()]
    key = file_hash(*sources)
    stamp = clips / "clips.stamp"
    if not force and all((clips / f"{n}.webm").exists() for n in names) and stamp.exists() and stamp.read_text() == key:
        return
    clips.mkdir(parents=True, exist_ok=True)
    run([sys.executable, web / "stage_site.py"])
    for n in names:
        run(["node", web / "record.mjs", n])
    stamp.write_text(key)


def render_frames(board_path, preset, force=False):
    board = yaml.safe_load(board_path.read_text(encoding="utf-8"))
    fps = PRESET_FPS[preset]
    BUILD.mkdir(parents=True, exist_ok=True)
    scenario_path = (board_path.parent / board["scenario"]).resolve()
    text = expand_scenario(scenario_path)
    expanded = BUILD / "scenario.expanded.txt"
    expanded.write_text(text, encoding="utf-8")
    footage = make_footage(board)
    make_clips(board, force)
    exe = ensure_renderer()
    frames = BUILD / f"frames-{preset}.rgb"
    events = BUILD / f"events-{preset}.json"
    stamp = BUILD / f"frames-{preset}.stamp"
    key = file_hash(text, exe, fps, *footage)
    cams = []
    for f in footage:
        cams += ["--camera-raw", f]
    if not force and frames.exists() and events.exists() and stamp.exists() and stamp.read_text() == key:
        print(f"frames up to date ({frames.name})", file=sys.stderr)
    else:
        run([exe, expanded, "--out", frames, "--events", events, "--fps", fps] + cams, stdout=subprocess.DEVNULL)
        stamp.write_text(key)
    pframes = pevents = None
    if board.get("orientation"):
        # The orientation scene needs the same scenario drawn in portrait, but only for the window it is on screen.
        sys.path.insert(0, str(HERE))
        import compose

        b = compose.Board(board_path, events)
        t0 = min(r["t0"] for r in b.rotations) - 0.3
        t1 = max(r["t0"] + r["dur"] for r in b.rotations) + 0.3
        pframes = BUILD / f"frames-{preset}-portrait.rgb"
        pevents = BUILD / f"events-{preset}-portrait.json"
        pstamp = BUILD / f"frames-{preset}-portrait.stamp"
        pkey = key + f"{t0:.3f}-{t1:.3f}"
        if force or not (pframes.exists() and pevents.exists() and pstamp.exists() and pstamp.read_text() == pkey):
            run(
                [
                    exe,
                    expanded,
                    "--portrait",
                    "--frames-from",
                    int(t0 * 1000),
                    "--frames-until",
                    int(t1 * 1000),
                    "--out",
                    pframes,
                    "--events",
                    pevents,
                    "--fps",
                    fps,
                ]
                + cams,
                stdout=subprocess.DEVNULL,
            )
            pstamp.write_text(pkey)
    return frames, events, pframes, pevents


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("command", choices=["build", "frames", "still", "peek", "scenario"])
    ap.add_argument("args", nargs="*")
    ap.add_argument("--storyboard", default=str(DEFAULT_STORYBOARD))
    ap.add_argument("--preset", default="final", choices=sorted(PRESET_FPS))
    ap.add_argument("--out", help="output file (build: the mp4; still: the png)")
    ap.add_argument("--force", action="store_true", help="re-render the panel frames even if cached")
    ap.add_argument("--audio", help="a music file to lay under the video (faded out at the end)")
    ap.add_argument("--jobs", type=int)
    args = ap.parse_args()
    sb = Path(args.storyboard)

    if args.command == "scenario":
        board = yaml.safe_load(sb.read_text(encoding="utf-8"))
        sys.stdout.write(expand_scenario((sb.parent / board["scenario"]).resolve()))
        return
    frames, events, pframes, pevents = render_frames(sb, args.preset, args.force)
    portrait_args = ["--portrait-frames", pframes, "--portrait-events", pevents] if pframes else []
    if args.command == "frames":
        print(f"frames: {frames}\nevents: {events}")
    elif args.command == "peek":
        out = BUILD / "peek.png"
        run([sys.executable, HERE / "peek.py", frames, events, out, *args.args, "--scale", 2])
        print(out)
    elif args.command == "still":
        out = Path(args.out) if args.out else BUILD / "still.png"
        run(
            [
                sys.executable,
                HERE / "compose.py",
                "still",
                sb,
                frames,
                events,
                args.args[0],
                out,
                "--preset",
                args.preset,
            ]
            + portrait_args
        )
        print(out)
    else:
        out = (
            Path(args.out)
            if args.out
            else ROOT
            / "dist"
            / "promo"
            / ("canary-promo.mp4" if args.preset == "final" else f"canary-promo-{args.preset}.mp4")
        )
        cmd = [
            sys.executable,
            HERE / "compose.py",
            "video",
            sb,
            frames,
            events,
            out,
            "--preset",
            args.preset,
        ] + portrait_args
        if args.jobs:
            cmd += ["--jobs", args.jobs]
        if args.audio:
            cmd += ["--audio", args.audio]
        run(cmd)
        print(out)


if __name__ == "__main__":
    main()
