#!/usr/bin/env python3
"""Stills of the promo render for the web site's home page and docs (site/src/assets/shots/*.png).

The golden images show a page's empty state (no pose, no alerts). The promo scenario drives the real page code with
a simulated robot, so a still of it shows the page with data: a robot on the field, a pose and speeds on the swerve
page, one alert of each level on the alerts page. Run this after a firmware UI change that affects those pages:

    py -3 tools/promo/site_stills.py [--list]

Needs the promo requirements (tools/promo/requirements.txt) and a host C++ toolchain (it builds promo_render).
Each still is the frame at a scenario time: STILLS maps a name to (mark, seconds after that mark). Marks are the
`mark` lines of scenarios/promo.txt.
"""

import argparse
import re
import json
import subprocess
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
import promo  # noqa: E402
import yaml  # noqa: E402
from PIL import Image  # noqa: E402

OUT = HERE.parents[1] / "site" / "src" / "assets" / "shots"

# name -> (mark, seconds after it)
STILLS = {
    "overview-data": ("to_overview", 2.0),
    "alerts-active": ("alert_tap", 2.0),
    "swerve-driving": ("to_swerve", 6.4),  # in the arc, so the heading and turn rate are not zero
    "field-driving": ("auto_start", 3.0),
}


# The Overview page's values for the site's pictures (the promo's own are a 1987 team and a wobbling battery).
OVERRIDES = [
    ("gen prov:sys.battery sine 12.35 0.12 6.5", "prov sys.battery 12.6"),
    ("0 mark boot", "0 mark boot\n0 prov sys.team 9999\n0 prov sys.eth_ip 10.99.99.2"),
]


def apply_overrides(text):
    # CAN bus 3 shows a fault (the promo drifts its utilization instead): drop its readings, report an error.
    text = re.sub(r"(?m)^\d+ can 3 ok .*\n", "", text)
    lines = text.split("\n")
    at = next((i for i, l in enumerate(lines) if l.endswith(" mark to_overview")), None)
    if at is None:
        sys.exit(f"scenario no longer has a 'mark to_overview' line: update apply_overrides in {Path(__file__).name}")
    t = int(lines[at].split()[0]) + 100
    # The scenario is read in time order, so the new line goes where its time falls.
    pos = next((i for i in range(at + 1, len(lines)) if lines[i][:1].isdigit() and int(lines[i].split()[0]) > t), None)
    if pos is None:
        sys.exit(f"scenario has no event after 'mark to_overview': update apply_overrides in {Path(__file__).name}")
    lines.insert(pos, f"{t} can 3 fault 78")
    text = "\n".join(lines)
    for old, new in OVERRIDES:
        if old not in text:
            sys.exit(f"scenario no longer contains {old!r}: update OVERRIDES in {Path(__file__).name}")
        text = text.replace(old, new, 1)
    return text


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--list", action="store_true", help="print the marks and exit")
    ap.add_argument("--fps", type=int, default=30)
    args = ap.parse_args()

    board_path = promo.DEFAULT_STORYBOARD
    board = yaml.safe_load(board_path.read_text(encoding="utf-8"))
    promo.BUILD.mkdir(parents=True, exist_ok=True)
    text = promo.expand_scenario((board_path.parent / board["scenario"]).resolve())
    expanded = promo.BUILD / "site-stills.scenario.txt"  # not the promo's own scenario.expanded.txt
    text = apply_overrides(text)
    expanded.write_text(text, encoding="utf-8")
    exe = promo.ensure_renderer()
    footage = promo.make_footage(board)  # the camera pictures the scenario expects (synthetic)
    frames, events = promo.BUILD / "site-stills.rgb", promo.BUILD / "site-stills.json"
    cams = []
    for f in footage:
        cams += ["--camera-raw", f]
    subprocess.run(
        [str(c) for c in [exe, expanded, "--out", frames, "--events", events, "--fps", args.fps] + cams],
        check=True,
        stdout=subprocess.DEVNULL,
    )
    meta = json.loads(events.read_text())
    marks = {e["name"]: e["t"] / 1000.0 for e in meta["events"] if e.get("type") == "mark"}
    if args.list:
        print(json.dumps(marks, indent=1))
        return
    w, h, fps = meta["width"], meta["height"], meta["fps"]
    OUT.mkdir(parents=True, exist_ok=True)
    with frames.open("rb") as f:
        for name, (mark, after) in STILLS.items():
            t = marks[mark] + after
            idx = min(int(round(t * fps)), meta["frames"] - 1)
            f.seek(idx * w * h * 3)
            Image.frombytes("RGB", (w, h), f.read(w * h * 3)).save(OUT / f"{name}.png", optimize=True)
            print(f"{name}: {mark}+{after}s -> frame {idx}")


if __name__ == "__main__":
    main()
